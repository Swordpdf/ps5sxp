// PS5SXP: the drawing and the settings sheet its shelf and pause menu share. The look is PS5SX2's.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include "ppsspp_config.h"

#include <algorithm>
#include <cmath>
#include <ctime>

#include "Common/Data/Color/RGBAUtil.h"
#include "Common/File/FileUtil.h"
#include "Common/GPU/thin3d.h"
#include "Common/GPU/Vulkan/FrameGen/SXFrameGen.h"
#include "Common/Render/DrawBuffer.h"
#include "Common/Render/ManagedTexture.h"
#include "Common/Render/Text/Font.h"
#include "Common/StringUtils.h"
#include "Common/System/Display.h"
#include "Common/System/System.h"
#include "Common/TimeUtil.h"
#include "Common/UI/Root.h"
#include "Common/UI/ScreenManager.h"
#include "Common/Data/Format/IniFile.h"
#include "Core/Config.h"
#include "Core/ConfigSettings.h"
#include "Core/ConfigValues.h"
#include "Core/RetroAchievements.h"
#include "UI/ControlMappingScreen.h"
#include "UI/CwCheatScreen.h"
#include "UI/DisplayLayoutScreen.h"
#include "UI/GameSettingsScreen.h"
#include "UI/RetroAchievementScreens.h"
#include "UI/SXPages.h"
#include "UI/SXIntro.h"
#include "UI/SXUI.h"
#include "UI/SXUpdate.h"
#include "UI/Theme.h"

#if PPSSPP_PLATFORM(PS5)
#include "ps5/PS5Title.h"
extern "C" int sceKernelConvertUtcToLocaltime(time_t utc, time_t *local, uint64_t *timezone, uint64_t *dst);
#endif

