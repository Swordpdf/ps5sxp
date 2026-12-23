// PS5SXP: the animation when the title starts.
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

// Seconds. The letters land one after the other, the last at LANDED. At LEAVE the name goes to its corner and the shelf shows.
constexpr float FIRST = 0.35f, STAGGER = 0.09f, FLIGHT = 0.90f, LANDED = FIRST + 5 * STAGGER + FLIGHT * 0.72f, LEAVE = 3.0f, END = 3.8f;
constexpr float SIZE = 230.0f, CENTRE_X = 960.0f, CENTRE_Y = 500.0f, LENS = 1400.0f;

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

void SkipIntro() {
	g_skip = true;
}

static float Mix(float a, float b, float t) { return a + (b - a) * t; }
static float Part(float from, float to) { return std::clamp((g_time - from) / (to - from), 0.0f, 1.0f); }
static float EaseOut(float t) { return 1.0f - powf(1.0f - t, 3.0f); }
// Goes a little too far and comes back.
static float EaseBack(float t) { const float u = t - 1.0f; return 1.0f + 2.4f * u * u * u + 1.4f * u * u; }
static float Random(int i, int n) { const float v = sinf(i * 127.1f + n * 311.7f) * 43758.547f; return v - floorf(v); }

static uint32_t Blend(uint32_t a, uint32_t b, float t) {
	uint32_t out = 0xFF000000;
	for (int shift = 0; shift < 24; shift += 8)
		out |= (uint32_t)Mix((float)((a >> shift) & 0xFF), (float)((b >> shift) & 0xFF), t) << shift;
	return out;
}

// Light runs in from all around and turns about the middle, and flies apart when the letters land.
static void DrawSparks(Canvas &c, float fade) {
	const Theme &theme = CurrentTheme();
	UIContext &dc = c.DC();
	dc.Flush();
	dc.BeginNoTex();
	DrawBuffer *draw = dc.Draw();
	const auto spark = [&](float x0, float y0, float x1, float y1, float width, uint32_t color, float alpha) {
		const float dx = x1 - x0, dy = y1 - y0, length = std::max(0.01f, sqrtf(dx * dx + dy * dy));
		const float nx = -dy / length * width, ny = dx / length * width;
		const uint32_t head = colorAlpha(color, alpha), tail = colorAlpha(color, 0.0f);
		draw->V(c.X(x0), c.S(y0), tail, 0, 0); draw->V(c.X(x1 + nx), c.S(y1 + ny), head, 0, 0); draw->V(c.X(x1 - nx), c.S(y1 - ny), head, 0, 0);
		const float tx = dx / length * width * 1.5f, ty = dy / length * width * 1.5f;
		draw->V(c.X(x1 + nx), c.S(y1 + ny), head, 0, 0); draw->V(c.X(x1 + tx), c.S(y1 + ty), head, 0, 0); draw->V(c.X(x1 - nx), c.S(y1 - ny), head, 0, 0);
	};
	for (int i = 0; i < 170; i++) {
		const uint32_t color = i % 3 == 0 ? WHITE : i % 3 == 1 ? theme.accent : Blend(theme.light, WHITE, 0.35f);
		const float width = 1.0f + 1.8f * Random(i, 1);
		const float start = Random(i, 2) * 0.75f, travel = 0.65f + 0.35f * Random(i, 3);
		const float in = (g_time - start) / travel;
		if (in > 0.0f && in < 1.0f) {
			const auto at = [&](float t, float *x, float *y) {
				t = std::clamp(t, 0.0f, 1.0f);
				const float radius = Mix(700.0f + 600.0f * Random(i, 4), 30.0f, t * t), angle = Random(i, 5) * 2.0f * PI + 2.6f * t * t;
				*x = CENTRE_X + cosf(angle) * radius * 1.25f;
				*y = CENTRE_Y + sinf(angle) * radius * 0.7f;
			};
			float x0, y0, x1, y1;
			at(in - 0.07f, &x0, &y0);
			at(in, &x1, &y1);
			spark(x0, y0, x1, y1, width, color, 0.85f * sinf(in * PI) * fade);
		}
		const float out = (g_time - LANDED) / (0.9f + 1.2f * Random(i, 6));
		if (out > 0.0f && out < 1.0f) {
			const float angle = Random(i, 7) * 2.0f * PI, reach = 250.0f + 950.0f * Random(i, 8);
			const float from = 420.0f * (Random(i, 9) * 2.0f - 1.0f);
			const auto at = [&](float t, float *x, float *y) {
				const float r = reach * EaseOut(std::max(0.0f, t));
				*x = CENTRE_X + from + cosf(angle) * r;
				*y = CENTRE_Y + sinf(angle) * r * 0.62f + 70.0f * t * t;
			};
			float x0, y0, x1, y1;
			at(out - 0.045f, &x0, &y0);
			at(out, &x1, &y1);
			spark(x0, y0, x1, y1, width, color, 0.9f * (1.0f - out) * (1.0f - out) * fade);
		}
	}
	dc.Flush();
	dc.Begin();
}

