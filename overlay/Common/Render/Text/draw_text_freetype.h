// PS5SXP: text drawn with FreeType, for platforms with neither SDL3_ttf nor a text API of their own.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ppsspp_config.h"

#if defined(USE_FREETYPE_TEXT)

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Common/Render/Text/draw_text.h"

typedef struct FT_LibraryRec_ *FT_Library;
typedef struct FT_FaceRec_ *FT_Face;

class TextDrawerFreeType : public TextDrawer {
public:
	explicit TextDrawerFreeType(Draw::DrawContext *draw);
	~TextDrawerFreeType();

	bool IsReady() const override { return library_ != nullptr; }

protected:
	bool SupportsColorEmoji() const override { return false; }
	void EnsureFont(const FontStyle &style) override;
	void MeasureStringInternal(const FontStyle &style, std::string_view str, float *w, float *h) override;
	bool DrawStringBitmap(const FontStyle &style, std::vector<uint8_t> &bitmapData, TextStringEntry &entry, Draw::DataFormat texFormat, std::string_view str, int align, bool fullColor) override;
	void ClearFonts() override;

private:
	// A font file, open once, whatever the sizes it's used at.
	struct File {
		uint8_t *data = nullptr;
		FT_Face face = nullptr;
		int size = 0;  // The one the face is set to.
	};
	struct Font {
		File *file = nullptr;
		int size = 0;
		int ascent = 0;
		int height = 0;
	};
	struct Glyph {
		File *file;
		uint32_t index;
		int x;  // Its pen position.
	};

	File *OpenAsset(const std::string &name);
	void OpenFallbacks();
	static void SetSize(File *file, int size);
	// Returns the line's width.
	int LayoutLine(const Font &font, std::string_view line, std::vector<Glyph> *glyphs);

	FT_Library library_ = nullptr;
	std::map<std::string, std::unique_ptr<File>> files_;
	std::map<FontStyle, Font> fonts_;
	// The system's fonts, for characters the assets' fonts don't have. Opened when one comes up.
	std::vector<std::unique_ptr<File>> fallbacks_;
	bool fallbacksOpened_ = false;
};

#endif