namespace SX {

float Smooth(float t) {
	t = std::clamp(t, 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

static const Theme THEMES[] = {
	{ "PS5SXP", "Blue", RGBA(8, 12, 34), RGBA(3, 5, 14), RGBA(36, 64, 168), { RGBA(84, 132, 255), RGBA(70, 205, 255), RGBA(150, 118, 255) },
		RGBA(64, 112, 245), RGBA(142, 200, 255), RGBA(100, 165, 250), RGBA(11, 15, 30), RGBA(140, 165, 215) },
	{ "PS5SXP Purple", "Purple", RGBA(20, 9, 38), RGBA(8, 4, 16), RGBA(98, 42, 172), { RGBA(160, 92, 255), RGBA(236, 100, 240), RGBA(112, 112, 255) },
		RGBA(150, 76, 245), RGBA(208, 170, 255), RGBA(165, 110, 250), RGBA(20, 13, 32), RGBA(180, 150, 215) },
	{ "PS5SXP Red", "Red", RGBA(36, 8, 14), RGBA(15, 3, 6), RGBA(165, 30, 48), { RGBA(255, 82, 92), RGBA(255, 138, 84), RGBA(235, 70, 150) },
		RGBA(240, 62, 76), RGBA(255, 164, 164), RGBA(240, 96, 104), RGBA(31, 12, 17), RGBA(215, 150, 155) },
	{ "PS5SXP Green", "Green", RGBA(5, 26, 22), RGBA(2, 11, 9), RGBA(16, 118, 84), { RGBA(52, 214, 142), RGBA(120, 232, 110), RGBA(48, 190, 205) },
		RGBA(40, 196, 130), RGBA(138, 240, 190), RGBA(60, 190, 135), RGBA(9, 25, 21), RGBA(140, 205, 180) },
	{ "PS5SXP Orange", "Orange", RGBA(34, 17, 6), RGBA(14, 7, 2), RGBA(158, 80, 16), { RGBA(255, 158, 58), RGBA(255, 212, 84), RGBA(255, 104, 62) },
		RGBA(240, 144, 44), RGBA(255, 208, 138), RGBA(235, 150, 65), RGBA(29, 19, 11), RGBA(215, 180, 140) },
};

// Blue when PPSSPP has a theme of its own or a user's.
static int ThemeIndex() {
	for (int i = 0; i < (int)ARRAY_SIZE(THEMES); i++) {
		if (g_Config.sThemeName == THEMES[i].name)
			return i;
	}
	return 0;
}

const Theme &CurrentTheme() {
	return THEMES[ThemeIndex()];
}

static FontStyle Font(const Canvas &c, float size, bool bold) {
	// A FontStyle's size is 1/1.25 of the height it draws at.
	const int points = std::max(6, (int)(c.S(size) / 1.25f + 0.5f));
	return FontStyle(FontFamily::SansSerifWide, points, bold ? FontStyleFlags::Bold : FontStyleFlags::Default);
}

void Canvas::Rect(float x, float y, float w, float h, uint32_t color) {
	dc_.FillRect(UI::Drawable(color), B(x, y, w, h));
}

void Canvas::Round(float x, float y, float w, float h, float radius, uint32_t color) {
	dc_.Draw()->DrawRoundRect(B(x, y, w, h), S(radius), color, RoundRectStyle::Filled);
}

void Canvas::RoundLine(float x, float y, float w, float h, float radius, uint32_t color) {
	dc_.Draw()->DrawRoundRect(B(x, y, w, h), S(radius), color, RoundRectStyle::OutlineMedium);
}

void Canvas::Halo(float x, float y, float w, float h, float size, uint32_t color) {
	dc_.DrawRectDropShadow(B(x, y, w, h), S(size), (color >> 24) / 255.0f, color & 0xFFFFFF);
}

void Canvas::Glow(float cx, float cy, float rx, float ry, uint32_t color) {
	dc_.Flush();
	dc_.BeginNoTex();
	DrawBuffer *draw = dc_.Draw();
	constexpr int SEGMENTS = 48, RINGS = 8;
	const auto falloff = [&](int ring) {
		const float t = 1.0f - (float)ring / RINGS;
		return alphaMul(color, t * t * (3.0f - 2.0f * t));
	};
	for (int ring = 0; ring < RINGS; ring++) {
		const float r0 = (float)ring / RINGS, r1 = (float)(ring + 1) / RINGS;
		const uint32_t c0 = falloff(ring), c1 = falloff(ring + 1);
		for (int i = 0; i < SEGMENTS; i++) {
			const float a0 = i * 2.0f * (float)M_PI / SEGMENTS, a1 = (i + 1) * 2.0f * (float)M_PI / SEGMENTS;
			const auto vertex = [&](float r, float a, uint32_t col) {
				draw->V(X(cx + cosf(a) * rx * r), S(cy + sinf(a) * ry * r), col, 0.0f, 0.0f);
			};
			vertex(r0, a0, c0); vertex(r1, a0, c1); vertex(r1, a1, c1);
			vertex(r0, a0, c0); vertex(r1, a1, c1); vertex(r0, a1, c0);
		}
	}
	dc_.Flush();
	dc_.Begin();
}

void Canvas::Icon(ImageID image, float cx, float cy, float size, uint32_t color) {
	const AtlasImage *atlasImage = dc_.Draw()->GetAtlas()->getImage(image);
	if (!atlasImage)
		return;
	const float scale = S(size) / std::max(atlasImage->w, atlasImage->h);
	dc_.Draw()->DrawImage(image, X(cx), S(cy), scale, color, ALIGN_CENTER);
}

void Canvas::Text(std::string_view text, float x, float y, float size, uint32_t color, int align, bool bold) {
	if (!text.empty())
		dc_.DrawText(Font(*this, size, bold), text, X(x), S(y), color, align | ALIGN_VCENTER);
}

float Canvas::TextWidth(std::string_view text, float size, bool bold) {
	float w = 0.0f, h = 0.0f;
	dc_.MeasureText(Font(*this, size, bold), 1.0f, 1.0f, text, &w, &h);
	return w / u_;
}

void Canvas::TextFit(std::string_view text, float x, float y, float width, float size, uint32_t color, int align, bool bold) {
	if (text.empty())
		return;
	float left = x;
	if (align & ALIGN_HCENTER)
		left -= width * 0.5f;
	else if (align & ALIGN_RIGHT)
		left -= width;
	dc_.DrawTextRect(Font(*this, size, bold), text, B(left, y - size, width, size * 2.0f), color, align | ALIGN_VCENTER | FLAG_ELLIPSIZE_TEXT);
}

void Canvas::TextBox(std::string_view text, float x, float y, float w, float h, float size, uint32_t color, int align) {
	if (!text.empty())
		dc_.DrawTextRect(Font(*this, size, false), text, B(x, y, w, h), color, align | FLAG_WRAP_TEXT);
}

void Canvas::Texture(Draw::Texture *texture, float x, float y, float w, float h, float u1, float v1, float u2, float v2, uint32_t top, uint32_t bottom) {
	dc_.Flush();
	dc_.Begin();
	dc_.GetDrawContext()->BindTexture(0, texture);
	DrawBuffer *draw = dc_.Draw();
	const Bounds b = B(x, y, w, h);
	draw->V(b.x, b.y, top, u1, v1);
	draw->V(b.x2(), b.y, top, u2, v1);
	draw->V(b.x2(), b.y2(), bottom, u2, v2);
	draw->V(b.x, b.y, top, u1, v1);
	draw->V(b.x2(), b.y2(), bottom, u2, v2);
	draw->V(b.x, b.y2(), bottom, u1, v2);
	dc_.Flush();
	dc_.RebindTexture();
}

void Canvas::Mesh(Draw::Texture *texture, float x, float y, float w, float h, float u1, float v1, float u2, float v2, int cols, int rows, const MeshColor &color) {
	dc_.Flush();
	if (texture) {
		dc_.Begin();
		dc_.GetDrawContext()->BindTexture(0, texture);
	} else {
		dc_.BeginNoTex();
	}
	DrawBuffer *draw = dc_.Draw();
	const Bounds b = B(x, y, w, h);
	std::vector<uint32_t> above(cols + 1), below(cols + 1);
	const auto line = [&](std::vector<uint32_t> &colors, int row) {
		for (int i = 0; i <= cols; i++)
			colors[i] = color((float)i / cols, (float)row / rows);
	};
	line(above, 0);
	for (int row = 0; row < rows; row++) {
		line(below, row + 1);
		const float t0 = (float)row / rows, t1 = (float)(row + 1) / rows;
		for (int i = 0; i < cols; i++) {
			const float s0 = (float)i / cols, s1 = (float)(i + 1) / cols;
			const auto corner = [&](float s, float t, uint32_t col) { draw->V(b.x + b.w * s, b.y + b.h * t, col, u1 + (u2 - u1) * s, v1 + (v2 - v1) * t); };
			corner(s0, t0, above[i]); corner(s1, t0, above[i + 1]); corner(s1, t1, below[i + 1]);
			corner(s0, t0, above[i]); corner(s1, t1, below[i + 1]); corner(s0, t1, below[i]);
		}
		above.swap(below);
	}
	dc_.Flush();
	dc_.Begin();
	if (texture)
		dc_.RebindTexture();
}

void Canvas::Surface(Draw::Texture *texture, int cols, int rows, const std::function<Vertex(int, int)> &at) {
	dc_.Flush();
	if (texture) {
		dc_.Begin();
		dc_.GetDrawContext()->BindTexture(0, texture);
	} else {
		dc_.BeginNoTex();
	}
	DrawBuffer *draw = dc_.Draw();
	std::vector<Vertex> above(cols + 1), below(cols + 1);
	const auto line = [&](std::vector<Vertex> &to, int row) {
		for (int i = 0; i <= cols; i++)
			to[i] = at(i, row);
	};
	const auto put = [&](const Vertex &v) { draw->V(X(v.x), S(v.y), S(v.z), v.color, v.u, v.v); };
	line(above, 0);
	for (int row = 0; row < rows; row++) {
		line(below, row + 1);
		for (int i = 0; i < cols; i++) {
			put(above[i]); put(above[i + 1]); put(below[i + 1]);
			put(above[i]); put(below[i + 1]); put(below[i]);
		}
		above.swap(below);
	}
	dc_.Flush();
	dc_.Begin();
	if (texture)
		dc_.RebindTexture();
}

void Canvas::PushPlane(const float origin3[3], const float right[3], const float down[3], const float *out) {
	dc_.Flush();
	const Lin::Matrix4x4 screen = dc_.Draw()->GetDrawMatrix();
	// Drawings are in canvas coordinates, so (0, 0) is at (left_, 0). Dividing by w is the perspective.
	Lin::Matrix4x4 turn;
	turn.empty();
	turn.xx = left_ * right[2] / u_ + right[0];
	turn.xy = right[1];
	turn.xw = right[2] / u_;
	turn.yx = left_ * down[2] / u_ + down[0];
	turn.yy = down[1];
	turn.yw = down[2] / u_;
	if (out) {
		turn.zx = left_ * out[2] / u_ + out[0];
		turn.zy = out[1];
		turn.zw = out[2] / u_;
	} else {
		turn.zz = 1.0f;
	}
	turn.wx = left_ * origin3[2] + u_ * origin3[0];
	turn.wy = u_ * origin3[1];
	turn.ww = origin3[2];
	Lin::Matrix4x4 origin;
	origin.setTranslation(Lin::Vec3(-left_, 0.0f, 0.0f));
	const auto mul = [](const Lin::Matrix4x4 &a, const Lin::Matrix4x4 &b) {
		Lin::Matrix4x4 r;
		for (int i = 0; i < 4; i++)
			for (int j = 0; j < 4; j++) {
				float sum = 0.0f;
				for (int n = 0; n < 4; n++)
					sum += a.m[i * 4 + n] * b.m[n * 4 + j];
				r.m[i * 4 + j] = sum;
			}
		return r;
	};
	dc_.Draw()->PushDrawMatrix(mul(mul(origin, turn), screen));
}

void Canvas::Pop() {
	dc_.Flush();
	dc_.Draw()->PopDrawMatrix();
}

void DrawBackdrop(UIContext &dc, float alpha) {
	Canvas c(dc);
	const Theme &theme = CurrentTheme();
	const Bounds b = dc.GetBounds();
	if (IntroWaiting()) {
		c.Rect(-2000, 0, 6000, 1080, RGBA(0, 0, 0));
		return;
	}
	dc.Flush();
	dc.BeginNoTex();
	DrawBuffer *draw = dc.Draw();
	draw->RectVGradient(b.x, b.y, b.x2(), b.y2(), colorAlpha(theme.top, alpha), colorAlpha(theme.bottom, alpha));
	dc.Flush();
	c.Glow(560, 500, 1150, 760, colorAlpha(theme.glow, 0.55f * alpha));

	// Ribbons: bright along the upper edge, fading out below.
	dc.BeginNoTex();
	const double now = time_now_d();
	const struct { float y, height, amplitude, length, speed, phase, alpha; uint32_t color; } ribbons[] = {
		{ 700, 190, 78, 1500, 0.050f, 0.0f, 0.20f, theme.ribbons[0] },
		{ 770, 150, 60, 1150, -0.066f, 1.9f, 0.15f, theme.ribbons[1] },
		{ 840, 210, 92, 1900, 0.041f, 4.1f, 0.15f, theme.ribbons[2] },
	};
	constexpr int STEPS = 80;
	for (const auto &r : ribbons) {
		const float phase = (float)fmod(now * r.speed, 1.0) * 2.0f * (float)M_PI + r.phase;
		const auto edge = [&](float x) {
			const float a = x / r.length * 2.0f * (float)M_PI + phase;
			return r.y + r.amplitude * (sinf(a) + 0.35f * sinf(a * 2.0f + r.phase));
		};
		const uint32_t bright = colorAlpha(r.color, r.alpha * alpha), clear = colorAlpha(r.color, 0.0f);
		for (int i = 0; i < STEPS; i++) {
			const float t0 = (float)i / STEPS, t1 = (float)(i + 1) / STEPS;
			const float x0 = b.x + b.w * t0, x1 = b.x + b.w * t1;
			const float y0 = edge(1920.0f * t0), y1 = edge(1920.0f * t1);
			const auto quad = [&](float top, float bottom, uint32_t ct, uint32_t cb) {
				draw->V(x0, c.S(y0 + top), ct, 0, 0); draw->V(x1, c.S(y1 + top), ct, 0, 0); draw->V(x1, c.S(y1 + bottom), cb, 0, 0);
				draw->V(x0, c.S(y0 + top), ct, 0, 0); draw->V(x1, c.S(y1 + bottom), cb, 0, 0); draw->V(x0, c.S(y0 + bottom), cb, 0, 0);
			};
			quad(-3.0f, 0.0f, clear, bright);
			quad(0.0f, r.height, bright, clear);
		}
	}
	dc.Flush();
	dc.Begin();
}

std::string ClockText() {
	time_t now = time(nullptr);
	struct tm t{};
#if PPSSPP_PLATFORM(PS5)
	time_t local = now;
	uint64_t zone[2]{}, dst[2]{};
	if (sceKernelConvertUtcToLocaltime(now, &local, zone, dst) != 0)
		local = now;
	gmtime_r(&local, &t);
#else
	localtime_r(&now, &t);
#endif
	return StringFromFormat("%02d:%02d", t.tm_hour, t.tm_min);
}

void DrawWordmark(Canvas &c, bool name) {
	if (name)
		c.Text("PS5", 55, 65, 31, WHITE);
	if (name)
		c.Text("SXP", 55 + c.TextWidth("PS5", 31), 65, 31, CurrentTheme().accent);
	// The author, as on PS5SX2's shelf.
	float x = 56.0f;
	const auto handle = [&](const char *icon, const char *name) {
		c.Icon(ImageID(icon), x + 9, 98, 18, FAINT);
		c.Text(name, x + 25, 98, 17, FAINT);
		x += 25 + c.TextWidth(name, 17) + 22;
	};
	handle("I_LOGO_DISCORD", "sword.pdf");
	handle("I_LOGO_X", "@sword_pdf");
	c.Text(ClockText(), 1865, 65, 29, WHITE, ALIGN_RIGHT);
}

// As PS5SX2's: its sizes, and its symbols from PromptFont (the sans-serif's italic, see draw_text.cpp).
void DrawHints(Canvas &c, const std::vector<Hint> &hints) {
	static const struct { const char *name, *glyph; } symbols[] = {
		{ "x", "\xE2\x87\xA3" }, { "o", "\xE2\x87\xA2" }, { "triangle", "\xE2\x87\xA1" }, { "square", "\xE2\x87\xA0" },
		{ "leftright", "\xE2\x86\xA2" }, { "updown", "\xE2\x86\xA3" },
	};
	UIContext &dc = c.DC();
	const FontStyle symbolFont(FontFamily::SansSerifWide, std::max(6, (int)(c.S(32) / 1.25f + 0.5f)), FontStyleFlags::Italic);
	float x = 55.0f;
	const float y = 1029.0f;
	for (const Hint &hint : hints) {
		for (size_t i = 0; i < hint.buttons.size(); i++) {
			const std::string_view button = hint.buttons[i];
			if (i > 0)
				x += 4;
			const char *glyph = nullptr;
			for (const auto &symbol : symbols) {
				if (button == symbol.name)
					glyph = symbol.glyph;
			}
			if (glyph) {
				float w = 0.0f, h = 0.0f;
				dc.MeasureText(symbolFont, 1.0f, 1.0f, glyph, &w, &h);
				dc.DrawText(symbolFont, glyph, c.X(x), c.S(y), WHITE, ALIGN_VCENTER);
				x += w / c.S(1.0f);
			} else {
				const float w = c.TextWidth(button, 15, true) + 13;
				c.Round(x, y - 11, w, 22, 6, RGBA(255, 255, 255, 230));
				c.Text(button, x + w * 0.5f, y, 15, RGBA(20, 20, 36), ALIGN_HCENTER, true);
				x += w;
			}
		}
		x += 8;
		c.Text(hint.text, x, y, 20, DIM);
		x += c.TextWidth(hint.text, 20) + 28;
	}
}

Draw::Texture *Pictures::Get(Draw::DrawContext *draw, const Path &path) {
	auto [iter, inserted] = textures_.try_emplace(path.ToString(), nullptr);
	if (inserted && File::Exists(path))
		iter->second = CreateTextureFromFile(draw, path.c_str(), ImageFileType::DETECT, true);
	return iter->second;
}

void Pictures::Clear() {
	for (auto &[path, texture] : textures_) {
		if (texture)
			texture->Release();
	}
	textures_.clear();
}

bool FullView::Key(const KeyInput &key) {
	// Any button, also one that isn't mapped yet.
	if (IntroPlaying() && (key.flags & KeyInputFlags::DOWN)) {
		SkipIntro();
		return true;
	}
	int nav = -1;
	switch (key.keyCode) {
	case NKCODE_DPAD_UP: nav = (int)Nav::Up; break;
	case NKCODE_DPAD_DOWN: nav = (int)Nav::Down; break;
	case NKCODE_DPAD_LEFT: nav = (int)Nav::Left; break;
	case NKCODE_DPAD_RIGHT: nav = (int)Nav::Right; break;
	case NKCODE_BUTTON_1: nav = (int)Nav::Triangle; break;
	case NKCODE_BUTTON_4: nav = (int)Nav::Square; break;
	case NKCODE_BUTTON_5: nav = (int)Nav::R1; break;
	case NKCODE_BUTTON_6: nav = (int)Nav::L1; break;
	case NKCODE_BUTTON_10: nav = (int)Nav::Options; break;
	case NKCODE_BUTTON_THUMBR: nav = (int)Nav::R3; break;
	default:
		if (UI::IsAcceptKey(key))
			nav = (int)Nav::Accept;
		else if (UI::IsEscapeKey(key) && WantsBack())
			nav = (int)Nav::Back;
		break;
	}
	if (nav < 0)
		return false;
	std::lock_guard<std::mutex> guard(lock_);
	if (key.flags & KeyInputFlags::DOWN) {
		if (!(key.flags & KeyInputFlags::IS_REPEAT)) {
			pressed_.push_back((Nav)nav);
			held_ = nav <= (int)Nav::Right ? nav : -1;
			heldAt_ = time_now_d();
			nextRepeat_ = heldAt_ + 0.35;
		}
	} else if ((key.flags & KeyInputFlags::UP) && held_ == nav) {
		held_ = -1;
	}
	return true;
}

void FullView::Axis(const AxisInput &axis) {
	if (axis.axisId == JOYSTICK_AXIS_Z)
		stickX_ = axis.value;
	bool *down = axis.axisId == JOYSTICK_AXIS_LTRIGGER ? &l2_ : axis.axisId == JOYSTICK_AXIS_RTRIGGER ? &r2_ : nullptr;
	if (!down)
		return;
	// Lets go lower than it presses, so it doesn't chatter.
	const bool now = axis.value > (*down ? 0.3f : 0.5f);
	if (now && !*down) {
		std::lock_guard<std::mutex> guard(lock_);
		pressed_.push_back(down == &l2_ ? Nav::L2 : Nav::R2);
	}
	*down = now;
}

void FullView::Update() {
	UI::View::Update();
	std::vector<Nav> pressed;
	bool repeat = false;
	Nav held{};
	{
		std::lock_guard<std::mutex> guard(lock_);
		pressed.swap(pressed_);
		const double now = time_now_d();
		if (held_ >= 0 && now >= nextRepeat_) {
			repeat = true;
			held = (Nav)held_;
			// Along the shelf slower at first, so that each case is seen.
			nextRepeat_ = now + (held <= Nav::Down ? 0.085 : now - heldAt_ > 1.5 ? 0.055 : 0.11);
		}
	}
	for (Nav nav : pressed)
		OnNav(nav, false);
	if (repeat)
		OnNav(held, true);
}

const Row *Sheet::Focused() const {
	if (tabs.empty() || row < 0 || row >= (int)Rows().size())
		return nullptr;
	return &Rows()[row];
}

void Sheet::MoveRow(int by) {
	const std::vector<Row> &rows = Rows();
	const int count = (int)rows.size();
	if (count == 0)
		return;
	int next = row + by;
	if (rows[row].tile) {
		// Two a line.
		int first = row, last = row;
		while (first > 0 && rows[first - 1].tile)
			first--;
		while (last + 1 < count && rows[last + 1].tile)
			last++;
		next = row + by * 2;
		if (next > last)
			next = (row - first) / 2 < (last - first) / 2 ? last : last + 1;
		else if (next < first)
			next = first - 1;
	} else if (by < 0 && next >= 0 && rows[next].tile) {
		int first = next;
		while (first > 0 && rows[first - 1].tile)
			first--;
		next = first + (next - first) / 2 * 2;
	}
	next = std::clamp(next, 0, count - 1);
	if (next != row) {
		row = next;
		UI::PlayUISound(UI::UISound::SELECT);
	}
}

void Sheet::SetTab(int newTab) {
	newTab = std::clamp(newTab, 0, (int)tabs.size() - 1);
	if (newTab != tab) {
		path.clear();
		Retire(std::move(pageRows_));
		tab = newTab;
		row = 0;
		scroll_ = 0.0f;
		UI::PlayUISound(UI::UISound::SELECT);
	}
}

void Sheet::Retire(std::vector<Row> &&rows) {
	retired_.push_back(std::move(rows));
	if (retired_.size() > 8)
		retired_.erase(retired_.begin());
	rows.clear();
}

void Sheet::SetTabs(std::vector<Tab> newTabs) {
	for (Tab &old : tabs)
		Retire(std::move(old.rows));
	tabs = std::move(newTabs);
	tab = std::clamp(tab, 0, (int)tabs.size() - 1);
	Refresh();
}

void Sheet::Open(Page page) {
	page.from = row;
	path.push_back(std::move(page));
	row = 0;
	scroll_ = 0.0f;
	pageAt_ = time_now_d();
	Refresh();
}

bool Sheet::Up() {
	if (path.empty())
		return false;
	row = path.back().from;
	path.pop_back();
	scroll_ = 0.0f;
	pageAt_ = time_now_d();
	Refresh();
	return true;
}

void Sheet::Refresh() {
	Retire(std::move(pageRows_));
	while (!path.empty()) {
		pageRows_ = path.back().build();
		if (!pageRows_.empty())
			break;
		row = path.back().from;
		path.pop_back();  // One game may have nothing of its own there.
	}
	row = std::clamp(row, 0, std::max(0, (int)Rows().size() - 1));
}

bool Sheet::Handle(Nav nav, bool repeat) {
	const Row *focused = Focused();
	const bool enabled = focused && (!focused->enabled || focused->enabled());
	switch (nav) {
	case Nav::Up: MoveRow(-1); return true;
	case Nav::Down: MoveRow(1); return true;
	case Nav::L2: SetTab(tab - 1); return true;
	case Nav::R2: SetTab(tab + 1); return true;
	case Nav::L1:
	case Nav::R1:
		if (HasScope() && thisGame != (nav == Nav::L1))
		{
			const std::function<void(bool)> change = onScope;  // It makes the sheet's rows again.
			change(nav == Nav::L1);
		}
		return true;
	case Nav::Left:
	case Nav::Right: {
		if (!focused)
			return true;
		const int by = nav == Nav::Left ? -1 : 1;
		if (focused->tile) {
			int first = row;
			while (first > 0 && Rows()[first - 1].tile)
				first--;
			const int next = row + by;
			if (((row - first) % 2 == 0) == (by > 0) && next >= 0 && next < (int)Rows().size() && Rows()[next].tile) {
				row = next;
				UI::PlayUISound(UI::UISound::SELECT);
			}
		} else if (focused->change && enabled) {
			const std::function<void(int)> change = focused->change;
			change(repeat && focused->fast ? by * 5 : by);
			UI::PlayUISound(UI::UISound::SELECT);
		} else if (focused->change && focused->why && !repeat) {
			focused->why();
		}
		return true;
	}
	case Nav::Accept:
		if (enabled) {
			// The row's own, as it may make the rows again.
			const std::function<void()> click = focused->click;
			const std::function<void(int)> change = focused->change;
			UI::PlayUISound(UI::UISound::CONFIRM);
			if (click)
				click();
			else if (change)
				change(1);
		} else if (focused && focused->why) {
			focused->why();
		}
		return true;
	case Nav::Triangle:
		if (enabled && focused->reset) {
			const std::function<void()> reset = focused->reset;
			reset();
			UI::PlayUISound(UI::UISound::SELECT);
		}
		return true;
	default:
		return false;
	}
}

std::vector<Hint> Sheet::Hints(const char *circle) const {
	std::vector<Hint> hints{ { { "updown" }, "Move" } };
	if (const Row *focused = Focused()) {
		if (focused->change)
			hints.push_back({ { "leftright" }, focused->click ? "Slot" : "Change" });
		if (focused->click)
			hints.push_back({ { "x" }, focused->clickHint });
		if (focused->reset)
			hints.push_back({ { "triangle" }, "Reset" });
	}
	hints.push_back({ { "o" }, path.empty() ? circle : "Back" });
	if (HasScope())
		hints.push_back({ { "L1", "R1" }, "This game / All games" });
	hints.push_back({ { "L2", "R2" }, tabs.size() > 3 ? "Tabs" : "Settings / Controls / Achievements" });
	return hints;
}

void Sheet::Draw(Canvas &c, float dx, float bottom) {
	UIContext &dc = c.DC();
	const float x = 1105.0f + dx, inner = x + 32.0f;
	constexpr float WIDTH = 760.0f, INNER = 696.0f, TOP = 102.0f, HEIGHT = 867.0f;
	c.Halo(x, TOP, WIDTH, HEIGHT, 40, RGBA(0, 0, 0, 150));
	const Theme &theme = CurrentTheme();
	c.Round(x, TOP, WIDTH, HEIGHT, 22, colorAlpha(theme.panel, 0.965f));
	c.RoundLine(x, TOP, WIDTH, HEIGHT, 22, colorAlpha(theme.line, 0.235f));

	float titleX = inner;
	if (titleIcon.isValid()) {
		c.Icon(titleIcon, inner + 12, 150, 24, theme.accent);
		titleX += 36;
	}
	c.TextFit(title, titleX, 150, HasScope() ? 470 : INNER - 40, 27, WHITE);
	if (HasScope()) {
		const auto pill = [&](float px, float w, const char *text, bool on) {
			c.Round(px, 136, w, 30, 15, on ? RGBA(238, 236, 248) : RGBA(255, 255, 255, 24));
			c.Text(text, px + w * 0.5f, 151, 17, on ? RGBA(20, 18, 34) : DIM, ALIGN_HCENTER);
		};
		pill(inner + INNER - 200, 98, "This game", thisGame);
		pill(inner + INNER - 94, 94, "All games", !thisGame);
	}

	// Tabs.
	c.Round(inner, 187, INNER, 37, 18, RGBA(255, 255, 255, 14));
	const float tabLeft = inner + 40, tabWidth = (INNER - 80) / std::max<size_t>(1, tabs.size());
	for (int side = 0; side < 2; side++) {
		const float px = side ? inner + INNER - 32 : inner + 8;
		c.Round(px, 195, 24, 20, 5, RGBA(232, 230, 245));
		c.Text(side ? "R2" : "L2", px + 12, 205, 14, RGBA(20, 18, 34), ALIGN_HCENTER, true);
	}
	for (int i = 0; i < (int)tabs.size(); i++) {
		if (i == tab)
			c.Round(tabLeft + i * tabWidth, 190, tabWidth, 31, 15, RGBA(238, 236, 248));
		c.Text(tabs[i].title, tabLeft + (i + 0.5f) * tabWidth, 205, 19, i == tab ? RGBA(20, 18, 34) : DIM, ALIGN_HCENTER);
	}
	c.Rect(inner, 243, INNER, 1, RGBA(255, 255, 255, 28));
	if (tabs.empty())
		return;

	// Rows, in groups with a card behind each. The measures are PS5SX2's.
	const std::vector<Row> &rows = Rows();
	constexpr float ROW = 52.0f, GAP = 14.0f, HEADER = 30.0f, TILE = 72.0f, TILE_GAP = 8.0f;
	const float cardX = x + 17, cardW = WIDTH - 34, tileW = (cardW - TILE_GAP) * 0.5f;
	const float rise = 14.0f * (1.0f - Smooth((float)(time_now_d() - pageAt_) * 5.0f));
	const float listBottom = bottom - 112.0f;
	float listTop = 254.0f;
	const auto iconTile = [&](float px, float py, float size, ImageID icon, uint32_t color, bool lit) {
		c.Round(px, py, size, size, size * 0.3f, colorAlpha(color, lit ? 0.36f : 0.22f));
		const auto up = [&](int shift) { const int v = (color >> shift) & 0xFF; return v + (255 - v) * 34 / 100; };
		c.Icon(icon, px + size * 0.5f, py + size * 0.5f, size * 0.54f, RGBA(up(0), up(8), up(16)));
	};
	if (!path.empty()) {
		const Page &page = path.back();
		c.Icon(ImageID("I_CHEVRON_LEFT"), inner + 2, listTop + 30, 17, FAINT);
		iconTile(inner + 18, listTop + 11, 38, page.icon, page.color ? page.color : theme.focus, true);
		c.TextFit(page.title, inner + 70, listTop + (page.note.empty() ? 30 : 20), INNER - 80, 24, WHITE);
		if (!page.note.empty())
			c.TextFit(page.note, inner + 70, listTop + 45, INNER - 80, 15, DIM);
		listTop += 66.0f;
	}
	struct Place { float x, y, w, h; };
	std::vector<Place> places(rows.size());
	float height = 0.0f;
	for (size_t i = 0; i < rows.size();) {
		if (rows[i].tile) {
			height += i > 0 ? GAP : 0.0f;
			const size_t first = i;
			for (; i < rows.size() && rows[i].tile; i++) {
				const size_t n = i - first;
				places[i] = { cardX + (n % 2) * (tileW + TILE_GAP), height + (n / 2) * (TILE + TILE_GAP), tileW, TILE };
			}
			height = places[i - 1].y + TILE;
			continue;
		}
		if (rows[i].group && i > 0)
			height += GAP;
		if (rows[i].group && !rows[i].header.empty())
			height += HEADER;
		places[i] = { cardX, height, cardW, ROW };
		height += ROW;
		i++;
	}
	const auto starts = [&](size_t i) { return rows[i].group || rows[i].tile || i == 0 || rows[i - 1].tile; };
	if (!rows.empty()) {
		const float view = listBottom - listTop;
		const Place &at = places[row];
		// With a bit of what's next to it, and its group's name.
		const float before = at.y <= HEADER + 1.0f ? at.y : rows[row].group && !rows[row].header.empty() ? HEADER : ROW * 0.5f;
		float target = scroll_;
		if (at.y - before < target)
			target = at.y - before;
		if (at.y + at.h + ROW * 0.5f > target + view)
			target = at.y + at.h + ROW * 0.5f - view;
		target = std::clamp(target, 0.0f, std::max(0.0f, height - view));
		scroll_ += (target - scroll_) * 0.3f;
		if (fabsf(target - scroll_) < 0.5f)
			scroll_ = target;
	}
	dc.Flush();
	dc.PushScissor(c.B(x + 1, listTop - 2, WIDTH - 2, listBottom - listTop + 2));
	const float shift = listTop - scroll_ + rise;
	for (size_t i = 0; i < rows.size();) {
		size_t end = i + 1;
		while (end < rows.size() && !starts(end))
			end++;
		const Place &a = places[i], &b = places[end - 1];
		c.Round(a.x, a.y + shift, a.w, b.y + b.h - a.y, 14, RGBA(255, 255, 255, 13));
		if (rows[i].group && !rows[i].header.empty()) {
			std::string name = rows[i].header;
			for (char &letter : name)
				letter = letter >= 'a' && letter <= 'z' ? letter - 32 : letter;
			c.TextFit(name, a.x + 10, a.y + shift - 14, INNER, 13, FAINT);
		}
		i = end;
	}
	for (size_t i = 0; i < rows.size(); i++) {
		const Row &r = rows[i];
		const Place &p = places[i];
		const float y = p.y + shift, middle = y + p.h * 0.5f;
		if (y > listBottom || y + p.h < listTop)
			continue;
		const bool focused = (int)i == row, enabled = !r.enabled || r.enabled();
		const float dim = enabled ? 1.0f : 0.4f;
		if (r.tile) {
			if (focused) {
				c.Round(p.x, y, p.w, p.h, 14, RGBA(255, 255, 255, 30));
				c.RoundLine(p.x, y, p.w, p.h, 14, theme.accent);
			}
			iconTile(p.x + 13, middle - 19, 38, r.icon, r.color, focused);
			c.TextFit(r.title, p.x + 64, middle - 12, p.w - 74, 20, WHITE);
			c.TextFit(r.note, p.x + 64, middle + 13, p.w - 74, 14, focused ? DIM : FAINT);
			continue;
		}
		const bool icon = r.icon.isValid();
		const float textX = icon ? inner + 46 : inner + 4;
		if (focused) {
			c.Round(p.x, y + 2, p.w, p.h - 4, 12, RGBA(255, 255, 255, 38));
			c.Round(p.x + 5, middle - 11, 4, 22, 2, theme.accent);
		} else if (!starts(i) && (int)i != row + 1) {
			c.Rect(textX, y, inner + INNER - textX, 1, RGBA(255, 255, 255, 16));
		}
		if (icon) {
			c.Round(inner + 1, middle - 16, 32, 32, 9, focused ? colorAlpha(theme.focus, 0.39f) : RGBA(255, 255, 255, 22));
			c.Icon(r.icon, inner + 17, middle, 18, alphaMul(focused ? WHITE : DIM, dim));
		}
		const std::string value = r.value ? r.value() : "";
		float right = inner + INNER - 6;
		if (focused && r.change && enabled) {
			c.Icon(ImageID("I_CHEVRON_RIGHT"), right - 6, middle, 16, WHITE);
			right -= 22;
		} else if (r.click && value.empty()) {
			c.Icon(ImageID("I_CHEVRON_RIGHT"), right - 6, middle, 16, alphaMul(DIM, dim));
		}
		float valueWidth = 0.0f;
		if (!value.empty()) {
			valueWidth = std::min(c.TextWidth(value, 19), 320.0f);
			c.TextFit(value, right, middle, valueWidth + 4, 19, alphaMul(focused ? theme.accent : DIM, dim), ALIGN_RIGHT);
			if (focused && r.change && enabled)
				c.Icon(ImageID("I_CHEVRON_LEFT"), right - valueWidth - 18, middle, 16, WHITE);
		}
		c.TextFit(r.title, textX, middle, inner + INNER - 50 - valueWidth - textX, 21, alphaMul(WHITE, dim));
	}
	dc.Flush();
	dc.PopScissor();

	c.Rect(inner, bottom - 108, INNER, 1, RGBA(255, 255, 255, 28));
	if (const Row *focused = Focused())
		c.TextBox(focused->describe ? focused->describe() : focused->tile ? focused->note : focused->description, inner, bottom - 94, INNER, 84, 18, DIM);
}

// The rows.

static void Changed(bool size = false) {
	System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
	if (size)
		System_PostUIMessage(UIMessage::GPU_RENDER_RESIZED);
}

// A setting of a game goes back to what all games have, one of all games to PPSSPP's default.
void ResetSetting(void *setting) {
	const ConfigSettingRef *ref = Config::FindSetting(setting);
	if (ref && g_Config.IsGameSpecific()) {
		IniFile ini;
		if (ini.Load(g_Config.IniFilename())) {
			const Section *section = ini.GetSection(ref->section);
			if (section && ref->setting->ReadFromIniSection(ref->block, section, false))
				return;
		}
	}
	Config::RestoreSettingToDefault(setting);
}

struct Option {
	int value;
	const char *text;
};

static Row Choice(const char *icon, const char *title, const char *description, int *setting, std::vector<Option> options, bool size = false) {
	Row row;
	row.icon = ImageID(icon);
	row.title = title;
	row.description = description;
	row.value = [=]() -> std::string {
		for (const Option &o : options) {
			if (o.value == *setting)
				return o.text;
		}
		return StringFromFormat("%d", *setting);
	};
	row.change = [=](int by) {
		int at = 0;
		for (int i = 0; i < (int)options.size(); i++) {
			if (options[i].value == *setting)
				at = i;
		}
		const int count = (int)options.size();
		*setting = options[(at + by + count) % count].value;
		Changed(size);
	};
	row.reset = [=] {
		ResetSetting(setting);
		Changed(size);
	};
	return row;
}

static Row Toggle(const char *icon, const char *title, const char *description, bool *setting, bool size = false) {
	Row row;
	row.icon = ImageID(icon);
	row.title = title;
	row.description = description;
	row.value = [=]() { return std::string(*setting ? "On" : "Off"); };
	row.change = [=](int) {
		*setting = !*setting;
		Changed(size);
	};
	row.reset = [=] {
		ResetSetting(setting);
		Changed(size);
	};
	return row;
}

static Row Link(const char *icon, const char *title, const char *description, std::function<void()> click) {
	Row row;
	row.icon = ImageID(icon);
	row.title = title;
	row.description = description;
	row.click = std::move(click);
	return row;
}

std::vector<Row> PictureRows() {
	DisplayLayoutConfig *layout = &g_Config.displayLayoutLandscape;
	std::vector<Row> rows{
		Toggle("I_NONE", "Stretch to the screen", "The PSP's screen is a little less wide than a TV's. On fills the last few pixels at the sides.", &layout->bDisplayStretch, true),
		Choice("I_NONE", "Screen filter", "How the picture is fitted to the screen: smooth, or with hard pixels.",
			&layout->iDisplayFilter, { { SCALE_LINEAR, "Smooth" }, { SCALE_NEAREST, "Sharp pixels" } }),
		Choice("I_NONE", "Info box", "The box in the top right corner of a game. Load is how busy the PSP's processor (CPU) and the drawing (GFX) are, in percent of a core.",
			&g_Config.iInfoBox, { { 0, "Off" }, { 1, "FPS" }, { 2, "FPS + load" } }),
		Toggle("I_NONE", "FPS graph", "A blue graph of the last minute's frame rate in the top right corner. It shows with the info box off too.", &g_Config.bFpsGraph),
	};
	for (Row &row : rows)
		row.icon = ImageID::invalid();
	return rows;
}

Row ThemeRow() {
	Row row;
	row.icon = ImageID("I_SLIDERS");
	row.title = "Theme";
	row.description = "The colors of PS5SXP, for the shelf and the menus. The same for every game.";
	row.value = [] { return std::string(CurrentTheme().label); };
	row.change = [](int by) {
		constexpr int COUNT = (int)ARRAY_SIZE(THEMES);
		g_Config.sThemeName = THEMES[(ThemeIndex() + (by < 0 ? -1 : 1) + COUNT) % COUNT].name;
		UpdateTheme();
	};
	row.reset = [] {
		g_Config.sThemeName = THEMES[0].name;
		UpdateTheme();
	};
	return row;
}

Row ShelfRow() {
	return Choice("I_UMD", "Shelf shows", "Games in their cases, or as UMD discs with their own art. The same for every game.", &g_Config.iShelfItems,
		{ { 0, "Cases" }, { 1, "UMD discs" } });
}

// Whether the installer's logger sends each session's report (installer/README.md).
Row LogsRow() {
#if PPSSPP_PLATFORM(PS5)
	const auto wanted = [] { return PS5_LogsWanted(); };
	const auto set = [](bool on) { PS5_SetLogsWanted(on); };
#else
	static bool on = true;
	const auto wanted = [] { return on; };
	const auto set = [](bool value) { on = value; };
#endif
	Row row;
	row.icon = ImageID("I_FILE");
	row.title = "Session logs";
	row.description = "After a game or a crash, PS5SXP's log and settings go to the developer, to find problems. No names, addresses, saves or list of games.";
	row.value = [=]() -> std::string { return wanted() ? "Sent" : "Off"; };
	row.change = [=](int) { set(!wanted()); };
	row.reset = [=] { set(true); };
	return row;
}

// Cross looks for a newer release, and twice gets it.
Row UpdateRow() {
	static double armedUntil;
	Row row;
	row.icon = ImageID("I_DOWNLOAD");
	row.title = "System update";
	row.value = []() -> std::string {
		const UpdateStatus status = GetUpdateStatus();
		switch (status.state) {
		case UpdateStatus::CHECKING: return "Checking...";
		case UpdateStatus::CURRENT: return "Up to date";
		case UpdateStatus::AVAILABLE: return time_now_d() < armedUntil ? "Press again" : "Get " + VersionOf(status.tag);
		case UpdateStatus::FAILED: return "Try again";
		case UpdateStatus::STARTING:
		case UpdateStatus::STARTED: return "Starting...";
		default: return PS5SXP_VERSION;
		}
	};
	row.describe = []() -> std::string {
		const UpdateStatus status = GetUpdateStatus();
		switch (status.state) {
		case UpdateStatus::AVAILABLE:
			return "PS5SXP " + VersionOf(status.tag) + " is out. Cross twice: PS5SXP closes, the update is installed and PS5SXP opens again. Games, saves and settings stay.";
		case UpdateStatus::FAILED: return status.error;
		case UpdateStatus::STARTED: return "PS5SXP closes now and opens again when the update is in.";
		default: return "This is PS5SXP " PS5SXP_VERSION ". Cross looks for a newer one.";
		}
	};
	row.click = [] {
		if (GetUpdateStatus().state != UpdateStatus::AVAILABLE) {
			CheckForUpdate();
		} else if (time_now_d() < armedUntil) {
			armedUntil = 0.0;
			InstallUpdate();
		} else {
			armedUntil = time_now_d() + 4.0;
		}
	};
	return row;
}

static Row FrameGenRow() {
	Row row = Choice("I_DISPLAY", "Frame generation", "", &g_Config.iFrameGen, { { (int)FrameGenMode::OFF, "Off" }, { (int)FrameGenMode::FSR3, "FSR 3" }, { (int)FrameGenMode::LSFG4, "Lossless 4.0" } });
	row.describe = []() -> std::string {
		const std::string status = g_Config.iFrameGen ? SXFrameGen::Status() : "";
		return "Makes a frame between two of the game's, for smoother motion with a little more delay. 60 fps games need a 120 Hz display." + (status.empty() ? "" : " " + status);
	};
	return row;
}

// The everyday settings and the categories. The rest is on the categories' pages.
Sheet::Tab SettingsTab(SheetHost *host, bool thisGame, bool inGame) {
	Sheet::Tab tab{ "Settings", {} };
	tab.rows.push_back(Choice("I_FULLSCREEN", "Resolution", "What the game is drawn at. 4x is about 1080p, 8x about 4K and 12x about 6K, which is heavy. Auto fits the screen.",
		&g_Config.iInternalResolution, { { 0, "Auto" }, { 1, "1x (PSP)" }, { 2, "2x" }, { 3, "3x" }, { 4, "4x (1080p)" }, { 5, "5x" }, { 6, "6x (1440p+)" }, { 7, "7x" }, { 8, "8x (4K)" }, { 9, "9x" }, { 10, "10x" }, { 11, "11x" }, { 12, "12x (6K)" } }, true));
	tab.rows.push_back(Choice("I_FAST_FORWARD", "PSP clock", "Runs the PSP's processor faster than the game asks for. Smooths out games that slowed down on a real PSP. Can break others.",
		&g_Config.iLockedCPUSpeed, { { 0, "Game's own" }, { 222, "222 MHz" }, { 266, "266 MHz" }, { 333, "333 MHz" }, { 444, "444 MHz" }, { 555, "555 MHz" } }));
	tab.rows.push_back(FrameGenRow());
	tab.rows.push_back(ThemeRow());
	if (!inGame)
		tab.rows.push_back(ShelfRow());
	for (Row &tile : CategoryTiles(host, thisGame, inGame))
		tab.rows.push_back(std::move(tile));
	return tab;
}

Sheet::Tab ControlsTab(SheetHost *host, bool thisGame) {
	ScreenManager *screens = host->PageScreenManager();
	const Path gamePath = host->path;
	Sheet::Tab tab{ "Controls", {} };
	tab.rows.push_back(Link("I_CONTROLLER", "Buttons", "Which button of the controller does what.", [=] { screens->push(new ControlMappingScreen(gamePath)); }));
	tab.rows.push_back(Link("I_STICK", "Stick calibration", "Shows what the stick sends, with its dead zone and shape.", [=] { screens->push(new AnalogCalibrationScreen(gamePath)); }));
	const auto percent = [](const char *icon, const char *title, const char *description, float *setting, float low, float high) {
		Row row;
		row.icon = ImageID(icon);
		row.title = title;
		row.description = description;
		row.value = [=] { return StringFromFormat("%d%%", (int)lroundf(*setting * 100.0f)); };
		row.change = [=](int by) { *setting = std::clamp(roundf(*setting * 20.0f + by) / 20.0f, low, high); };
		row.reset = [=] { ResetSetting(setting); };
		return row;
	};
	Row zone = percent("I_MOVE", "Dead zone", "How far the stick moves before the game notices. Raise it if a game drifts.", &g_Config.fAnalogDeadzone, 0.0f, 0.5f);
	zone.group = true;
	tab.rows.push_back(std::move(zone));
	tab.rows.push_back(percent("I_SLIDERS", "Sensitivity", "How soon the stick counts as pushed all the way.", &g_Config.fAnalogSensitivity, 0.5f, 2.0f));
	for (Row &row : ControlRows(host, thisGame))
		tab.rows.push_back(std::move(row));
	return tab;
}

Sheet::Tab AchievementsTab(ScreenManager *screens, const Path &gamePath, bool inGame) {
	Sheet::Tab tab{ "Achievements", {} };
	Row on = Toggle("I_RETROACHIEVEMENTS_LOGO", "RetroAchievements", "Earns achievements for PSP games, with a free account from retroachievements.org.", &g_Config.bAchievementsEnable);
	on.enabled = [=] { return !inGame; };
	tab.rows.push_back(std::move(on));
	Row hardcore = Toggle("I_ACHIEVEMENT", "Hardcore mode", "Points count double. No loading of save states, no cheats.", &g_Config.bAchievementsHardcoreMode);
	hardcore.enabled = [=] { return g_Config.bAchievementsEnable && !inGame; };
	tab.rows.push_back(std::move(hardcore));
	if (inGame) {
		Row list = Link("I_ACHIEVEMENT", "This game's achievements", "The ones you have and the ones still to get.", [=] { screens->push(new RetroAchievementsListScreen(gamePath)); });
		list.enabled = [] { return g_Config.bAchievementsEnable && Achievements::HasAchievementsOrLeaderboards(); };
		list.group = true;
		tab.rows.push_back(std::move(list));
	}
	Row account = Link("I_GEAR", "Account and options", "Sign in, sounds and what's shown during a game.", [=] { screens->push(new RetroAchievementsSettingsScreen(gamePath)); });
	account.value = [] { return std::string(Achievements::IsLoggedIn() ? g_Config.sAchievementsUserName : "Not signed in"); };
	account.group = true;
	tab.rows.push_back(std::move(account));
	return tab;
}

}  // namespace SX