// A ring of light that spreads from the middle, lying a little flat.
static void DrawRing(Canvas &c, float t, float reach, uint32_t color, float alpha) {
	if (t <= 0.0f || t >= 1.0f)
		return;
	UIContext &dc = c.DC();
	dc.Flush();
	dc.BeginNoTex();
	DrawBuffer *draw = dc.Draw();
	const float radius = reach * EaseOut(t), thick = Mix(26.0f, 90.0f, t);
	const uint32_t bright = colorAlpha(color, alpha * (1.0f - t) * (1.0f - t)), clear = colorAlpha(color, 0.0f);
	constexpr int SEGMENTS = 120;
	const auto band = [&](float r0, float r1, uint32_t c0, uint32_t c1) {
		for (int i = 0; i < SEGMENTS; i++) {
			const float a0 = i * 2.0f * PI / SEGMENTS, a1 = (i + 1) * 2.0f * PI / SEGMENTS;
			const auto vertex = [&](float r, float a, uint32_t col) { draw->V(c.X(CENTRE_X + cosf(a) * r), c.S(CENTRE_Y + sinf(a) * r * 0.42f), col, 0, 0); };
			vertex(r0, a0, c0); vertex(r1, a0, c1); vertex(r1, a1, c1);
			vertex(r0, a0, c0); vertex(r1, a1, c1); vertex(r0, a1, c0);
		}
	};
	band(std::max(0.0f, radius - thick), radius, clear, bright);
	band(radius, radius + 5.0f, bright, clear);
	dc.Flush();
	dc.Begin();
}

struct Point { float x, y, z; };

static void DrawName(Canvas &c) {
	const Theme &theme = CurrentTheme();
	static const char *const letters[] = { "P", "S", "5", "S", "X", "P" };
	static const char *const before[] = { "", "P", "PS", "", "S", "SX" };
	const float first = c.TextWidth("PS5", SIZE), width = first + c.TextWidth("SXP", SIZE);

	// To the corner: DrawWordmark's place and size.
	const float leave = Smooth(Part(LEAVE, END));
	const float scale = expf(Mix(0.0f, logf(31.0f / SIZE), leave));
	const float midX = Mix(CENTRE_X, 55.0f + width * 0.5f * 31.0f / SIZE, leave);
	const float midY = Mix(CENTRE_Y, 65.0f, EaseOut(leave) * 0.85f + leave * 0.15f);
	const float yaw = -0.62f * (1.0f - EaseOut(Part(FIRST, LEAVE - 0.1f)));
	// Large text made small would flicker, so it's drawn at a size that is near.
	float font = SIZE;
	while (font > 62.0f && font * 0.5f > SIZE * scale)
		font *= 0.5f;
	if (leave > 0.985f)
		font = 31.0f;

	const float depth = 46.0f * (1.0f - leave);
	const int layers = leave < 0.9f ? 10 : 0;
	for (int pass = 0; pass < 2; pass++) {
		const bool mirror = pass == 0;
		if (mirror && leave > 0.5f)
			continue;
		for (int i = 0; i < 6; i++) {
			const float t = Part(FIRST + i * STAGGER, FIRST + i * STAGGER + FLIGHT);
			if (t <= 0.0f)
				continue;
			const float there = EaseBack(t), alpha = Smooth(t * 3.0f);
			const float left = (i < 3 ? 0.0f : first) + c.TextWidth(before[i], SIZE);
			const float x = left + c.TextWidth(letters[i], SIZE) * 0.5f - width * 0.5f;
			// Each comes past the viewer from its own side, turning.
			const float side = i % 2 ? 1.0f : -1.0f;
			const Point from{ x * 1.9f + side * 240.0f, side * 330.0f, -1050.0f };
			const Point place{ Mix(from.x, x, there), Mix(from.y, 0.0f, there), Mix(from.z, 0.0f, there) };
			const float spin = side * 2.7f * (1.0f - EaseOut(t));
			const auto world = [&](Point p, float w[3]) {
				const Point s{ p.x * cosf(spin) - p.z * sinf(spin), p.y, p.x * sinf(spin) + p.z * cosf(spin) };
				const Point m{ s.x + place.x, s.y + place.y, s.z + place.z };
				const float wx = (m.x * cosf(yaw) - m.z * sinf(yaw)) * scale, wz = (m.x * sinf(yaw) + m.z * cosf(yaw)) * scale;
				w[2] = std::max(0.05f, 1.0f + wz / LENS);
				w[0] = midX * w[2] + wx;
				w[1] = midY * w[2] + (mirror ? SIZE * 0.80f - m.y : m.y) * scale;
			};
			// A band of light runs along the name once it's there.
			const float shine = std::max(0.0f, 1.0f - fabsf((left / width) - Mix(-0.4f, 1.4f, Part(LANDED + 0.25f, LANDED + 0.95f))) * 4.0f);
			const float flash = std::max(shine, 1.0f - Part(LANDED, LANDED + 0.5f)) * (g_time > LANDED ? 1.0f : 0.0f);
			const uint32_t face = i < 3 ? WHITE : Blend(theme.accent, WHITE, flash);
			const uint32_t deep = Blend(theme.bottom, theme.accent, 0.22f), edge = Blend(Blend(theme.light, theme.accent, 0.4f), WHITE, flash * 0.7f);
			for (int layer = mirror ? 0 : layers; layer >= 0; layer--) {
				const float back = layers ? depth * layer / layers : 0.0f;
				float origin[3], right[3], down[3];
				const float step = SIZE / font;
				world({ 0.0f, 0.0f, back }, origin);
				world({ step * 100.0f, 0.0f, back }, right);
				world({ 0.0f, step * 100.0f, back }, down);
				for (int n = 0; n < 3; n++) {
					right[n] = (right[n] - origin[n]) * 0.01f;
					down[n] = (down[n] - origin[n]) * 0.01f;
				}
				const uint32_t color = layer == 0 ? face : Blend(edge, deep, (float)layer / layers);
				const float seen = mirror ? 0.10f * alpha * (1.0f - leave * 2.0f) : layer == 0 ? alpha : alpha * alpha * (1.0f - leave);
				c.PushPlane(origin, right, down);
				c.Text(letters[i], 0.0f, 0.0f, font, colorAlpha(color, seen), ALIGN_HCENTER);
				c.Pop();
			}
		}
	}
}

