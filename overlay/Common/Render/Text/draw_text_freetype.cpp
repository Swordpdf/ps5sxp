// PS5SXP: text drawn with FreeType, for platforms with neither SDL3_ttf nor a text API of their own.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include "ppsspp_config.h"

#if defined(USE_FREETYPE_TEXT)

#include <algorithm>
#include <cmath>
#include <cstring>

#include <ft2build.h>
#include FT_FREETYPE_H

#include "Common/Data/Encoding/Utf8.h"
#include "Common/File/DirListing.h"
#include "Common/File/Path.h"
#include "Common/File/VFS/VFS.h"
#include "Common/GPU/thin3d.h"
#include "Common/Log.h"
#include "Common/Render/Text/draw_text_freetype.h"
#include "Common/StringUtils.h"

TextDrawerFreeType::TextDrawerFreeType(Draw::DrawContext *draw) : TextDrawer(draw) {
	if (FT_Init_FreeType(&library_) != 0) {
		ERROR_LOG(Log::G3D, "FreeType didn't start");
		library_ = nullptr;
	}
}

TextDrawerFreeType::~TextDrawerFreeType() {
	ClearCache();
	ClearFonts();
	for (auto &[name, file] : files_) {
		if (file->face)
			FT_Done_Face(file->face);
		delete[] file->data;
	}
	for (auto &file : fallbacks_)
		FT_Done_Face(file->face);
	if (library_)
		FT_Done_FreeType(library_);
}

TextDrawerFreeType::File *TextDrawerFreeType::OpenAsset(const std::string &name) {
	std::unique_ptr<File> &file = files_[name];
	if (!file) {
		file = std::make_unique<File>();
		size_t size = 0;
		file->data = g_VFS.ReadFile(name, &size);
		if (!file->data || FT_New_Memory_Face(library_, file->data, (FT_Long)size, 0, &file->face) != 0) {
			ERROR_LOG(Log::G3D, "Font '%s' didn't open", name.c_str());
			file->face = nullptr;
		}
	}
	return file->face ? file.get() : nullptr;
}

void TextDrawerFreeType::OpenFallbacks() {
	fallbacksOpened_ = true;
	static const char *const folders[] = {
#if PPSSPP_PLATFORM(PS5)
		"/data/PS5SXP/fonts", "/preinst/common/font", "/system_ex/common_ex/font", "/system/common/font",
#else
		"/usr/share/fonts/truetype/dejavu", "/usr/share/fonts/opentype/noto",
#endif
	};
	for (const char *folder : folders) {
		std::vector<::File::FileInfo> found;
		::File::GetFilesInDir(Path(folder), &found, "ttf:otf:ttc:");
		for (const auto &info : found) {
			FT_Face face = nullptr;
			if (FT_New_Face(library_, info.fullName.c_str(), 0, &face) != 0)
				continue;
			// The plain weight of each family is enough.
			if ((face->style_flags & (FT_STYLE_FLAG_BOLD | FT_STYLE_FLAG_ITALIC)) || !FT_IS_SCALABLE(face)) {
				FT_Done_Face(face);
				continue;
			}
			auto file = std::make_unique<File>();
			file->face = face;
			fallbacks_.push_back(std::move(file));
		}
	}
	INFO_LOG(Log::G3D, "%d system fonts for characters PPSSPP's own don't have", (int)fallbacks_.size());
}

void TextDrawerFreeType::SetSize(File *file, int size) {
	if (file->size != size) {
		FT_Set_Pixel_Sizes(file->face, 0, size);
		file->size = size;
	}
}

void TextDrawerFreeType::EnsureFont(const FontStyle &style) {
	if (fonts_.find(style) != fonts_.end())
		return;
	Font font;
	font.file = OpenAsset(GetFilenameForFontStyle(style) + ".ttf");
	if (!font.file)
		font.file = OpenAsset("Roboto_Condensed-Regular.ttf");
	// The size the SDL version draws at.
	font.size = std::max(4, (int)(style.sizePts / dpiScale_ * 1.25f));
	if (font.file) {
		SetSize(font.file, font.size);
		const FT_Size_Metrics &metrics = font.file->face->size->metrics;
		font.ascent = (int)((metrics.ascender + 63) >> 6);
		font.height = font.ascent + (int)((-metrics.descender + 63) >> 6);
	}
	fonts_[style] = font;
}

int TextDrawerFreeType::LayoutLine(const Font &font, std::string_view line, std::vector<Glyph> *glyphs) {
	int pen = 0;  // In 1/64 pixels.
	File *lastFile = nullptr;
	uint32_t lastIndex = 0;
	UTF8 decoder(line);
	while (!decoder.end()) {
		const uint32_t c = decoder.next();
		// Direction marks, joiners and variation selectors don't show.
		if (c < 0x20 || (c >= 0x200B && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) || (c >= 0xFE00 && c <= 0xFE0F))
			continue;
		File *file = font.file;
		uint32_t index = FT_Get_Char_Index(file->face, c);
		if (!index) {
			if (!fallbacksOpened_)
				OpenFallbacks();
			for (auto &fallback : fallbacks_) {
				index = FT_Get_Char_Index(fallback->face, c);
				if (index) {
					file = fallback.get();
					break;
				}
			}
		}
		SetSize(file, font.size);
		if (file == lastFile && FT_HAS_KERNING(file->face)) {
			FT_Vector kerning{};
			FT_Get_Kerning(file->face, lastIndex, index, FT_KERNING_DEFAULT, &kerning);
			pen += (int)kerning.x;
		}
		if (glyphs)
			glyphs->push_back({ file, index, (pen + 32) >> 6 });
		FT_Fixed advance = 0;  // 16.16
		FT_Load_Glyph(file->face, index, FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_LIGHT);
		advance = file->face->glyph->linearHoriAdvance;
		pen += (int)(advance >> 10);
		lastFile = file;
		lastIndex = index;
	}
	return (pen + 63) >> 6;
}

