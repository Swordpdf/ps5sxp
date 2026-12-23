// PS5SXP: PS5SX2's info box (its GSRenderer.cpp, OrbisDrawFps), drawn with PPSSPP.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cmath>
#include <ctime>

#include "Common/GPU/Vulkan/FrameGen/SXFrameGen.h"
#include "Common/StringUtils.h"
#include "Common/System/Display.h"
#include "Common/TimeUtil.h"
#include "Core/Config.h"
#include "Core/HW/Display.h"
#include "Core/System.h"
#include "UI/SXInfoBox.h"
#include "UI/SXUI.h"

namespace SX {

// Four samples a second, a minute.
static constexpr int SAMPLES = 240;
static float g_history[SAMPLES];
static int g_historyCount;

static int g_fps, g_shownFps;
static int g_cpuLoad = -1, g_drawLoad = -1;

bool InfoBoxVisible() { return g_Config.iInfoBox != 0 || g_Config.bFpsGraph; }

static double ThreadSeconds() {
	timespec ts{};
	return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0 ? ts.tv_sec + ts.tv_nsec * 1e-9 : 0.0;
}

static int Percent(double busy, double of) { return std::clamp((int)lround(busy / of * 100.0), 0, 100); }

void InfoBoxCount() {
	static double second = 0.0, quarter = 0.0, cpu = 0.0, drawing = 0.0;
	static int secondFlips = 0, quarterFlips = 0;
	static uint64_t generated = 0;

	const double now = time_now_d();
	const int flips = __DisplayGetFlipCount();
	// Another game, or back from a menu.
	if (flips < secondFlips || now - second > 3.0) {
		if (flips < secondFlips)
			g_historyCount = 0;
		second = quarter = now;
		secondFlips = quarterFlips = flips;
		generated = SXFrameGen::Generated();
		cpu = ThreadSeconds();
		drawing = SXFrameGen::RenderThreadSeconds();
		return;
	}
	const double secondTime = now - second;
	if (secondTime >= 1.0) {
		const uint64_t generatedNow = SXFrameGen::Generated();
		g_fps = (int)lround((flips - secondFlips) / secondTime);
		g_shownFps = (int)lround((flips - secondFlips + (double)(generatedNow - generated)) / secondTime);
		const double cpuNow = ThreadSeconds(), drawingNow = SXFrameGen::RenderThreadSeconds();
		// A thread's clock that stands still isn't one.
		g_cpuLoad = cpuNow > cpu ? Percent(cpuNow - cpu, secondTime) : -1;
		g_drawLoad = drawingNow > drawing ? Percent(drawingNow - drawing, secondTime) : -1;
		cpu = cpuNow;
		drawing = drawingNow;
		generated = generatedNow;
		secondFlips = flips;
		second = now;
	}
	const double quarterTime = now - quarter;
	if (quarterTime >= 0.25) {
		const float sample = (float)((flips - quarterFlips) / quarterTime);
		// A stall shows as a flat stretch.
		const int copies = std::clamp((int)(quarterTime / 0.25), 1, 8);
		for (int i = 0; i < copies; i++) {
			std::copy(g_history + 1, g_history + SAMPLES, g_history);
			g_history[SAMPLES - 1] = sample;
		}
		g_historyCount = std::min(SAMPLES, g_historyCount + copies);
		quarterFlips = flips;
		quarter = now;
	}
}

void DrawInfoBox(UIContext &dc) {
	constexpr float RIGHT = 1900.0f, TOP = 40.0f, GRAPH_W = 480.0f, GRAPH_H = 96.0f, SIZE = 28.0f;
	constexpr uint32_t BOX = RGBA(0x20, 0x20, 0x20), YELLOW = RGBA(255, 255, 0), GREY = RGBA(0xE0, 0xE0, 0xE0);

	Canvas c(dc);
	const bool graph = g_Config.bFpsGraph;
	std::string text, size;
	if (g_Config.iInfoBox) {
		const bool generating = SXFrameGen::Generating();
		if (g_Config.iInfoBox > 1) {
			text = StringFromFormat("%d FPS%s", generating ? g_shownFps : g_fps, generating ? " FG" : "");
			if (g_cpuLoad >= 0)
				text += StringFromFormat("  CPU %d", g_cpuLoad);
			if (g_drawLoad >= 0)
				text += StringFromFormat("  GFX %d", g_drawLoad);
		} else {
			text = generating ? StringFromFormat("FPS %d (game %d)", g_shownFps, g_fps) : StringFromFormat("FPS %d", g_fps);
		}
		size = StringFromFormat("%dx%d > %dx%d", PSP_CoreParameter().renderWidth, PSP_CoreParameter().renderHeight, g_display.pixel_xres, g_display.pixel_yres);
	}

	const float textH = text.empty() ? 0.0f : 80.0f;
	// In steps, or the box's edge shakes with the digits.
	const float textW = std::ceil(std::max(c.TextWidth(text, SIZE, true), c.TextWidth(size, SIZE)) / 12.0f) * 12.0f + 30.0f;
	const float w = graph ? std::max(GRAPH_W, textW) : textW, h = textH + (graph ? GRAPH_H : 0.0f);
	const float x = RIGHT - w;
	c.Rect(x, TOP, w, h, BOX);
	if (!text.empty()) {
		c.Text(text, x + 15.0f, TOP + 24.0f, SIZE, YELLOW, 0, true);
		c.Text(size, x + 15.0f, TOP + 56.0f, SIZE, GREY);
	}
	if (!graph)
		return;

	// 0 to 60 fps, or more in steps of 30. Faint lines at 30 and 60.
	const float bottom = TOP + h - 4.0f, high = GRAPH_H - 8.0f;
	float most = 60.0f;
	for (int i = SAMPLES - g_historyCount; i < SAMPLES; i++)
		most = std::max(most, g_history[i]);
	most = std::ceil((most - 1.0f) / 30.0f) * 30.0f;
	for (const float mark : { 30.0f, 60.0f })
		c.Rect(x, bottom - std::min(mark / most, 1.0f) * high, w, 1.0f, RGBA(0x48, 0x48, 0x48));
	const float step = w / SAMPLES;
	for (int i = SAMPLES - g_historyCount; i < SAMPLES; i++) {
		const float bar = std::min(g_history[i] / most, 1.0f) * high;
		c.Rect(x + i * step, bottom - bar, step, bar, RGBA(0x1E, 0x7A, 0xFF));
	}
	c.Text(StringFromFormat("%d", (int)most), x + 5.0f, bottom - high + 9.0f, 16.0f, RGBA(0xC0, 0xC0, 0xC0));
}

}  // namespace SX