bool DrawIntro(UIContext &dc) {
	// What loads meanwhile makes a frame long. The animation waits for it instead of jumping.
	const double now = time_now_d();
#if PPSSPP_PLATFORM(PS5)
	const float dt = g_last > 0.0 ? (float)std::min(now - g_last, 0.034) : 0.0f;
#else
	const float dt = 1.0f / 60.0f;
#endif
	g_last = now;
	g_time += dt * (!g_skip ? 1.0f : g_time < LEAVE ? 6.0f : 1.8f);
	if (g_time >= END) {
		g_done = true;
		return false;
	}

	Canvas c(dc);
	const Theme &theme = CurrentTheme();
	const float leave = Smooth(Part(LEAVE, LEAVE + 0.6f)), stay = 1.0f - leave;
	const float rise = Smooth(Part(LANDED - 0.1f, LANDED + 0.9f));
	// Dark at first, then the shelf's own background, so only what stands on it has to fade in.
	if (rise < 1.0f)
		c.Rect(-2000, 0, 6000, 1080, RGBA(0, 0, 0));
	if (rise > 0.0f)
		DrawBackdrop(dc, rise * stay);

	const float spark = Smooth(Part(0.0f, 0.9f)), after = 1.0f - Part(LANDED, LANDED + 0.8f);
	c.Glow(CENTRE_X, CENTRE_Y, Mix(40.0f, 620.0f, spark), Mix(40.0f, 380.0f, spark), colorAlpha(theme.light, 0.55f * spark * stay));
	c.Glow(CENTRE_X, CENTRE_Y, 210.0f * spark, 130.0f * spark, colorAlpha(WHITE, 0.45f * spark * (1.0f - Part(0.8f, 1.3f))));
	DrawSparks(c, stay);
	if (g_time > LANDED) {
		const float t = g_time - LANDED;
		c.Glow(CENTRE_X, CENTRE_Y, 1100.0f, 520.0f, colorAlpha(Blend(theme.light, WHITE, 0.5f), 0.65f * after * after * after));
		DrawRing(c, t / 1.1f, 1500.0f, Blend(theme.accent, WHITE, 0.4f), 0.75f * stay);
		DrawRing(c, (t - 0.16f) / 1.2f, 1150.0f, theme.accent, 0.5f * stay);
	}
	DrawName(c);
	// A flare across the name as the last letter lands.
	const float flare = Part(LANDED - 0.05f, LANDED + 0.85f);
	if (flare > 0.0f && flare < 1.0f) {
		const float strength = sinf(sqrtf(flare) * PI);
		c.Glow(CENTRE_X, CENTRE_Y + 118.0f, 1050.0f * EaseOut(flare), 7.0f, colorAlpha(Blend(theme.accent, WHITE, 0.6f), 0.9f * strength));
	}

	const bool leaves = g_time >= LEAVE && !g_left;
	g_left |= leaves;
	return leaves;
}

}  // namespace SX
