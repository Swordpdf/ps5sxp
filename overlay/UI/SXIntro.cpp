// PS5SXP: the animation when the title starts. Two streaks of light trace a UMD's rim, the disc forms and turns until only its
// edge is seen, and that line opens into the name.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "ppsspp_config.h"
#include "Common/Data/Color/RGBAUtil.h"
#include "Common/Math/math_util.h"
#include "Common/Render/DrawBuffer.h"
#include "Common/TimeUtil.h"
#include "UI/SXIntro.h"
#include "UI/SXUI.h"

namespace SX {

// Seconds. The rim is closed at RIM, the disc is edge-on at OPEN and the name is there at NAMED. At LEAVE it goes to its corner and the
// shelf shows.
constexpr float RIM = 0.95f, OPEN = 1.75f, NAMED = 2.55f, LEAVE = 3.35f, END = 4.15f;
constexpr float SIZE = 230.0f, CORNER = 31.0f, CENTRE_X = 960.0f, CENTRE_Y = 510.0f, LENS = 1500.0f;
constexpr float RADIUS = 325.0f, THICK = 7.0f;

static float g_time = 0.0f;
static double g_last = 0.0;
static bool g_skip = false;
static bool g_left = false;
static bool g_done = [] {
#if PPSSPP_PLATFORM(PS5)
	return false;
#else
	return getenv("SX_INTRO") == nullptr;
#endif
}();

bool IntroPlaying() {
	return !g_done;
}

bool IntroWaiting() {
	return !g_done && g_last == 0.0;
}

void SkipIntro() {
	g_skip = true;
}

static float Mix(float a, float b, float t) { return a + (b - a) * t; }
static float Part(float from, float to) { return std::clamp((g_time - from) / (to - from), 0.0f, 1.0f); }
static float EaseOut(float t) { return 1.0f - powf(1.0f - t, 3.0f); }
static float EaseOutLong(float t) { return t >= 1.0f ? 1.0f : 1.0f - powf(1.0f - t, 5.0f); }
static float Random(int i, int n) { const float v = sinf(i * 127.1f + n * 311.7f) * 43758.547f; return v - floorf(v); }

static uint32_t Blend(uint32_t a, uint32_t b, float t) {
	t = std::clamp(t, 0.0f, 1.0f);
	uint32_t out = 0xFF000000;
	for (int shift = 0; shift < 24; shift += 8)
		out |= (uint32_t)Mix((float)((a >> shift) & 0xFF), (float)((b >> shift) & 0xFF), t) << shift;
	return out;
}

// How the disc stands: it leans back at first, and turns ever faster until its edge points at the viewer.
struct Pose {
	float yaw, pitch, scale;
	// r is from the middle to the rim, z along the axis.
	void At(float r, float a, float z, float *x, float *y) const {
		const float px = cosf(a) * r, py = sinf(a) * r;
		const float qy = py * cosf(pitch) - z * sinf(pitch), qz = py * sinf(pitch) + z * cosf(pitch);
		const float wx = px * cosf(yaw) - qz * sinf(yaw), wz = px * sinf(yaw) + qz * cosf(yaw);
		const float w = 1.0f + wz * scale / LENS;
		*x = CENTRE_X + wx * scale / w;
		*y = CENTRE_Y + qy * scale / w;
	}
};

static Pose DiscPose() {
	const float t = Part(0.0f, OPEN);
	return { Mix(-0.55f, 1.5f * PI, t * t * t * 0.75f + t * 0.25f), 0.95f * (1.0f - Smooth(Part(0.0f, OPEN - 0.25f))), Mix(1.16f, 1.0f, EaseOut(t)) };
}

struct Pen {
	Canvas &c;
	DrawBuffer *draw;
	explicit Pen(Canvas &canvas) : c(canvas), draw(canvas.DC().Draw()) {
		c.DC().Flush();
		c.DC().BeginNoTex();
	}
	~Pen() {
		c.DC().Flush();
		c.DC().Begin();
	}
	void V(float x, float y, uint32_t color) { draw->V(c.X(x), c.S(y), color, 0.0f, 0.0f); }
	// A piece of a ring between two radii and two angles.
	void Cell(const Pose &pose, float r0, float r1, float a0, float a1, float z0, float z1, uint32_t c00, uint32_t c10, uint32_t c11, uint32_t c01) {
		float x[4], y[4];
		pose.At(r0, a0, z0, &x[0], &y[0]);
		pose.At(r1, a0, z1, &x[1], &y[1]);
		pose.At(r1, a1, z1, &x[2], &y[2]);
		pose.At(r0, a1, z0, &x[3], &y[3]);
		V(x[0], y[0], c00); V(x[1], y[1], c10); V(x[2], y[2], c11);
		V(x[0], y[0], c00); V(x[2], y[2], c11); V(x[3], y[3], c01);
	}
};

// The disc's surface: metal at the hub, then tracks that split the light into the theme's colors.
static void DrawDisc(Canvas &c, const Pose &pose, float alpha) {
	if (alpha <= 0.0f)
		return;
	const Theme &theme = CurrentTheme();
	constexpr int SEGMENTS = 144;
	// Radius, how bright the metal is, how much color, how solid.
	static const struct { float r, metal, color, solid; } rings[] = {
		{ 0.095f, 0.55f, 0.0f, 0.0f }, { 0.105f, 0.95f, 0.0f, 1.0f }, { 0.125f, 0.50f, 0.0f, 1.0f }, { 0.255f, 0.62f, 0.0f, 1.0f }, { 0.268f, 1.0f, 0.0f, 1.0f },
		{ 0.280f, 0.10f, 0.0f, 0.9f }, { 0.365f, 0.12f, 0.1f, 0.9f }, { 0.375f, 0.55f, 0.6f, 1.0f }, { 0.52f, 0.36f, 0.9f, 1.0f }, { 0.68f, 0.40f, 1.0f, 1.0f },
		{ 0.84f, 0.38f, 1.0f, 1.0f }, { 0.945f, 0.48f, 0.8f, 1.0f }, { 0.955f, 0.12f, 0.0f, 0.9f }, { 0.985f, 0.95f, 0.0f, 1.0f }, { 1.0f, 0.95f, 0.0f, 0.0f },
	};
	constexpr int RINGS = (int)(sizeof(rings) / sizeof(rings[0]));
	const float light = 0.7f + pose.yaw * 1.15f;
	const auto shade = [&](int ring, float a) {
		const auto &r = rings[ring];
		// Light on a disc: narrow fans that face each other, and turn as it does.
		const float bend = r.r * 0.35f;
		const float fan = powf(fabsf(cosf(a - light - bend)), 26.0f), second = powf(fabsf(cosf(a - light - 1.15f + bend)), 44.0f);
		const float wide = 0.5f + 0.5f * cosf(2.0f * (a - light));
		const float hue = r.r * 1.7f + 2.2f * sinf(a - light) + 0.4f;
		const float third = hue - 3.0f * floorf(hue / 3.0f);
		const int from = std::min(2, (int)third);
		const uint32_t rainbow = Blend(theme.ribbons[from], theme.ribbons[(from + 1) % 3], Smooth(third - from));
		const uint32_t base = Blend(theme.bottom, Blend(theme.light, WHITE, 0.55f), r.metal * (0.22f + 0.34f * wide));
		uint32_t color = Blend(base, rainbow, r.color * (0.16f + 0.62f * wide * wide));
		color = Blend(color, WHITE, std::min(1.0f, (0.88f * fan + 0.55f * second) * (0.35f + r.metal)));
		return colorAlpha(color, alpha * r.solid);
	};
	Pen pen(c);
	for (int i = 0; i < SEGMENTS; i++) {
		const float a0 = i * 2.0f * PI / SEGMENTS, a1 = (i + 1) * 2.0f * PI / SEGMENTS;
		uint32_t in0 = shade(0, a0), in1 = shade(0, a1);
		for (int ring = 1; ring < RINGS; ring++) {
			const uint32_t out0 = shade(ring, a0), out1 = shade(ring, a1);
			pen.Cell(pose, rings[ring - 1].r * RADIUS, rings[ring].r * RADIUS, a0, a1, 0.0f, 0.0f, in0, out0, out1, in1);
			in0 = out0;
			in1 = out1;
		}
	}
}

// The rim: a line of light, drawn by two streaks from opposite sides. They leave a soft light around it.
static void DrawRim(Canvas &c, const Pose &pose, float alpha) {
	const Theme &theme = CurrentTheme();
	const float drawn = Part(0.05f, RIM), t = drawn * drawn * (3.0f - 2.0f * drawn);
	if (t <= 0.0f || alpha <= 0.0f)
		return;
	const float closed = Part(RIM - 0.1f, RIM + 0.45f), head = -0.4f + t * 1.35f * PI, length = std::max(0.02f, t * PI);
	const uint32_t hot = Blend(theme.accent, WHITE, 0.75f);
	constexpr int SEGMENTS = 96;
	{
		Pen pen(c);
		for (int side = 0; side < 2; side++) {
			for (int i = 0; i < SEGMENTS; i++) {
				const float f0 = (float)i / SEGMENTS, f1 = (float)(i + 1) / SEGMENTS;
				const float a0 = head - length * (1.0f - f0) + side * PI, a1 = head - length * (1.0f - f1) + side * PI;
				// Bright at the head and fading behind it, until the ring is closed: then all of it is lit.
				const float s0 = alpha * Mix(f0 * f0, 0.62f, closed), s1 = alpha * Mix(f1 * f1, 0.62f, closed);
				const auto band = [&](float r0, float r1, uint32_t color, float in, float out) {
					pen.Cell(pose, r0, r1, a0, a1, 0.0f, 0.0f, colorAlpha(color, s0 * in), colorAlpha(color, s0 * out), colorAlpha(color, s1 * out), colorAlpha(color, s1 * in));
				};
				band(RADIUS - 34.0f, RADIUS, theme.light, 0.0f, 0.34f);
				band(RADIUS, RADIUS + 46.0f, theme.light, 0.34f, 0.0f);
				band(RADIUS - 4.5f, RADIUS - 1.2f, hot, 0.0f, 1.0f);
				band(RADIUS - 1.2f, RADIUS + 1.2f, WHITE, 1.0f, 1.0f);
				band(RADIUS + 1.2f, RADIUS + 4.5f, hot, 1.0f, 0.0f);
				// Its thickness, seen from the side.
				const uint32_t e0 = colorAlpha(hot, s0 * closed), e1 = colorAlpha(hot, s1 * closed);
				pen.Cell(pose, RADIUS, RADIUS, a0, a1, -THICK, THICK, e0, e0, e1, e1);
			}
		}
	}
	const float lit = alpha * (1.0f - closed) * Smooth(drawn * 6.0f);
	for (int side = 0; side < 2 && lit > 0.0f; side++) {
		float x, y;
		pose.At(RADIUS, head + side * PI, 0.0f, &x, &y);
		c.Glow(x, y, 95.0f, 95.0f, colorAlpha(theme.light, 0.55f * lit));
		c.Glow(x, y, 26.0f, 26.0f, colorAlpha(hot, 0.9f * lit));
		c.Glow(x, y, 9.0f, 9.0f, colorAlpha(WHITE, lit));
	}
}

// Dust that drifts in the light, some of it near and out of focus.
static void DrawDust(Canvas &c, float alpha) {
	if (alpha <= 0.0f)
		return;
	const Theme &theme = CurrentTheme();
	const float push = EaseOutLong(Part(OPEN, OPEN + 1.6f));
	for (int i = 0; i < 46; i++) {
		const float near = Random(i, 1), depth = 0.35f + 1.3f * near * near;
		const float dx = (Random(i, 2) - 0.5f) * 1900.0f, dy = (Random(i, 3) - 0.5f) * 900.0f;
		// It's pushed outwards a little when the name opens.
		const float spread = 1.0f + (0.05f * g_time + 0.16f * push) * depth;
		const float x = CENTRE_X + dx * spread + 16.0f * sinf(g_time * 0.7f + i), y = CENTRE_Y + dy * spread - 26.0f * g_time * depth;
		const float twinkle = 0.55f + 0.45f * sinf(g_time * (1.0f + 1.5f * Random(i, 4)) + i * 2.4f);
		const float size = near > 0.86f ? 26.0f + 30.0f * Random(i, 5) : 2.2f + 3.6f * near;
		const float strength = near > 0.86f ? 0.10f : 0.75f;
		c.Glow(x, y, size, size, colorAlpha(i % 3 ? Blend(theme.accent, WHITE, 0.35f) : theme.ribbons[i / 3 % 3], alpha * twinkle * strength));
	}
}

// The name. It's drawn in strips, for colors that change from its top to its bottom.
static void DrawName(Canvas &c, float leave) {
	const float open = Part(OPEN, NAMED);
	if (open <= 0.0f)
		return;
	const Theme &theme = CurrentTheme();
	static const char *const letters[] = { "P", "S", "5", "S", "X", "P" };
	static const char *const before[] = { "", "P", "PS", "", "S", "SX" };
	// Large text made small would flicker, so it's drawn at a size that is near.
	const float scale = expf(Mix(0.0f, logf(CORNER / SIZE), leave)) * Mix(0.955f + 0.045f * Smooth(Part(OPEN, LEAVE)), 1.0f, leave);
	float font = SIZE;
	while (font > 62.0f && font * 0.5f > SIZE * scale)
		font *= 0.5f;
	if (leave > 0.985f)
		font = CORNER;
	const float step = SIZE * scale / font;

	// Semi-bold here and regular in the corner, as DrawWordmark has it: one becomes the other on the way.
	const float thin = Smooth((leave - 0.45f) / 0.5f);
	const float tracking = 0.16f * font * (1.0f - EaseOutLong(Part(OPEN, NAMED + 0.35f)));
	float centre[2][6], width[2];
	for (int bold = 0; bold < 2; bold++) {
		const float first = c.TextWidth("PS5", font, bold);
		width[bold] = first + c.TextWidth("SXP", font, bold);
		for (int i = 0; i < 6; i++)
			centre[bold][i] = (i < 3 ? 0.0f : first) + c.TextWidth(before[i], font, bold) + c.TextWidth(letters[i], font, bold) * 0.5f - width[bold] * 0.5f + (i - 2.5f) * tracking;
	}
	const float corner = 55.0f + c.TextWidth("PS5", CORNER) * 0.5f + c.TextWidth("SXP", CORNER) * 0.5f;
	const float midX = Mix(CENTRE_X, corner, leave), midY = Mix(CENTRE_Y, 65.0f, EaseOut(leave) * 0.85f + leave * 0.15f);

	const auto word = [&](float alpha, bool mirror, const auto &color) {
		const float down = mirror ? -step : step;
		const float origin[3] = { midX, midY + (mirror ? font * step * 0.80f : 0.0f), 1.0f }, right[3] = { step, 0.0f, 0.0f }, below[3] = { 0.0f, down, 0.0f };
		c.PushPlane(origin, right, below);
		for (int bold = 0; bold < 2; bold++) {
			const float seen = alpha * (bold ? 1.0f - Smooth((thin - 0.5f) * 2.0f) : Smooth(thin * 2.0f));
			for (int i = 0; i < 6 && seen > 0.004f; i++)
				c.Text(letters[i], Mix(centre[1][i], centre[0][i], thin), 0.0f, font, colorAlpha(color(i), seen), ALIGN_HCENTER, bold != 0);
		}
		c.Pop();
	};
	const uint32_t whiteLow = Blend(WHITE, theme.light, 0.34f), accentHigh = Blend(theme.accent, WHITE, 0.45f), accentLow = Blend(theme.accent, theme.light, 0.62f);
	const float flat = Smooth(leave * 2.5f);
	if (flat >= 1.0f) {
		word(1.0f, false, [&](int i) { return i < 3 ? WHITE : theme.accent; });
		return;
	}

	// What the two lines of light have passed.
	const float half = (width[1] * 0.5f + 2.5f * tracking) * step + 60.0f, reach = half * EaseOutLong(open);
	const float left = open >= 1.0f ? 0.0f : CENTRE_X - reach, across = open >= 1.0f ? 1920.0f : reach * 2.0f;
	const float height = SIZE * scale * 0.40f, hot = 1.0f - Smooth(Part(OPEN + 0.05f, NAMED));
	UIContext &dc = c.DC();
	constexpr int STRIPS = 22;
	for (int strip = 0; strip < STRIPS; strip++) {
		// The first and the last also take what stands out.
		const float t = (strip + 0.5f) / STRIPS;
		const float y0 = strip == 0 ? midY - height * 1.6f : midY - height + 2.0f * height * strip / STRIPS;
		const float y1 = strip == STRIPS - 1 ? midY + height * 1.6f : midY - height + 2.0f * height * (strip + 1) / STRIPS;
		dc.PushScissor(Bounds(c.X(left), roundf(c.S(y0)), c.S(across), roundf(c.S(y1)) - roundf(c.S(y0))));
		word(1.0f, false, [&](int i) {
			const uint32_t lit = i < 3 ? Blend(WHITE, whiteLow, Smooth(t)) : Blend(accentHigh, accentLow, Smooth(t));
			return Blend(Blend(lit, WHITE, hot), i < 3 ? WHITE : theme.accent, flat);
		});
		dc.PopScissor();
	}
	// On the ground below it, fading downwards.
	const float ground = 0.17f * Smooth(Part(OPEN + 0.2f, NAMED + 0.3f)) * (1.0f - flat);
	constexpr int FADES = 10;
	for (int strip = 0; strip < FADES && ground > 0.004f; strip++) {
		const float top = midY + SIZE * scale * 0.40f, tall = SIZE * scale * 0.42f;
		const float y0 = top + tall * strip / FADES, y1 = top + tall * (strip + 1) / FADES, fade = 1.0f - (strip + 0.5f) / FADES;
		dc.PushScissor(Bounds(c.X(left), roundf(c.S(y0)), c.S(across), roundf(c.S(y1)) - roundf(c.S(y0))));
		word(ground * fade * fade, true, [&](int i) { return i < 3 ? WHITE : theme.accent; });
		dc.PopScissor();
	}
	// A slanted band of light goes across once.
	const float sheen = Part(NAMED - 0.05f, LEAVE - 0.05f);
	if (sheen > 0.0f && sheen < 1.0f) {
		constexpr int ROWS = 8, COLUMNS = 9;
		const float middle = CENTRE_X + Mix(-half - 160.0f, half + 160.0f, Smooth(sheen)), wide = 150.0f;
		for (int row = 0; row < ROWS; row++) {
			const float y0 = midY - height + 2.0f * height * row / ROWS, y1 = y0 + 2.0f * height / ROWS;
			const float from = middle - wide * 0.5f - (row - ROWS * 0.5f) * 13.0f;
			if (from > CENTRE_X + half || from + wide < CENTRE_X - half)
				continue;
			for (int column = 0; column < COLUMNS; column++) {
				const float x0 = roundf(c.X(from + wide * column / COLUMNS)), x1 = roundf(c.X(from + wide * (column + 1) / COLUMNS));
				dc.PushScissor(Bounds(x0, roundf(c.S(y0)), x1 - x0, roundf(c.S(y1)) - roundf(c.S(y0))));
				word(0.85f * sinf((column + 0.5f) / COLUMNS * PI) * (1.0f - flat), false, [](int) { return WHITE; });
				dc.PopScissor();
			}
		}
	}

	// The two lines, shorter and fainter the further they are.
	if (open < 1.0f) {
		const float tall = Mix(RADIUS, height * 1.15f, EaseOut(std::min(1.0f, open * 2.2f))), strength = powf(1.0f - open, 1.6f);
		for (int side = -1; side <= 1; side += 2) {
			const float x = CENTRE_X + side * reach;
			c.Glow(x, midY, 90.0f, tall * 1.25f, colorAlpha(theme.light, 0.6f * strength));
			c.Glow(x, midY, 13.0f, tall * 1.05f, colorAlpha(Blend(theme.accent, WHITE, 0.6f), 0.95f * strength));
			c.Glow(x, midY, 4.5f, tall, colorAlpha(WHITE, strength));
		}
	}
}

bool DrawIntro(UIContext &dc) {
	// What loads meanwhile makes a frame long. The animation waits for it instead of jumping.
	const double now = time_now_d();
#if PPSSPP_PLATFORM(PS5)
	const float dt = g_last > 0.0 ? (float)std::min(now - g_last, 0.034) : 0.0f;
#else
	// SX_INTRO is the speed, to take pictures of every frame.
	static const float speed = getenv("SX_INTRO") ? std::clamp((float)atof(getenv("SX_INTRO")), 0.01f, 1.0f) : 1.0f;
	const float dt = speed / 60.0f;
#endif
	g_last = now;
	g_time += dt * (!g_skip ? 1.0f : g_time < LEAVE ? 6.0f : 1.8f);
	if (g_time >= END) {
		g_done = true;
		return false;
	}

	Canvas c(dc);
	const Theme &theme = CurrentTheme();
	const float stay = 1.0f - Smooth(Part(LEAVE, LEAVE + 0.6f)), leave = Smooth(Part(LEAVE, END));
	const float rise = Smooth(Part(OPEN - 0.05f, NAMED + 0.35f));
	// Dark at first, then the shelf's own background, so only what stands on it has to fade in.
	if (rise < 1.0f)
		c.Rect(-2000, 0, 6000, 1080, RGBA(0, 0, 0));
	if (rise > 0.0f)
		DrawBackdrop(dc, rise * stay);

	// The light behind it all: it grows with the disc, and swells when the name opens.
	const float dawn = Smooth(Part(0.1f, OPEN)), burst = g_time < OPEN ? 0.0f : 1.0f - EaseOut(Part(OPEN, OPEN + 0.7f));
	c.Glow(CENTRE_X, CENTRE_Y, 640.0f + 260.0f * dawn, 440.0f + 130.0f * dawn, colorAlpha(theme.light, (0.36f * dawn + 0.30f * burst) * stay));
	DrawDust(c, Smooth(Part(0.2f, 1.2f)) * stay);

	if (g_time < OPEN + 0.05f) {
		const Pose pose = DiscPose();
		const float gone = 1.0f - Part(OPEN, OPEN + 0.05f);
		DrawDisc(c, pose, Smooth(Part(RIM - 0.35f, RIM + 0.25f)) * gone);
		DrawRim(c, pose, gone);
	}
	// Edge-on the disc is a line of light, and it flares.
	const float edge = g_time < OPEN ? powf(Part(OPEN - 0.07f, OPEN), 1.5f) : burst * burst;
	if (edge > 0.0f && stay > 0.0f) {
		const float wide = g_time < OPEN ? 260.0f : Mix(420.0f, 1250.0f, EaseOut(Part(OPEN, OPEN + 0.5f)));
		c.Glow(CENTRE_X, CENTRE_Y, wide, 5.0f, colorAlpha(Blend(theme.accent, WHITE, 0.5f), 0.8f * edge));
		c.Glow(CENTRE_X, CENTRE_Y, wide * 0.5f, 60.0f, colorAlpha(theme.light, 0.4f * edge));
		if (g_time < OPEN) {
			c.Glow(CENTRE_X, CENTRE_Y, 90.0f, RADIUS * 1.25f, colorAlpha(theme.light, 0.6f * edge));
			c.Glow(CENTRE_X, CENTRE_Y, 13.0f, RADIUS * 1.05f, colorAlpha(Blend(theme.accent, WHITE, 0.6f), 0.95f * edge));
		}
	}
	DrawName(c, leave);

	const bool leaves = g_time >= LEAVE && !g_left;
	g_left |= leaves;
	return leaves;
}

}  // namespace SX