void TextDrawerFreeType::MeasureStringInternal(const FontStyle &style, std::string_view str, float *w, float *h) {
	*w = 1.0f;
	*h = 1.0f;
	const Font &font = fonts_[style];
	if (!font.file)
		return;
	std::vector<std::string_view> lines;
	SplitString(str, '\n', lines);
	int width = 0;
	for (std::string_view line : lines)
		width = std::max(width, LayoutLine(font, line, nullptr));
	*w = (float)width;
	*h = (float)(font.height * std::max<size_t>(1, lines.size()));
}

bool TextDrawerFreeType::DrawStringBitmap(const FontStyle &style, std::vector<uint8_t> &bitmapData, TextStringEntry &entry, Draw::DataFormat texFormat, std::string_view str, int align, bool fullColor) {
	bitmapData.clear();
	const Font &font = fonts_[style];
	if (str.empty() || !font.file)
		return false;

	std::vector<std::string_view> lines;
	SplitString(str, '\n', lines);
	std::vector<std::vector<Glyph>> glyphs(lines.size());
	std::vector<int> widths(lines.size());
	int width = 1;
	for (size_t i = 0; i < lines.size(); i++) {
		widths[i] = LayoutLine(font, lines[i], &glyphs[i]);
		width = std::max(width, widths[i]);
	}

	entry.texture = nullptr;
	entry.width = width;
	entry.height = font.height * (int)lines.size();
	entry.bmWidth = (width + 3) & ~3;
	entry.bmHeight = entry.height;
	entry.lastUsedFrame = frameCount_;

	std::vector<uint8_t> coverage(entry.bmWidth * entry.bmHeight);
	for (size_t i = 0; i < lines.size(); i++) {
		int left = 0;
		if (align & ALIGN_HCENTER)
			left = (width - widths[i]) / 2;
		else if (align & ALIGN_RIGHT)
			left = width - widths[i];
		const int baseline = (int)i * font.height + font.ascent;
		for (const Glyph &glyph : glyphs[i]) {
			SetSize(glyph.file, font.size);
			if (FT_Load_Glyph(glyph.file->face, glyph.index, FT_LOAD_RENDER | FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_LIGHT) != 0)
				continue;
			const FT_GlyphSlot slot = glyph.file->face->glyph;
			const FT_Bitmap &bitmap = slot->bitmap;
			if (bitmap.pixel_mode != FT_PIXEL_MODE_GRAY)
				continue;
			const int x0 = left + glyph.x + slot->bitmap_left;
			const int y0 = baseline - slot->bitmap_top;
			for (int y = 0; y < (int)bitmap.rows; y++) {
				const int dy = y0 + y;
				if (dy < 0 || dy >= entry.bmHeight)
					continue;
				const uint8_t *src = bitmap.buffer + y * bitmap.pitch;
				uint8_t *dst = &coverage[dy * entry.bmWidth];
				for (int x = 0; x < (int)bitmap.width; x++) {
					const int dx = x0 + x;
					if (dx >= 0 && dx < entry.bmWidth)
						dst[dx] = std::max(dst[dx], src[x]);  // Neighbours can overlap.
				}
			}
		}
	}

	switch (texFormat) {
	case Draw::DataFormat::R8_UNORM:
		bitmapData = std::move(coverage);
		return true;
	case Draw::DataFormat::R8G8B8A8_UNORM:
	case Draw::DataFormat::B8G8R8A8_UNORM:
		bitmapData.resize(coverage.size() * 4);
		for (size_t i = 0; i < coverage.size(); i++) {
			const uint32_t v = AlphaToPremul8888(coverage[i]);
			memcpy(&bitmapData[i * 4], &v, sizeof(v));
		}
		return true;
	case Draw::DataFormat::B4G4R4A4_UNORM_PACK16:
	case Draw::DataFormat::R4G4B4A4_UNORM_PACK16:
	case Draw::DataFormat::A4R4G4B4_UNORM_PACK16:
		bitmapData.resize(coverage.size() * 2);
		for (size_t i = 0; i < coverage.size(); i++) {
			const u16 v = AlphaToPremul4444(coverage[i]);
			memcpy(&bitmapData[i * 2], &v, sizeof(v));
		}
		return true;
	default:
		_assert_msg_(false, "Bad TextDrawer format");
		return false;
	}
}

void TextDrawerFreeType::ClearFonts() {
	fonts_.clear();
}

#endif
