// PS5SXP: the shelf (instead of PPSSPP's main screen) and the pause menu.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include "ppsspp_config.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

#include "Common/Data/Color/RGBAUtil.h"
#include "Common/Data/Text/Parsers.h"
#include "Common/File/DirListing.h"
#include "Common/File/FileUtil.h"
#include "Common/GPU/thin3d.h"
#include "Common/Render/DrawBuffer.h"
#include "Common/StringUtils.h"
#include "Common/System/Request.h"
#include "Common/System/System.h"
#include "Common/Thread/ThreadUtil.h"
#include "Common/TimeUtil.h"
#include "Common/UI/Root.h"
#include "Common/UI/ScreenManager.h"
#include "Common/UI/ViewGroup.h"
#include "Core/Config.h"
#include "Core/HLE/sceNet.h"
#include "Core/RetroAchievements.h"
#include "Core/SaveState.h"
#include "Core/Screenshot.h"
#include "Core/System.h"
#include "Core/Util/RecentFiles.h"
#include "UI/BackgroundAudio.h"
#include "UI/GameInfoCache.h"
#include "UI/GameScreen.h"
#include "UI/GameSettingsScreen.h"
#include "UI/SXCovers.h"
#include "UI/SXIntro.h"
#include "UI/SXPages.h"
#include "UI/SXScreens.h"
#include "UI/SXUmd.h"
#include "UI/SXUpdate.h"

namespace SX {

// The game the shelf is at, kept while a game runs.
static Path g_selected;
// What the shelf is searched for, empty for all games.
static std::string g_search;
static bool g_searched = false;  // The keyboard closed with a new text.

struct V3 { float x, y, z; };

class ShelfView : public FullView {
public:
	explicit ShelfView(ShelfScreen *screen) : screen_(screen) {}

	void Draw(UIContext &dc) override;
	void DeviceLost() override { covers_.DeviceLost(); }
	std::string DescribeText() const override { return "Shelf"; }

	const std::vector<Path> &Games() const { return g_search.empty() ? screen_->Games() : matches_; }

	void GamesChanged() {
		FindMatches();
		const std::vector<Path> &games = Games();
		const auto at = std::find(games.begin(), games.end(), g_selected);
		index_ = at != games.end() ? (int)(at - games.begin()) : 0;
		position_ = (float)index_;
		speed_ = 0.0f;
	}
	// The view is made again when the screen changes. An open sheet stays open.
	~ShelfView();
	void Restore();
	void Update() override {
		FullView::Update();
		if (open_ && screen_->Host()->TakeDirty())
			FillSheet();
		// The names come in one after the other.
		if (g_searched || (!g_search.empty() && time_now_d() > searchAgain_ && FindMatches()))
			GamesChanged();
		g_searched = false;
		if (GetUpdateStatus().state == UpdateStatus::STARTED && closeAt_ == 0.0)
			closeAt_ = time_now_d() + 2.0;
		if (closeAt_ > 0.0 && time_now_d() > closeAt_) {
			closeAt_ = 1e30;
			g_Config.Save("SXShelf::Update");
			System_ExitApp();
		}
	}
	// The UMD that was just put in: the shelf goes to it, unless the player is doing something else.
	void UmdArrived(const Path &path) {
		if (open_ || startedAt_ > 0.0 || !g_search.empty())
			return;
		g_selected = path;
		GamesChanged();
		movedAt_ = arrivedAt_ = time_now_d();
		if (!IntroPlaying())
			UI::PlayUISound(UI::UISound::CONFIRM);
	}
	void Say(const std::string &text) {
		notice_ = text;
		noticeAt_ = time_now_d();
	}
	// A screen on top may have changed or unloaded the settings.
	void Returned() {
		if (open_)
			FillSheet();
	}

protected:
	void OnNav(Nav nav, bool repeat) override;
	bool WantsBack() const override { return open_ || choice_ || !g_search.empty() || IntroPlaying(); }

private:
	struct Case {
		std::shared_ptr<GameInfo> info;
		std::string title, id;
		const Covers::Art *art = nullptr;
		float mix[COVER_FACES]{};  // How far the pictures have faded in.
		uint32_t color = 0;
		bool real = false;  // A real UMD, which turns.
	};
	Case CaseOf(UIContext &dc, const Path &path, float dt);
	void DrawFront(Canvas &c, const Case &box);
	void DrawBack(Canvas &c, const Case &box);
	void DrawSpine(Canvas &c, const Case &box);
	void DrawBox(Canvas &c, const Case &box, float d, bool reflection);
	void DrawUmd(Canvas &c, const Case &box, float d, bool reflection);
	// Where a case or a UMD stands.
	struct Pose { V3 at; float turn, brightness, selected; };
	Pose PoseOf(float d) const;
	bool Discs() const { return g_Config.iShelfItems == 1; }
	// The UMD's own menu: to play it or to copy it.
	struct Option { ImageID icon; std::string title, note; std::function<void()> click; };
	std::vector<Option> UmdOptions();
	void DrawChoice(Canvas &c);
	void DrawCopy(Canvas &c, const UmdCopy &copy, float centre, float y, float alpha);
	void Start(const Path &path);
	void DrawShelf(UIContext &dc);
	void Animate(float dt);
	void Move(int by);
	std::shared_ptr<GameInfo> Info(const Path &path, UIContext *dc);
	std::string SelectedID();
	void OpenSheet(bool allGames = false);
	void OpenUpdate();
	void OpenSearch();
	bool FindMatches();
	void CloseSheet();
	void FillSheet();

	ShelfScreen *screen_;
	std::vector<Path> matches_;
	double searchAgain_ = 0.0;
	double closeAt_ = 0.0;
	int index_ = 0;
	float position_ = 0.0f;
	float speed_ = 0.0f;
	double lastDraw_ = 0.0;
	double movedAt_ = -10.0;
	double startedAt_ = 0.0;  // Of a game's start, 0 when there's none.
	bool started_ = false;
	float shift_ = 0.0f;      // The camera's, for the sheet.
	float glow_[3]{ 64, 112, 245 };
	// The case at the front, turned over by the right stick: 1 is its back.
	float flip_ = 0.0f, flipSpeed_ = 0.0f, flipSide_ = 1.0f;
	bool flipHeld_ = false;   // By the stick's click.
	Path musicFor_;
	Covers covers_;
	std::map<std::string, std::array<float, COVER_FACES>> mixes_;

	bool choice_ = false;
	int choiceRow_ = 0;
	float choiceIn_ = 0.0f;
	float spin_ = 0.0f, spinSpeed_ = 0.0f;  // The UMD's, in radians.
	double arrivedAt_ = -10.0;
	std::string notice_;
	double noticeAt_ = -10.0;

	Sheet sheet_;
	bool open_ = false;
	float slide_ = 0.0f;  // 0 to 1 in 0.22 s.
	std::string loadedConfig_;  // The game whose own settings are loaded, while the sheet is open.
};

// A case's front, and how thick it is. SXCovers.cpp has the same shapes.
constexpr float CASE_W = 350.0f, CASE_H = 590.0f, CASE_D = 48.0f;

std::shared_ptr<GameInfo> ShelfView::Info(const Path &path, UIContext *dc) {
	return g_gameInfoCache->GetInfo(dc ? dc->GetDrawContext() : nullptr, path, GameInfoFlags::PARAM_SFO | GameInfoFlags::ICON | GameInfoFlags::PIC1);
}

static std::string TitleOf(GameInfo &info, const Path &path) {
	std::string title;
	if (info.Ready(GameInfoFlags::PARAM_SFO))
		title = info.GetTitle();
	if (title.empty())
		title = !IsUmd(path) ? path.GetFilename() : info.Ready(GameInfoFlags::PARAM_SFO) ? "UMD" : "Reading the UMD...";
	return ReplaceAll(title, "\n", " ");
}

// ---- The cases in space: PS5SX2's shelf, its camera, its places, its light and its movements, with a PSP game's case ----

static V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
static V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static V3 operator*(V3 a, float k) { return { a.x * k, a.y * k, a.z * k }; }
static float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 Unit(V3 a) { return a * (1.0f / sqrtf(Dot(a, a))); }
static float Mix(float a, float b, float t) { return a + (b - a) * t; }
static float SmoothStep(float from, float to, float v) { return Smooth((v - from) / (to - from)); }

constexpr float UNIT = 1.9f / CASE_H;  // A case is 1.9 high, as PS5SX2's.
constexpr float HALF_W = CASE_W * 0.5f * UNIT, HALF_H = CASE_H * 0.5f * UNIT, HALF_D = CASE_D * 0.5f * UNIT;
constexpr float FLOOR = -HALF_H;
constexpr float FRONT_Z = 1.05f, SIDE_X = 1.70f, STEP_X = 0.52f, SIDE_Z = -0.55f, STEP_Z = 0.10f, SIDE_TURN = 58.0f * (float)M_PI / 180.0f;
constexpr int VISIBLE = 7;             // To each side.
constexpr float SHEET_SHIFT = 1.62f;   // The camera goes to the right for the sheet, so the cases go left.
constexpr V3 EYE{ 0.0f, 0.30f, 7.8f };
constexpr float LOOK_DOWN = 0.0589f;   // At (0, -0.16, 0).
constexpr float LENS = 2015.3f;        // 30 degrees, on a canvas 1080 high.
constexpr double START_TIME = 0.6;

// A point (or with point false a direction) as PushPlane wants it.
static void Project(V3 p, float shift, bool point, float out[3]) {
	if (point)
		p = p - V3{ EYE.x + shift, EYE.y, EYE.z };
	const float c = cosf(LOOK_DOWN), s = sinf(LOOK_DOWN);
	const float up = p.y * c - p.z * s, away = -p.y * s - p.z * c;
	const float k = 1.0f / 6.75f;
	out[0] = (960.0f * away + LENS * p.x) * k;
	out[1] = (540.0f * away - LENS * up) * k;
	out[2] = away * k;
}

static uint32_t Shade(uint32_t color, float k, float alpha = 1.0f) {
	const auto part = [&](int i) { return std::clamp((int)(((color >> (8 * i)) & 0xFF) * k), 0, 255); };
	return RGBA(part(0), part(1), part(2), std::clamp((int)((color >> 24) * alpha), 0, 255));
}

ShelfView::Case ShelfView::CaseOf(UIContext &dc, const Path &path, float dt) {
	Case box;
	box.info = Info(path, &dc);
	box.title = TitleOf(*box.info, path);
	box.real = IsUmd(path);
	if (box.info->Ready(GameInfoFlags::PARAM_SFO))
		box.id = box.info->id;
	box.art = box.id.empty() ? nullptr : covers_.Find(box.id);
	if (box.art) {
		auto &mix = mixes_[box.id];
		for (int face = 0; face < COVER_FACES; face++) {
			mix[face] = box.art->face[face] ? std::min(1.0f, mix[face] + dt / 0.35f) : 0.0f;
			box.mix[face] = mix[face];
		}
		box.color = box.art->color;
	}
	return box;
}

// Each face around (0, 0), unlit. Before a cover comes, or when there's none: what the game itself has.
void ShelfView::DrawFront(Canvas &c, const Case &box) {
	const float x = -CASE_W * 0.5f, y = -CASE_H * 0.5f;
	Draw::Texture *cover = box.art ? box.art->face[COVER_FRONT] : nullptr;
	if (box.mix[COVER_FRONT] < 1.0f) {
		constexpr float STRIP = 46.0f;
		GameInfo &info = *box.info;
		Draw::Texture *art = info.Ready(GameInfoFlags::PIC1) ? info.pic1.texture : nullptr;
		Draw::Texture *icon = info.Ready(GameInfoFlags::ICON) ? info.icon.texture : nullptr;
		const float height = CASE_H - STRIP;
		if (art) {
			const float half = std::min(0.5f, 0.5f * CASE_W / height * art->Height() / std::max(1, art->Width()));
			c.Texture(art, x, y + STRIP, CASE_W, height, 0.5f - half, 0.0f, 0.5f + half, 1.0f, RGBA(215, 212, 230), RGBA(70, 64, 100));
		} else {
			c.Mesh(nullptr, x, y + STRIP, CASE_W, height, 0, 0, 0, 0, 1, 1, [](float, float t) { return t < 0.5f ? RGBA(34, 54, 118) : RGBA(10, 16, 38); });
		}
		c.Rect(x, y, CASE_W, STRIP, RGBA(8, 8, 14));
		c.Text("PSP", x + 20, y + STRIP * 0.5f + 1, 25, WHITE, 0, true);
		if (icon) {
			const float w = 306.0f, h = w * icon->Height() / std::max(1, icon->Width());
			const float iy = art ? y + CASE_H - 74 - h : -h * 0.5f;
			c.Round(-w * 0.5f - 3, iy - 3, w + 6, h + 6, 6, RGBA(0, 0, 0, 120));
			c.Texture(icon, -w * 0.5f, iy, w, h, 0, 0, 1, 1, WHITE, WHITE);
		} else {
			c.TextBox(box.title, x + 24, y + 200, CASE_W - 48, 240, 34, WHITE, ALIGN_HCENTER);
		}
		if (!box.id.empty())
			c.Text(box.id, 0, y + CASE_H - 34, 19, DIM, ALIGN_HCENTER);
	}
	if (cover) {
		const uint32_t color = alphaMul(WHITE, box.mix[COVER_FRONT]);
		c.Texture(cover, x, y, CASE_W, CASE_H, 0, 0, 1, 1, color, color);
	}
}

void ShelfView::DrawBack(Canvas &c, const Case &box) {
	const float x = -CASE_W * 0.5f, y = -CASE_H * 0.5f;
	Draw::Texture *cover = box.art ? box.art->face[COVER_BACK] : nullptr;
	if (box.mix[COVER_BACK] < 1.0f) {
		const uint32_t base = box.color ? Shade(box.color, 0.45f) : RGBA(24, 36, 84);
		c.Mesh(nullptr, x, y, CASE_W, CASE_H, 0, 0, 0, 0, 1, 1, [&](float, float t) { return Shade(base, t < 0.5f ? 1.0f : 0.4f); });
		Draw::Texture *art = box.info->Ready(GameInfoFlags::PIC1) ? box.info->pic1.texture : nullptr;
		float top = y + 60;
		if (art) {
			const float w = CASE_W - 40, h = w * art->Height() / std::max(1, art->Width());
			c.Texture(art, x + 20, y + 24, w, h, 0, 0, 1, 1, WHITE, WHITE);
			top = y + 24 + h + 26;
		}
		c.TextBox(box.title, x + 24, top, CASE_W - 48, 130, 27, WHITE, ALIGN_HCENTER);
		if (!box.art || box.art->none[COVER_BACK]) {
			c.Text("No back cover for this game", 0, y + CASE_H - 150, 19, DIM, ALIGN_HCENTER);
			if (!box.id.empty())
				c.Text("Put " + box.id + "_back.jpg in covers", 0, y + CASE_H - 122, 16, FAINT, ALIGN_HCENTER);
		}
		c.Rect(x + 24, y + CASE_H - 80, CASE_W - 48, 2, RGBA(255, 255, 255, 40));
		c.Text("PSP", x + 24, y + CASE_H - 48, 22, WHITE, 0, true);
		c.Text(box.id, x + CASE_W - 24, y + CASE_H - 48, 17, DIM, ALIGN_RIGHT);
	}
	if (cover) {
		const uint32_t color = alphaMul(WHITE, box.mix[COVER_BACK]);
		c.Texture(cover, x, y, CASE_W, CASE_H, 0, 0, 1, 1, color, color);
	}
}

// Drawn lying down, its top at the left: the name reads downwards.
void ShelfView::DrawSpine(Canvas &c, const Case &box) {
	const float x = -CASE_H * 0.5f, y = -CASE_D * 0.5f;
	const uint32_t base = box.color ? Shade(box.color, 0.72f) : RGBA(26, 42, 100);
	c.Rect(x, y, CASE_H, CASE_D, base);
	c.Rect(x, y, 78, CASE_D, RGBA(8, 8, 14));
	c.Text("PSP", x + 39, 0, 22, WHITE, ALIGN_HCENTER, true);
	c.TextFit(box.title, x + 96, 0, CASE_H - 96 - 118, 23, WHITE, 0, true);
	c.Text(box.id, x + CASE_H - 14, 0, 14, RGBA(255, 255, 255, 170), ALIGN_RIGHT);
}

ShelfView::Pose ShelfView::PoseOf(float d) const {
	const double now = lastDraw_;
	const float ad = fabsf(d), s = d < 0 ? -1.0f : 1.0f, far = std::max(ad - 1.0f, 0.0f);
	const float e = Smooth(ad), selected = std::max(0.0f, 1.0f - ad * 2.0f);
	const auto wave = [&](double speed) { return sinf((float)fmod(now * speed, 2.0 * M_PI)); };
	// The case at the front hovers over the floor and sways a little.
	V3 at{ s * Mix(0.0f, SIDE_X + far * STEP_X, e), (1.0f - e) * (0.030f + 0.012f * (1.0f + wave(1.3))), Mix(FRONT_Z, SIDE_Z - far * STEP_Z, e) };
	if (startedAt_ > 0.0 && ad < 0.5f)
		at.z += SmoothStep(0.0f, (float)START_TIME, (float)(now - startedAt_)) * 2.2f;
	const float turn = Mix(0.10f * wave(0.7), -s * SIDE_TURN, e) + (1.0f - e) * flip_ * flipSide_ * (float)M_PI;
	const float brightness = Mix(1.0f, 0.74f, e) - 0.05f * std::min(far, 5.0f);
	return { at, turn, brightness, selected };
}

void ShelfView::DrawBox(Canvas &c, const Case &box, float d, bool reflection) {
	const double now = lastDraw_;
	const auto [at, turn, brightness, selected] = PoseOf(d);
	const auto wave = [&](double speed) { return sinf((float)fmod(now * speed, 2.0 * M_PI)); };
	const float ct = cosf(turn), st = sinf(turn);
	const auto rotate = [&, ct = ct, st = st](V3 p) { return V3{ p.x * ct + p.z * st, p.y, -p.x * st + p.z * ct }; };
	const V3 eye{ EYE.x + shift_, EYE.y, EYE.z };
	const float since = (float)(now - movedAt_);
	const bool sweep = selected > 0.0f && since < 1.2f && !reflection;

	const auto mirrored = [&](V3 p, bool point) { return reflection ? V3{ p.x, (point ? 2.0f * FLOOR : 0.0f) - p.y, p.z } : p; };
	const auto push = [&](V3 origin, V3 right, V3 down) {
		float o[3], r[3], v[3];
		Project(mirrored(origin, true), shift_, true, o);
		Project(mirrored(right * UNIT, false), shift_, false, r);
		Project(mirrored(down * UNIT, false), shift_, false, v);
		c.PushPlane(o, r, v);
	};

	enum { FRONT, BACK, SPINE, EDGE };
	const struct { V3 normal, right; float w, out; } faces[] = {
		{ { 0, 0, 1 }, { 1, 0, 0 }, CASE_W, HALF_D },
		{ { 0, 0, -1 }, { -1, 0, 0 }, CASE_W, HALF_D },
		{ { -1, 0, 0 }, { 0, 0, 1 }, CASE_D, HALF_W },
		{ { 1, 0, 0 }, { 0, 0, -1 }, CASE_D, HALF_W },
	};
	const V3 down{ 0, -1, 0 };
	// From the thin faces to the wide ones, whose edges go over theirs. No visible face of a box hides another.
	for (int i : { SPINE, EDGE, FRONT, BACK }) {
		const auto &face = faces[i];
		const V3 n = rotate(face.normal), right = rotate(face.right), origin = at + n * face.out;
		if (Dot(n, eye - origin) <= 0.0f)
			continue;
		const float w = face.w, x = -w * 0.5f, y = -CASE_H * 0.5f;

		// PS5SX2's light: a key light from the upper left, a weaker one from the right, a glossy sleeve.
		const V3 l1 = Unit({ -0.45f, 0.55f, 0.70f }), l2 = Unit({ 0.65f, 0.15f, 0.75f }), studio = Unit({ -0.30f, 0.80f, 0.52f });
		const float diffuse = 0.46f + 0.62f * std::max(Dot(n, l1), 0.0f) + 0.16f * std::max(Dot(n, l2), 0.0f);
		const float gloss = i == EDGE ? 0.45f : i == SPINE ? 0.85f : 1.0f;
		const auto light = [&](float a, float b, float rgb[3]) {
			const V3 p = origin + right * ((a - 0.5f) * w * UNIT) + down * ((b - 0.5f) * CASE_H * UNIT);
			const V3 v = Unit(eye - p);
			const float nv = std::max(Dot(n, v), 0.0f);
			const float fresnel = 0.04f + 0.96f * powf(1.0f - nv, 5.0f);
			const float spec = powf(std::max(Dot(n, Unit(l1 + v)), 0.0f), 120.0f) * 0.45f;
			const V3 r = n * (2.0f * Dot(n, v)) - v;
			float add = (spec + (SmoothStep(0.62f, 0.97f, Dot(r, studio)) * 0.28f + 0.02f) * Mix(0.35f, 1.0f, fresnel)) * gloss;
			if (sweep && i == FRONT) {
				// A sweep of light when it's picked.
				const float band = a * 0.8f + (1.0f - b) * 0.45f - (-0.3f + since * 1.6f);
				add += expf(-band * band * 40.0f) * 0.16f * (1.0f - SmoothStep(0.6f, 1.2f, since));
			}
			const float rim = powf(1.0f - nv, 3.0f) * 0.45f * selected;
			for (int k = 0; k < 3; k++)
				rgb[k] = (add + rim * glow_[k] / 255.0f) * brightness;
		};

		if (reflection) {
			// Only the part near the floor is seen.
			constexpr float PART = 0.5f;
			const float k = diffuse * brightness * 0.85f;
			const auto fading = [&](uint32_t color, float alpha) {
				return [=](float, float t) {
					const float below = (1.0f - t) * PART * CASE_H * UNIT + at.y;
					return Shade(color, k, alpha * 0.24f * expf(-below * 3.6f) * std::min(1.0f, t * 4.0f));
				};
			};
			const float top = y + CASE_H * (1.0f - PART), height = CASE_H * PART;
			const int kind = i == FRONT ? COVER_FRONT : i == BACK ? COVER_BACK : COVER_SPINE;
			Draw::Texture *cover = box.art && i != EDGE ? box.art->face[kind] : nullptr;
			const float mix = cover ? box.mix[kind] : 0.0f;
			push(origin, right, down);
			if (mix < 1.0f) {
				Draw::Texture *art = i == FRONT && box.info->Ready(GameInfoFlags::PIC1) ? box.info->pic1.texture : nullptr;
				if (art)
					c.Mesh(art, x, top, w, height, 0.33f, 0.5f, 0.67f, 1.0f, 1, 10, fading(RGBA(110, 105, 140), 1.0f - mix));
				else
					c.Mesh(nullptr, x, top, w, height, 0, 0, 0, 0, 1, 10, fading(i == EDGE ? RGBA(12, 12, 16) : box.color ? Shade(box.color, 0.6f) : RGBA(22, 34, 80), 1.0f - mix));
			}
			if (cover)
				c.Mesh(cover, x, top, w, height, 0, 1.0f - PART, 1, 1, 1, 10, fading(WHITE, mix));
			c.Pop();
			continue;
		}

		if (i == SPINE) {
			Draw::Texture *cover = box.art ? box.art->face[COVER_SPINE] : nullptr;
			if (box.mix[COVER_SPINE] < 1.0f) {
				push(origin, down, right * -1.0f);
				DrawSpine(c, box);
				c.Pop();
			}
			push(origin, right, down);
			if (cover) {
				const uint32_t color = alphaMul(WHITE, box.mix[COVER_SPINE]);
				c.Texture(cover, x, y, w, CASE_H, 0, 0, 1, 1, color, color);
			}
		} else {
			push(origin, right, down);
			if (i == EDGE) {
				c.Rect(x, y, w, CASE_H, RGBA(17, 18, 24));
				c.Rect(-1.0f, y, 2, CASE_H, RGBA(0, 0, 0, 170));           // where it opens
				c.Round(-9, -36, 18, 72, 4, RGBA(34, 36, 46));
			} else if (i == FRONT) {
				DrawFront(c, box);
			} else {
				DrawBack(c, box);
			}
		}
		// The light over it: what it takes away as black, what it adds as white, in one go.
		const float keep = std::min(1.0f, diffuse * brightness);
		const bool fine = selected > 0.0f;
		c.Mesh(nullptr, x, y, w, CASE_H, 0, 0, 0, 0, w < 100 ? 2 : fine ? 14 : 5, fine ? 24 : 10, [&](float a, float b) {
			float rgb[3];
			light(a, b, rgb);
			const float most = std::max({ rgb[0], rgb[1], rgb[2] }), alpha = std::clamp(std::max(1.0f - keep, most), 0.004f, 1.0f);
			const auto part = [&](int k) { return std::clamp((int)(rgb[k] / alpha * 255.0f), 0, 255); };
			return RGBA(part(0), part(1), part(2), (int)(alpha * 255.0f + 0.5f));
		});
		// The plastic's edge, which also hides the steps of a slanted line.
		c.RoundLine(x - 0.5f, y - 0.5f, w + 1, CASE_H + 1, 3, Shade(RGBA(190, 200, 225, 90), brightness));
		c.Pop();
	}

	// The outline once the shelf has settled, gone as the case turns over.
	if (!reflection && selected > 0.0f && startedAt_ == 0.0) {
		const float settled = 1.0f - std::clamp(fabsf(position_ - index_) * 2.5f, 0.0f, 1.0f);
		const float strength = settled * (0.50f + 0.08f * wave(2.2)) * (1.0f - std::min(1.0f, fabsf(flip_) * 2.0f));
		if (strength > 0.01f) {
			const auto part = [&](int k) { return (int)Mix(glow_[k], 255.0f, 0.8f); };
			const uint32_t color = RGBA(part(0), part(1), part(2));
			const V3 n = rotate({ 0, 0, 1 });
			push(at + n * HALF_D, rotate({ 1, 0, 0 }), down);
			for (float out : { 2.0f, 3.0f })
				c.RoundLine(-CASE_W * 0.5f - out, -CASE_H * 0.5f - out, CASE_W + 2 * out, CASE_H + 2 * out, 8, alphaMul(color, strength));
			constexpr float WIDE = 30.0f;
			// Around it and not over it: four sides and four corners.
			const float gw = CASE_W + 4, gh = CASE_H + 4;
			for (int gy = -1; gy <= 1; gy++) {
				for (int gx = -1; gx <= 1; gx++) {
					if (!gx && !gy)
						continue;
					const float x = gx < 0 ? -gw * 0.5f - WIDE : gx > 0 ? gw * 0.5f : -gw * 0.5f, y = gy < 0 ? -gh * 0.5f - WIDE : gy > 0 ? gh * 0.5f : -gh * 0.5f;
					c.Mesh(nullptr, x, y, gx ? WIDE : gw, gy ? WIDE : gh, 0, 0, 0, 0, gx ? 8 : 1, gy ? 8 : 1, [&](float a, float b) {
						const float ax = gx < 0 ? 1.0f - a : gx > 0 ? a : 0.0f, ay = gy < 0 ? 1.0f - b : gy > 0 ? b : 0.0f;
						return alphaMul(color, strength * 0.55f * std::max(0.0f, expf(-hypotf(ax, ay) * 3.0f) - 0.0498f));
					});
				}
			}
			c.Pop();
		}
	}
}

// ---- A UMD: its shell, the disc's art in it, and its back with the opening where the disc shows ----

constexpr float UMD_R = 262.0f, UMD_D = 36.0f;  // Half its width, and how thick it is.
constexpr int UMD_SIDES = 64;
// How far the edge is from the middle, from the top to the bottom, measured on pictures of them. The other side is the same.
static const float UMD_EDGE[UMD_SIDES / 2 + 1] = {
	1.000f, 1.000f, 1.000f, 1.002f, 1.004f, 1.004f, 1.004f, 1.004f, 1.006f, 1.008f, 1.008f, 1.008f, 1.008f, 1.006f, 1.003f, 1.000f, 1.000f,
	1.006f, 1.019f, 1.045f, 1.082f, 1.133f, 1.190f, 1.212f, 1.186f, 1.144f, 1.105f, 1.075f, 1.046f, 1.026f, 1.013f, 1.004f, 1.000f,
};
constexpr float LABEL_R = 0.905f, LABEL_Y = -0.02f, HUB_R = 0.40f;  // The disc's art, as parts of UMD_R.
constexpr float DISC_R = 0.88f;  // What turns of a real one.

static float UmdEdge(int i) {
	i %= UMD_SIDES;
	return UMD_EDGE[i <= UMD_SIDES / 2 ? i : UMD_SIDES - i];
}

void ShelfView::DrawUmd(Canvas &c, const Case &box, float d, bool reflection) {
	auto [at, turn, brightness, selected] = PoseOf(d);
	at.y += FLOOR + UMD_R * UNIT;
	const float spin = box.real ? spin_ : 0.0f;
	if (box.real) {
		// It comes down from above, turning once.
		const float left = 1.0f - SmoothStep(0.0f, 0.9f, (float)(lastDraw_ - arrivedAt_));
		at.y += left * left * 3.2f;
		turn += left * 2.0f * (float)M_PI;
	}
	const float ct = cosf(turn), st = sinf(turn);
	const auto rotate = [&, ct = ct, st = st](V3 p) { return V3{ p.x * ct + p.z * st, p.y, -p.x * st + p.z * ct }; };
	const V3 eye{ EYE.x + shift_, EYE.y, EYE.z }, down{ 0, -1, 0 };
	const float since = (float)(lastDraw_ - movedAt_);
	const bool sweep = selected > 0.0f && since < 1.2f && !reflection;
	const bool back = Dot(rotate({ 0, 0, 1 }), eye - (at + rotate({ 0, 0, 1 }) * (UMD_D * 0.5f * UNIT))) <= 0.0f;
	const float side = back ? -1.0f : 1.0f;
	const V3 n = rotate({ 0, 0, side }), right = rotate({ side, 0, 0 }), origin = at + n * (UMD_D * 0.5f * UNIT);

	// Around the middle of the side that's seen, z towards the eye.
	{
		const auto mirrored = [&](V3 p, bool point) { return reflection ? V3{ p.x, (point ? 2.0f * FLOOR : 0.0f) - p.y, p.z } : p; };
		float o[3], r[3], v[3], z[3];
		Project(mirrored(origin, true), shift_, true, o);
		Project(mirrored(right * UNIT, false), shift_, false, r);
		Project(mirrored(down * UNIT, false), shift_, false, v);
		Project(mirrored(n * UNIT, false), shift_, false, z);
		c.PushPlane(o, r, v, z);
	}
	const auto world = [&](float x, float y) { return origin + right * (x * UNIT) + down * (y * UNIT); };
	const auto around = [](int i) { return i * 2.0f * (float)M_PI / UMD_SIDES; };
	const auto outline = [&](int i, float k, float *x, float *y) {
		*x = sinf(around(i)) * UmdEdge(i) * UMD_R * k * (back ? -1.0f : 1.0f);
		*y = -cosf(around(i)) * UmdEdge(i) * UMD_R * k;
	};
	using Vertex = Canvas::Vertex;
	const float discMix = box.art && box.art->face[COVER_DISC] ? box.mix[COVER_DISC] : 0.0f;
	Draw::Texture *picture = discMix > 0.0f ? box.art->face[COVER_DISC] : nullptr;
	// What stands in for a picture of the disc, and the largest circle in it.
	Draw::Texture *art = nullptr;
	float artU = 0.5f, artV = 0.5f, artRU = 0.5f, artRV = 0.5f;
	if (box.art && box.art->face[COVER_FRONT]) {
		art = box.art->face[COVER_FRONT];
		artV = 0.42f;
		artRV = 0.5f * CASE_W / CASE_H;
	} else if (box.info->Ready(GameInfoFlags::PIC1) && box.info->pic1.texture) {
		art = box.info->pic1.texture;
		artRU = 0.5f * art->Height() / std::max(1, art->Width());
	} else if (box.info->Ready(GameInfoFlags::ICON) && box.info->icon.texture) {
		art = box.info->icon.texture;
		artRU = 0.5f * art->Height() / std::max(1, art->Width());
	}

	if (reflection) {
		const float k = brightness * 0.8f;
		const auto fading = [&](float y, float mix) {
			const float above = world(0, y).y - FLOOR;
			return mix * 0.24f * expf(-above * 3.6f);
		};
		c.Surface(nullptr, UMD_SIDES, 8, [&](int i, int row) {
			Vertex v{};
			outline(i, row / 8.0f, &v.x, &v.y);
			v.color = Shade(RGBA(190, 194, 206), k, fading(v.y, 1.0f - (back ? 0.0f : discMix)));
			return v;
		});
		if (!back && (picture || art)) {
			c.Surface(picture ? picture : art, UMD_SIDES, 8, [&](int i, int row) {
				Vertex v{};
				if (picture) {
					outline(i, row / 8.0f, &v.x, &v.y);
					v.u = 0.5f + v.x / UMD_R * 0.5f;
					v.v = 0.5f + v.y / UMD_R * 0.5f;
				} else {
					const float r = Mix(HUB_R, LABEL_R, row / 8.0f), a = around(i);
					v.x = sinf(a) * r * UMD_R;
					v.y = (-cosf(a) * r + LABEL_Y) * UMD_R;
					v.u = artU + sinf(a - spin) * r / LABEL_R * artRU;
					v.v = artV - cosf(a - spin) * r / LABEL_R * artRV;
				}
				v.color = Shade(WHITE, k, fading(v.y, picture ? discMix : 1.0f));
				return v;
			});
		}
		c.Pop();
		return;
	}

	const V3 l1 = Unit({ -0.45f, 0.55f, 0.70f }), l2 = Unit({ 0.65f, 0.15f, 0.75f }), studio = Unit({ -0.30f, 0.80f, 0.52f });
	const auto diffuseOf = [&](V3 normal) { return 0.46f + 0.62f * std::max(Dot(normal, l1), 0.0f) + 0.16f * std::max(Dot(normal, l2), 0.0f); };

	// The edge around it. It curves outwards, so what is seen of it is never behind another part of it.
	const auto edgeNormal = [&](int i) {
		float x0, y0, x1, y1;
		outline(i + UMD_SIDES - 1, 1.0f, &x0, &y0);
		outline(i + 1, 1.0f, &x1, &y1);
		const float dx = x1 - x0, dy = y1 - y0, length = std::max(0.001f, hypotf(dx, dy)) * (back ? -1.0f : 1.0f);
		return right * (dy / length) + down * (-dx / length);
	};
	c.Surface(nullptr, UMD_SIDES, 4, [&](int i, int row) {
		Vertex v{};
		outline(i, 1.0f, &v.x, &v.y);
		v.z = -UMD_D * row / 4.0f;
		const V3 normal = edgeNormal(i);
		const V3 p = world(v.x, v.y) + n * (v.z * UNIT);
		const float facing = Dot(normal, Unit(eye - p));
		const float seam = row == 2 ? 0.72f : 1.0f;  // Its two halves meet in the middle.
		const float gleam = powf(std::max(0.0f, Dot(normal, Unit(l1 + Unit(eye - p)))), 40.0f) * 0.35f;
		v.color = facing > -0.02f ? Shade(RGBA(206, 210, 220), std::min(1.0f, (diffuseOf(normal) * 0.82f + gleam) * brightness) * seam) : 0;
		return v;
	});

	const auto plate = [&](float from, float to, int rows, const std::function<uint32_t(float, float)> &color) {
		c.Surface(nullptr, UMD_SIDES, rows, [&](int i, int row) {
			Vertex v{};
			outline(i, Mix(from, to, (float)row / rows), &v.x, &v.y);
			v.color = color(v.x / UMD_R, v.y / UMD_R);
			return v;
		});
	};
	// A ring around the disc's middle, its color by angle and by how far out it is, 0 to 1.
	const auto ring = [&](float from, float to, int rows, const std::function<uint32_t(float, float)> &color) {
		c.Surface(nullptr, UMD_SIDES, rows, [&](int i, int row) {
			Vertex v{};
			const float t = (float)row / rows, r = Mix(from, to, t);
			v.x = sinf(around(i)) * r * UMD_R;
			v.y = (-cosf(around(i)) * r + LABEL_Y) * UMD_R;
			v.color = color(around(i), t);
			return v;
		});
	};
	const auto line = [&](float r, uint32_t color) {
		const uint32_t clear = colorAlpha(color, 0.0f);
		ring(r - 0.012f, r + 0.012f, 2, [=](float, float t) { return t > 0.3f && t < 0.7f ? color : clear; });
	};

	if (back) {
		plate(0.0f, 1.0f, 3, [](float, float y) { return Shade(RGBA(226, 229, 236), 0.97f - 0.05f * y); });
		line(LABEL_R, RGBA(60, 66, 84, 90));
		// The opening for the laser: the disc behind it is a mirror with a rainbow in it.
		const float roll = turn * 3.0f + spin;
		c.Surface(nullptr, 14, 18, [&](int i, int row) {
			Vertex v{};
			const float a = (i / 14.0f - 0.5f) * 2.0f, b = row / 18.0f;
			const float r = Mix(0.20f, 0.82f, b), half = 0.155f * sqrtf(std::max(0.75f, 1.0f - powf(fabsf(b * 2.0f - 1.0f), 10.0f)));
			v.x = a * half * UMD_R;
			v.y = (r + LABEL_Y) * UMD_R;
			const float hue = r * 7.0f + a * 1.6f + roll;
			const auto wave = [&](float phase) { return 0.5f + 0.5f * sinf(hue + phase); };
			const float shine = 0.45f + 0.55f * powf(fabsf(cosf(a * 1.3f + roll * 0.7f)), 3.0f);
			v.color = RGBA((int)((110 + 100 * wave(0.0f)) * shine), (int)((115 + 95 * wave(2.1f)) * shine), (int)((130 + 110 * wave(4.2f)) * shine));
			return v;
		});
		c.RoundLine(-0.158f * UMD_R, (0.19f + LABEL_Y) * UMD_R, 0.316f * UMD_R, 0.64f * UMD_R, 14, RGBA(70, 76, 94, 150));
		// The metal in the middle.
		ring(0.0f, 0.165f, 3, [&](float a, float t) {
			const int v = (int)(168 + 60 * sinf(a * 2.0f + roll) * t);
			return RGBA(v, v + 3, v + 10);
		});
		line(0.165f, RGBA(60, 66, 84, 170));
		ring(0.0f, 0.045f, 1, [](float, float) { return RGBA(54, 58, 72); });
		if (!box.id.empty())
			c.Text(box.id, 0, -0.52f * UMD_R, 20, RGBA(96, 104, 128), ALIGN_HCENTER);
	} else {
		if (discMix < 1.0f) {
			plate(0.0f, 1.0f, 3, [](float, float y) { return Shade(RGBA(232, 235, 242), 0.98f - 0.05f * y); });
			const uint32_t base = box.color ? box.color : RGBA(30, 50, 118);
			ring(HUB_R, LABEL_R, 2, [&](float, float) { return base; });
			if (art) {
				c.Surface(art, UMD_SIDES, 6, [&](int i, int row) {
					const float r = Mix(HUB_R, LABEL_R, row / 6.0f), a = around(i), from = a - spin;
					return Vertex{ sinf(a) * r * UMD_R, (-cosf(a) * r + LABEL_Y) * UMD_R, 0, artU + sinf(from) * r / LABEL_R * artRU, artV - cosf(from) * r / LABEL_R * artRV, WHITE };
				});
			}
			line(LABEL_R, RGBA(20, 24, 40, 150));
			line(HUB_R, RGBA(20, 24, 40, 110));
			c.Text("UMD", 0, (LABEL_Y - 0.03f) * UMD_R, 58, RGBA(104, 124, 190), ALIGN_HCENTER);
			if (!box.id.empty())
				c.Text(box.id, 0, (LABEL_Y + 0.15f) * UMD_R, 17, RGBA(120, 128, 154), ALIGN_HCENTER);
		}
		if (picture) {
			const uint32_t color = alphaMul(WHITE, discMix);
			c.Surface(picture, UMD_SIDES, 6, [&](int i, int row) {
				Vertex v{};
				outline(i, row / 6.0f, &v.x, &v.y);
				// A little inside its edge: the cut around a picture isn't always clean.
				v.u = 0.5f + v.x / UMD_R * 0.494f;
				v.v = 0.5f + v.y / UMD_R * 0.494f;
				v.color = color;
				return v;
			});
			if (box.real) {
				// The disc in it turns, its shell doesn't.
				c.Surface(picture, UMD_SIDES, 6, [&](int i, int row) {
					Vertex v{};
					const float r = DISC_R * row / 6.0f, a = around(i), from = a - spin;
					v.x = sinf(a) * r * UMD_R;
					v.y = (-cosf(a) * r + LABEL_Y) * UMD_R;
					v.u = 0.5f + sinf(from) * r * 0.494f;
					v.v = 0.5f + (-cosf(from) * r + LABEL_Y) * 0.494f;
					v.color = color;
					return v;
				});
				line(DISC_R, RGBA(20, 24, 40, (int)(110 * discMix)));
			}
		}
		if (box.real) {
			// Two streaks of light that go around with it.
			ring(HUB_R * 0.5f, DISC_R, 3, [&](float a, float t) {
				const float streak = powf(fabsf(cosf(a - spin)), 24.0f);
				return RGBA(255, 255, 255, (int)(46.0f * streak * Smooth(std::min(1.0f, t * 3.0f))));
			});
		}
	}

	// The light over it, as on a case.
	const float keep = std::min(1.0f, diffuseOf(n) * brightness);
	plate(0.0f, 1.0f, selected > 0.0f ? 12 : 5, [&](float a, float b) {
		const V3 p = world(a * UMD_R, b * UMD_R), v = Unit(eye - p);
		const float nv = std::max(Dot(n, v), 0.0f), fresnel = 0.04f + 0.96f * powf(1.0f - nv, 5.0f);
		// The plastic over the disc is a little domed.
		const V3 domed = Unit(n + right * (a * 0.16f) + down * (b * 0.16f));
		const V3 r = domed * (2.0f * Dot(domed, v)) - v;
		float add = powf(std::max(Dot(domed, Unit(l1 + v)), 0.0f), 90.0f) * 0.40f + (SmoothStep(0.62f, 0.97f, Dot(r, studio)) * 0.26f + 0.02f) * Mix(0.35f, 1.0f, fresnel);
		if (sweep) {
			const float band = (a + 1.0f) * 0.4f + (1.0f - b) * 0.225f - (-0.3f + since * 1.6f);
			add += expf(-band * band * 40.0f) * 0.16f * (1.0f - SmoothStep(0.6f, 1.2f, since));
		}
		const float rim = powf(1.0f - nv, 3.0f) * 0.45f * selected;
		float rgb[3];
		for (int i = 0; i < 3; i++)
			rgb[i] = (add + rim * glow_[i] / 255.0f) * brightness;
		const float most = std::max({ rgb[0], rgb[1], rgb[2] }), alpha = std::clamp(std::max(1.0f - keep, most), 0.004f, 1.0f);
		const auto part = [&](int i) { return std::clamp((int)(rgb[i] / alpha * 255.0f), 0, 255); };
		return RGBA(part(0), part(1), part(2), (int)(alpha * 255.0f + 0.5f));
	});
	// Its rim, soft on both sides: it also hides the steps of the outline.
	const auto rim = [&](float inside, float middle, float outside, uint32_t color) {
		c.Surface(nullptr, UMD_SIDES, 2, [&](int i, int row) {
			Vertex v{};
			outline(i, 1.0f + (row == 0 ? inside : row == 1 ? middle : outside) / UMD_R, &v.x, &v.y);
			v.color = row == 1 ? color : colorAlpha(color, 0.0f);
			return v;
		});
	};
	rim(-3.0f, -0.5f, 1.5f, Shade(RGBA(244, 246, 252, 200), brightness));

	if (selected > 0.0f && startedAt_ == 0.0) {
		const float settled = 1.0f - std::clamp(fabsf(position_ - index_) * 2.5f, 0.0f, 1.0f);
		const float wave = sinf((float)fmod(lastDraw_ * 2.2, 2.0 * M_PI));
		const float strength = settled * (0.50f + 0.08f * wave) * (1.0f - std::min(1.0f, fabsf(flip_) * 2.0f));
		if (strength > 0.01f) {
			const auto part = [&](int k) { return (int)Mix(glow_[k], 255.0f, 0.8f); };
			const uint32_t color = RGBA(part(0), part(1), part(2));
			rim(1.0f, 3.0f, 5.0f, alphaMul(color, strength));
			c.Surface(nullptr, UMD_SIDES, 8, [&](int i, int row) {
				Vertex v{};
				const float t = row / 8.0f;
				outline(i, 1.0f + (2.0f + 30.0f * t) / UMD_R, &v.x, &v.y);
				v.color = alphaMul(color, strength * 0.55f * std::max(0.0f, expf(-t * 3.0f) - 0.0498f));
				return v;
			});
		}
	}
	c.Pop();
}

void ShelfView::Animate(float dt) {
	const float h = dt / 4;
	// The shelf follows the selection on a critically damped spring.
	for (int i = 0; i < 4; i++) {
		constexpr float K = 150.0f;
		speed_ += (K * (index_ - position_) - 2.0f * sqrtf(K) * speed_) * h;
		position_ += speed_ * h;
	}
	// A UMD starts fast and settles, is faster while it's copied, and speeds up as its game starts.
	const float since = (float)(lastDraw_ - arrivedAt_);
	const float speed = startedAt_ > 0.0 ? 22.0f : GetUmdCopy().state == UmdCopy::RUNNING ? 6.0f : 2.2f + 14.0f * expf(-std::max(0.0f, since) * 1.1f);
	spinSpeed_ += (speed - spinSpeed_) * (1.0f - expf(-dt * 4.0f));
	spin_ = fmodf(spin_ + spinSpeed_ * dt, 2.0f * (float)M_PI);
	choiceIn_ = choice_ ? std::min(1.0f, choiceIn_ + dt / 0.16f) : std::max(0.0f, choiceIn_ - dt / 0.16f);
	slide_ = open_ ? std::min(1.0f, slide_ + dt / 0.22f) : std::max(0.0f, slide_ - dt / 0.22f);

	// The case turns with the right stick, the further it's pushed the more, and stays turned with its click. A soft spring and a limit
	// to its speed: it has weight.
	float target = 0.0f;
	if (!open_ && !choice_ && slide_ < 0.05f && startedAt_ == 0.0 && !Games().empty()) {
		constexpr float DEAD = 0.35f, FULL = 0.95f, CURVE = 2.2f;
		const float push = fabsf(StickX());
		if (push > DEAD) {
			flipHeld_ = false;
			const float side = StickX() < 0.0f ? -1.0f : 1.0f;
			if (side != flipSide_) {
				// The same angle, counted from the other side.
				flip_ = -flip_;
				flipSpeed_ = -flipSpeed_;
				flipSide_ = side;
			}
			target = powf(std::min(1.0f, (push - DEAD) / (FULL - DEAD)), CURVE);
		}
		if (flipHeld_)
			target = 1.0f;
	} else {
		flipHeld_ = false;
	}
	// Two flips are a whole turn: the shorter way.
	const float want = target - flip_ > 1.5f ? target - 2.0f : target - flip_ < -1.5f ? target + 2.0f : target;
	for (int i = 0; i < 4; i++) {
		constexpr float K = 60.0f, DAMPING = 0.85f, MOST = 2.6f;
		flipSpeed_ = std::clamp(flipSpeed_ + (K * (want - flip_) - 2.0f * sqrtf(K) * DAMPING * flipSpeed_) * h, -MOST, MOST);
		flip_ += flipSpeed_ * h;
	}
	if (flip_ > 1.04f)
		flip_ -= 2.0f;
	else if (flip_ < -1.04f)
		flip_ += 2.0f;
	if (target == 0.0f && fabsf(flip_) < 0.002f && fabsf(flipSpeed_) < 0.01f)
		flip_ = flipSpeed_ = 0.0f;
}

static std::string UpdateHint() {
	const UpdateStatus status = GetUpdateStatus();
	return status.state == UpdateStatus::AVAILABLE ? "Update to " + VersionOf(status.tag) : "System update";
}

void ShelfView::Draw(UIContext &dc) {
	DrawShelf(dc);
	// The cases come in as the intro's name leaves.
	if (IntroPlaying() && DrawIntro(dc) && !Games().empty())
		position_ = index_ - 3.5f;
}

void ShelfView::DrawShelf(UIContext &dc) {
	Canvas c(dc);
	const double now = time_now_d();
	const float dt = lastDraw_ > 0.0 ? (float)std::min(now - lastDraw_, 0.05) : 0.0f;
	lastDraw_ = now;
	Animate(dt);
	const float slide = Smooth(slide_);
	shift_ = SHEET_SHIFT * slide;

	DrawBackdrop(dc, 1.0f);

	const std::vector<Path> &games = Games();
	if (games.empty()) {
		DrawWordmark(c, !IntroPlaying());
		if (!g_search.empty()) {
			c.Text("No game matches \xE2\x80\x9C" + g_search + "\xE2\x80\x9D", 960 - 400.0f * slide, 540, 32, DIM, ALIGN_HCENTER);
		} else if (screen_->Scanning()) {
			c.Text("Looking for games...", 960, 540, 32, DIM, ALIGN_HCENTER);
		} else {
			const float dx = -400.0f * slide;
			c.Round(560 + dx, 330, 800, 380, 26, colorAlpha(CurrentTheme().panel, 0.92f));
			c.RoundLine(560 + dx, 330, 800, 380, 26, colorAlpha(CurrentTheme().line, 0.235f));
			c.Icon(ImageID("I_UMD"), 960 + dx, 410, 72, CurrentTheme().accent);
			c.Text("No games here yet", 960 + dx, 490, 36, WHITE, ALIGN_HCENTER);
			c.TextBox("Put PSP games (ISO, CSO, CHD or PBP) in\n" + (g_Config.memStickDirectory / "games").ToVisualString() +
				"\nor in a folder named PSP or games on a USB drive, then press Cross.", 600 + dx, 540, 720, 150, 24, DIM, ALIGN_HCENTER);
		}
		if (slide_ > 0.005f)
			sheet_.Draw(c, (1.0f - slide) * 860.0f);
		if (open_)
			DrawHints(c, sheet_.Hints("Back"));
		else
			DrawHints(c, !g_search.empty() ? std::vector<Hint>{ { { "o" }, "Show all" }, { { "square" }, "Settings" }, { { "R2" }, "Search" } } :
				std::vector<Hint>{ { { "x" }, "Look again" }, { { "square" }, "Settings" }, { { "triangle" }, "Files" }, { { "L2" }, UpdateHint() } });
		return;
	}

	std::shared_ptr<GameInfo> selected = Info(games[index_], &dc);
	if (musicFor_ != games[index_] && now - movedAt_ > 0.6) {
		musicFor_ = games[index_];
		g_BackgroundAudio.SetGame(musicFor_);
	}

	// The cases, the ones nearest the selection last.
	struct Place { int game; float distance; Case box; };
	std::vector<Place> places;
	std::vector<Covers::Game> wanted;
	const int count = (int)games.size();
	for (int i = std::max(0, (int)floorf(position_) - VISIBLE); i <= std::min(count - 1, (int)ceilf(position_) + VISIBLE); i++)
		places.push_back({ i, i - position_, CaseOf(dc, games[i], dt) });
	std::sort(places.begin(), places.end(), [&](const Place &a, const Place &b) { return abs(a.game - index_) < abs(b.game - index_); });
	for (const Place &place : places) {
		if (!place.box.id.empty())
			wanted.push_back({ place.box.id, place.box.title, Discs() || place.box.real });
	}
	covers_.Want(dc.GetDrawContext(), wanted);
	for (Place &place : places)
		place.box.art = place.box.id.empty() ? nullptr : covers_.Find(place.box.id);
	std::sort(places.begin(), places.end(), [](const Place &a, const Place &b) { return fabsf(a.distance) > fabsf(b.distance); });

	// The light behind has the theme's color, whatever the game.
	const uint32_t light = CurrentTheme().light;
	for (int i = 0; i < 3; i++)
		glow_[i] += ((float)((light >> (8 * i)) & 0xFF) - glow_[i]) * (1.0f - expf(-dt * 5.0f));
	const float centre = 960.0f - SHEET_SHIFT * LENS / 6.75f * slide;
	c.Glow(centre, 500, 640, 560, RGBA((int)glow_[0], (int)glow_[1], (int)glow_[2], 105));

	for (const Place &place : places)
		Discs() || place.box.real ? DrawUmd(c, place.box, place.distance, true) : DrawBox(c, place.box, place.distance, true);
	for (const Place &place : places)
		Discs() || place.box.real ? DrawUmd(c, place.box, place.distance, false) : DrawBox(c, place.box, place.distance, false);

	DrawWordmark(c, !IntroPlaying());
	if (!g_search.empty()) {
		const float width = std::min(c.TextWidth(g_search, 22), 460.0f) + 74.0f, x = centre - width * 0.5f;
		c.Round(x, 42, width, 46, 23, colorAlpha(CurrentTheme().panel, 0.92f));
		c.RoundLine(x, 42, width, 46, 23, colorAlpha(CurrentTheme().accent, 0.6f));
		c.Icon(ImageID("I_SEARCH"), x + 28, 65, 20, CurrentTheme().accent);
		c.TextFit(g_search, x + 48, 65, width - 66, 22, WHITE);
	}
	const float words = 1.0f - slide;
	if (words > 0.01f) {
		c.TextFit(TitleOf(*selected, games[index_]), centre, 880, 1500, 44, alphaMul(WHITE, words), ALIGN_HCENTER);
		std::string details;
		const bool real = IsUmd(games[index_]);
		if (selected->Ready(GameInfoFlags::PARAM_SFO)) {
			details = selected->id;
			if (selected->region < GameRegion::COUNT)
				details += (details.empty() ? "" : "  \xC2\xB7  ") + std::string(GameRegionToString(selected->region));
			if (g_Config.HasGameConfig(selected->id))
				details += "  \xC2\xB7  own settings";
		}
		if (real)
			details = "UMD in your PSP" + (details.empty() ? "" : "  \xC2\xB7  " + details);
		c.Text(details, centre, 930, 22, alphaMul(DIM, words), ALIGN_HCENTER);
		const UmdCopy copy = GetUmdCopy();
		if (copy.state == UmdCopy::RUNNING)
			DrawCopy(c, copy, centre, 966, words);
		c.Text(StringFromFormat("%d / %d", index_ + 1, count), 1865, 1029, 18, alphaMul(FAINT, words), ALIGN_RIGHT);
	}
	const float said = (float)(now - noticeAt_);
	if (!notice_.empty() && said < 7.0f) {
		const float alpha = Smooth(std::min(said / 0.25f, 1.0f)) * Smooth(std::min((7.0f - said) / 0.5f, 1.0f));
		const float width = std::min(c.TextWidth(notice_, 24), 1100.0f) + 56.0f, y = g_search.empty() ? 42.0f : 100.0f;
		c.Round(centre - width * 0.5f, y, width, 52, 26, colorAlpha(CurrentTheme().panel, 0.95f * alpha));
		c.RoundLine(centre - width * 0.5f, y, width, 52, 26, colorAlpha(CurrentTheme().accent, 0.6f * alpha));
		c.TextFit(notice_, centre, y + 26, width - 50, 24, alphaMul(WHITE, alpha), ALIGN_HCENTER);
	}
	if (slide_ > 0.005f)
		sheet_.Draw(c, (1.0f - slide) * 860.0f);
	if (choiceIn_ > 0.005f)
		DrawChoice(c);
	if (open_) {
		DrawHints(c, sheet_.Hints("Back"));
	} else if (choice_) {
		DrawHints(c, { { { "x" }, "Select" }, { { "updown" }, "Move" }, { { "o" }, "Back" } });
	} else {
		std::vector<Hint> hints{ { { "x" }, IsUmd(games[index_]) ? "Play or copy" : "Play" } };
		if (count > 1) {
			hints.push_back({ { "leftright" }, "Browse" });
			hints.push_back({ { "L1", "R1" }, "Jump" });
		}
		hints.push_back({ { "square" }, "Settings" });
		hints.push_back({ { "triangle" }, "Files" });
		hints.push_back({ { "L2" }, UpdateHint() });
		hints.push_back({ { "R2" }, "Search" });
		if (!g_search.empty())
			hints.push_back({ { "o" }, "Show all" });
		DrawHints(c, hints);
	}

	// A game starts: its case comes closer and everything goes dark, then it's its turn.
	if (startedAt_ > 0.0) {
		const double since = now - startedAt_;
		c.Rect(-2000, 0, 6000, 1080, RGBA(0, 0, 0, (int)(255 * SmoothStep(0.1f, (float)START_TIME, (float)since))));
		if (since > START_TIME && !started_) {
			started_ = true;
			System_PostUIMessage(UIMessage::REQUEST_GAME_BOOT, g_selected.ToString());
		} else if (since > START_TIME + 3.0) {
			startedAt_ = 0.0;  // It didn't.
		}
	}
}

void ShelfView::DrawCopy(Canvas &c, const UmdCopy &copy, float centre, float y, float alpha) {
	const float part = copy.total > 0 ? (float)((double)copy.done / copy.total) : 0.0f, width = 520.0f;
	c.Round(centre - width * 0.5f, y - 3, width, 6, 3, alphaMul(RGBA(255, 255, 255, 40), alpha));
	c.Round(centre - width * 0.5f, y - 3, std::max(6.0f, width * part), 6, 3, alphaMul(CurrentTheme().accent, alpha));
	std::string text = StringFromFormat("Copying to the PS5: %d %%", (int)(part * 100.0f));
	// How long it takes is only known after a while.
	if (copy.seconds > 5.0 && copy.done > 0) {
		const int minutes = (int)((copy.total - copy.done) * copy.seconds / copy.done / 60.0) + 1;
		text += minutes > 1 ? StringFromFormat("  \xC2\xB7  about %d minutes left", minutes) : "  \xC2\xB7  less than a minute left";
	}
	c.Text(text, centre, y + 20, 18, alphaMul(DIM, alpha), ALIGN_HCENTER);
}

std::vector<ShelfView::Option> ShelfView::UmdOptions() {
	const UmdDisc disc = CurrentUmd();
	std::shared_ptr<GameInfo> info = Info(disc.path, nullptr);
	const bool ready = info->Ready(GameInfoFlags::PARAM_SFO);
	const std::string title = TitleOf(*info, disc.path), id = ready ? info->id : "";
	const UmdCopy copy = GetUmdCopy();
	const bool copying = copy.state == UmdCopy::RUNNING;

	std::vector<Option> options;
	const Path there = copying || !ready ? Path() : CopyOfUmd(disc, title, id);
	if (!there.empty())
		options.push_back({ ImageID("I_FOLDER"), "Play the copy on the PS5", "It loads fast, and the disc isn't needed.", [=] { Start(there); } });
	options.push_back({ ImageID("I_UMD"), "Play from the UMD", copying ? "The copy waits while you play." : "Loading is slower at first. Keep the PSP connected.", [=] { Start(disc.path); } });
	if (copying) {
		options.push_back({ ImageID("I_CROSS"), "Stop copying", "What was copied so far is removed.", [] { StopUmdCopy(); } });
	} else if (there.empty()) {
		options.push_back({ ImageID("I_FOLDER"), "Copy to the PS5", NiceSizeFormat(disc.size) + ". Then it plays without the disc.", [=] {
			if (ready)
				StartUmdCopy(disc, title, id);
			else
				Say("The UMD is still being read. Try again in a moment.");
		} });
	}
	return options;
}

void ShelfView::DrawChoice(Canvas &c) {
	const float in = Smooth(choiceIn_), top = 340.0f + (1.0f - in) * 24.0f, x = 560.0f, w = 800.0f;
	c.Rect(-2000, 0, 6000, 1080, RGBA(0, 0, 0, (int)(130 * in)));
	const UmdDisc disc = CurrentUmd();
	if (disc.path.empty())
		return;
	const std::vector<Option> options = UmdOptions();
	choiceRow_ = std::clamp(choiceRow_, 0, (int)options.size() - 1);
	const float h = 122.0f + 104.0f * options.size();
	const Theme &theme = CurrentTheme();
	c.Round(x, top, w, h, 26, colorAlpha(theme.panel, 0.97f * in));
	c.RoundLine(x, top, w, h, 26, colorAlpha(theme.line, 0.235f * in));
	c.TextFit(TitleOf(*Info(disc.path, nullptr), disc.path), 960, top + 54, w - 80, 34, alphaMul(WHITE, in), ALIGN_HCENTER, true);
	for (int i = 0; i < (int)options.size(); i++) {
		const float y = top + 100.0f + i * 104.0f;
		const bool here = i == choiceRow_;
		if (here) {
			c.Round(x + 24, y, w - 48, 94, 16, RGBA(255, 255, 255, (int)(34 * in)));
			c.RoundLine(x + 24, y, w - 48, 94, 16, alphaMul(theme.accent, in));
		}
		c.Icon(options[i].icon, x + 74, y + 47, 40, alphaMul(here ? WHITE : DIM, in));
		c.Text(options[i].title, x + 122, y + 32, 27, alphaMul(WHITE, in));
		c.TextFit(options[i].note, x + 122, y + 65, w - 180, 20, alphaMul(DIM, in));
	}
}

void ShelfView::Start(const Path &path) {
	g_selected = path;
	startedAt_ = time_now_d();
	started_ = false;
}

void ShelfView::Move(int by) {
	const int count = (int)Games().size();
	const int next = std::clamp(index_ + by, 0, std::max(0, count - 1));
	if (next == index_)
		return;
	index_ = next;
	flipHeld_ = false;
	movedAt_ = time_now_d();
	g_selected = Games()[index_];
	if (!musicFor_.empty()) {
		musicFor_.clear();
		g_BackgroundAudio.SetGame(Path());
	}
	UI::PlayUISound(UI::UISound::SELECT);
}

std::string ShelfView::SelectedID() {
	const std::vector<Path> &games = Games();
	if (index_ >= (int)games.size())
		return "";
	std::shared_ptr<GameInfo> info = Info(games[index_], nullptr);
	return info->Ready(GameInfoFlags::PARAM_SFO) ? info->id : "";
}

// What an open sheet was showing.
static struct {
	bool open = false;
	std::string config;
	std::vector<Sheet::Page> path;
	int tab = 0, row = 0;
} g_kept;

ShelfView::~ShelfView() {
	g_kept = { open_, loadedConfig_, sheet_.path, sheet_.tab, sheet_.row };
	CloseSheet();
}

void ShelfView::Restore() {
	if (!g_kept.open)
		return;
	open_ = true;
	slide_ = 1.0f;
	if (!g_kept.config.empty() && g_kept.config == SelectedID() && g_Config.LoadGameConfig(g_kept.config))
		loadedConfig_ = g_kept.config;
	sheet_.path = g_kept.path;
	sheet_.tab = g_kept.tab;
	sheet_.row = g_kept.row;
	FillSheet();
}

// Whether other games match than before.
bool ShelfView::FindMatches() {
	searchAgain_ = time_now_d() + 0.5;
	std::vector<Path> matches;
	const auto lower = [](std::string text) {
		std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return c < 128 ? tolower(c) : c; });
		return text;
	};
	const std::string wanted = lower(g_search);
	if (!wanted.empty()) {
		for (const Path &path : screen_->Games()) {
			std::shared_ptr<GameInfo> info = Info(path, nullptr);
			const std::string id = info->Ready(GameInfoFlags::PARAM_SFO) ? info->id : "";
			if (lower(TitleOf(*info, path) + "\n" + path.GetFilename() + "\n" + id).find(wanted) != std::string::npos)
				matches.push_back(path);
		}
	}
	const bool changed = matches != matches_;
	matches_ = std::move(matches);
	return changed;
}

void ShelfView::OpenSearch() {
	System_InputBoxGetString(screen_->GetRequesterToken(), "Search games", g_search, false, [](std::string_view text, int) {
		g_search = StripSpaces(text);
		g_searched = true;
	});
}

// The settings at the row for updates, which looks for one.
void ShelfView::OpenUpdate() {
	OpenSheet(true);
	for (size_t i = 0; i < sheet_.Rows().size(); i++) {
		if (sheet_.Rows()[i].tile && sheet_.Rows()[i].title == "PS5SXP") {
			sheet_.row = (int)i;
			const std::function<void()> click = sheet_.Rows()[i].click;
			click();
			break;
		}
	}
	if (GetUpdateStatus().state != UpdateStatus::AVAILABLE)
		CheckForUpdate();
}

void ShelfView::OpenSheet(bool allGames) {
	open_ = true;
	sheet_.tab = sheet_.row = 0;
	sheet_.path.clear();
	const std::string id = SelectedID();
	if (!allGames && !id.empty() && g_Config.HasGameConfig(id) && g_Config.LoadGameConfig(id))
		loadedConfig_ = id;
	FillSheet();
}

void ShelfView::FillSheet() {
	const std::vector<Path> &games = Games();
	const Path path = index_ < (int)games.size() ? games[index_] : Path();
	const std::string id = SelectedID();
	ScreenManager *screens = screen_->screenManager();
	const std::string title = path.empty() ? "All games" : TitleOf(*Info(path, nullptr), path);
	const bool thisGame = !loadedConfig_.empty();
	SheetHost *host = screen_->Host();
	host->path = path;
	host->open = [this](Sheet::Page page) { sheet_.Open(std::move(page)); };
	host->thisGame = [this] { return !loadedConfig_.empty(); };
	sheet_.title = title;
	sheet_.thisGame = thisGame;
	Sheet::Tab settings = SettingsTab(host, thisGame, false);
	if (!path.empty()) {
		Row details;
		details.icon = ImageID("I_UMD");
		details.title = "About this game";
		details.description = "Its size, saves and files, with a way to delete them.";
		details.click = [=] { screens->push(new GameScreen(path, false)); };
		details.group = true;
		settings.rows.push_back(std::move(details));
	}
	Row close;
	close.icon = ImageID("I_EXIT");
	close.title = "Close PS5SXP";
	close.description = "Saves the settings and goes back to the PS5's home screen.";
	close.click = [] {
		g_Config.Save("SXShelf::Close");
		System_ExitApp();
	};
	close.group = path.empty();
	settings.rows.push_back(std::move(close));
	sheet_.SetTabs({ std::move(settings), ControlsTab(host, thisGame), AchievementsTab(screens, path, false) });

	sheet_.onScope = nullptr;
	if (!id.empty()) {
		sheet_.onScope = [=](bool thisGame) {
			// What was changed belongs to the scope it was changed in.
			g_Config.Save("SXShelf::Scope");
			if (thisGame) {
				const bool existed = g_Config.HasGameConfig(id);
				if (!existed && !g_Config.CreateGameConfig(id))
					return;
				if (existed ? g_Config.LoadGameConfig(id) : g_Config.SaveGameConfig(id, title) && g_Config.LoadGameConfig(id))
					loadedConfig_ = id;
			} else {
				g_Config.UnloadGameConfig();
				loadedConfig_.clear();
			}
			UI::PlayUISound(UI::UISound::SELECT);
			FillSheet();
		};
	}
}

void ShelfView::CloseSheet() {
	if (!open_)
		return;
	open_ = false;
	g_Config.Save("SXShelf::CloseSheet");
	if (!loadedConfig_.empty()) {
		g_Config.UnloadGameConfig();
		loadedConfig_.clear();
	}
}

void ShelfView::OnNav(Nav nav, bool repeat) {
	if (IntroPlaying()) {
		SkipIntro();
		return;
	}
	if (startedAt_ > 0.0)
		return;
	if (choice_) {
		const std::vector<Option> options = CurrentUmd().path.empty() ? std::vector<Option>() : UmdOptions();
		if (options.empty() || nav == Nav::Back) {
			choice_ = false;
			UI::PlayUISound(UI::UISound::BACK);
		} else if (nav == Nav::Up || nav == Nav::Down) {
			const int next = std::clamp(choiceRow_ + (nav == Nav::Up ? -1 : 1), 0, (int)options.size() - 1);
			if (next != choiceRow_)
				UI::PlayUISound(UI::UISound::SELECT);
			choiceRow_ = next;
		} else if (nav == Nav::Accept && !repeat && choiceRow_ < (int)options.size()) {
			choice_ = false;
			UI::PlayUISound(UI::UISound::CONFIRM);
			options[choiceRow_].click();
		}
		return;
	}
	if (open_) {
		if (nav == Nav::Back && sheet_.Up()) {
			UI::PlayUISound(UI::UISound::BACK);
		} else if (nav == Nav::Back || nav == Nav::Square || nav == Nav::Options) {
			CloseSheet();
			UI::PlayUISound(UI::UISound::BACK);
		} else {
			sheet_.Handle(nav, repeat);
		}
		return;
	}
	const std::vector<Path> &games = Games();
	switch (nav) {
	case Nav::Left: Move(-1); break;
	case Nav::Right: Move(1); break;
	case Nav::L1: Move(-5); break;
	case Nav::R1: Move(5); break;
	case Nav::Accept:
	case Nav::Options:
		UI::PlayUISound(UI::UISound::CONFIRM);
		if (!games.empty() && IsUmd(games[index_])) {
			choice_ = true;
			choiceRow_ = 0;
		} else if (!games.empty()) {
			Start(games[index_]);
		} else if (nav == Nav::Accept && g_search.empty()) {
			screen_->Rescan();
		}
		break;
	case Nav::R3:
		flipHeld_ = !flipHeld_ && !games.empty();
		break;
	case Nav::Square:
		UI::PlayUISound(UI::UISound::CONFIRM);
		OpenSheet();
		break;
	case Nav::Triangle:
		UI::PlayUISound(UI::UISound::CONFIRM);
		screen_->screenManager()->switchScreen(new MainScreen());
		break;
	case Nav::L2:
		UI::PlayUISound(UI::UISound::CONFIRM);
		OpenUpdate();
		break;
	case Nav::R2:
		UI::PlayUISound(UI::UISound::CONFIRM);
		OpenSearch();
		break;
	case Nav::Back:
		if (!g_search.empty()) {
			UI::PlayUISound(UI::UISound::BACK);
			g_search.clear();
			GamesChanged();
		}
		break;
	default:
		break;
	}
}

ShelfScreen::ShelfScreen() : host_(new SheetHost(this, GetRequesterToken())) {
	g_kept = {};
	UmdGameEnded();
	// Only copies of a PS5SXP that was closed: none runs yet.
	static bool cleaned = false;
	if (!cleaned)
		CleanUmdCopies();
	cleaned = true;
	Rescan();
	watcher_ = std::thread([this] {
		SetCurrentThreadName("UmdWatch");
		Watch();
	});
	// One look for an update each time PS5SXP is opened: the L2 hint says when there's one.
	static bool looked = false;
#if PPSSPP_PLATFORM(PS5)
	const bool look = true;
#else
	const bool look = getenv("SX_RELEASE") != nullptr;
#endif
	if (look && !looked)
		CheckForUpdate();
	looked = true;
}

ShelfScreen::~ShelfScreen() {
	cancel_ = true;
	{
		std::lock_guard<std::mutex> guard(watchLock_);
		watchStop_ = true;
	}
	watchWake_.notify_all();
	watcher_.join();
	if (scanner_.joinable())
		scanner_.join();
}

void ShelfScreen::Rescan() {
	if (scanning_)
		return;
	if (scanner_.joinable())
		scanner_.join();
	scanning_ = true;
	scanned_ = false;
	scanner_ = std::thread([this]() {
		SetCurrentThreadName("ShelfScan");
		Scan();
		scanned_ = true;
		scanning_ = false;
	});
}

static bool IsGameFile(const std::string &name) {
	const size_t dot = name.rfind('.');
	if (dot == std::string::npos || dot == 0)
		return false;
	for (const char *extension : { "iso", "cso", "chd", "zso", "pbp", "elf" }) {
		if (strcasecmp(name.c_str() + dot + 1, extension) == 0)
			return true;
	}
	return false;
}

static void ScanFolder(const Path &folder, int depth, const bool *cancel, std::vector<Path> *games) {
	std::vector<File::FileInfo> files;
	if (!File::GetFilesInDir(folder, &files, nullptr, 0, std::string_view(), cancel))
		return;
	// A homebrew's folder is one game, whatever else is in it.
	for (const File::FileInfo &file : files) {
		if (!file.isDirectory && strcasecmp(file.name.c_str(), "EBOOT.PBP") == 0) {
			games->push_back(file.fullName);
			return;
		}
	}
	for (const File::FileInfo &file : files) {
		if (*cancel || games->size() >= 5000)
			return;
		if (file.name.empty() || file.name[0] == '.')
			continue;
		if (!file.isDirectory) {
			if (IsGameFile(file.name))
				games->push_back(file.fullName);
		} else if (depth > 0) {
			ScanFolder(file.fullName, depth - 1, cancel, games);
		}
	}
}

void ShelfScreen::Scan() {
	std::vector<Path> games;
	ScanFolder(g_Config.memStickDirectory / "games", 3, &cancel_, &games);
	ScanFolder(g_Config.memStickDirectory / "PSP/GAME", 1, &cancel_, &games);
	for (const Path &drive : DriveFolders()) {
		std::vector<File::FileInfo> files;
		if (cancel_ || !File::GetFilesInDir(drive, &files))
			continue;
		for (const File::FileInfo &file : files) {
			for (const char *name : { "PSP", "PS5SXP", "games", "ISO", "roms" }) {
				if (file.isDirectory && strcasecmp(file.name.c_str(), name) == 0)
					ScanFolder(file.fullName, 3, &cancel_, &games);
			}
			// At its top only images that are a PSP game's: other consoles' games may be there too.
			if (!file.isDirectory && endsWithNoCase(file.name, ".iso") && file.name[0] != '.' && IsPspImage(file.fullName))
				games.push_back(file.fullName);
		}
	}
	// The browser's folder, when it isn't one of those.
	const Path browsed = g_Config.currentDirectory;
	if (!browsed.empty() && browsed != g_Config.memStickDirectory && browsed.Type() == PathType::NATIVE && browsed.ToString().size() > 1)
		ScanFolder(browsed, 0, &cancel_, &games);

	// The ones played last come first, then by name.
	std::set<std::string> known;
	std::vector<Path> sorted;
	for (const std::string &recent : g_recentFiles.GetRecentFiles()) {
		const auto at = std::find_if(games.begin(), games.end(), [&](const Path &p) { return p.ToString() == recent; });
		if (at != games.end() && known.insert(recent).second)
			sorted.push_back(*at);
	}
	const auto name = [](const Path &p) {
		// Homebrew by its folder.
		return strcasecmp(p.GetFilename().c_str(), "EBOOT.PBP") == 0 ? p.NavigateUp().GetFilename() : p.GetFilename();
	};
	std::sort(games.begin(), games.end(), [&](const Path &a, const Path &b) { return strcasecmp(name(a).c_str(), name(b).c_str()) < 0; });
	for (const Path &game : games) {
		if (known.insert(game.ToString()).second)
			sorted.push_back(game);
	}
	INFO_LOG(Log::System, "Shelf: %d games", (int)sorted.size());
	found_ = std::move(sorted);
}

void ShelfScreen::CreateViews() {
	root_ = new UI::AnchorLayout(new UI::LayoutParams(UI::FILL_PARENT, UI::FILL_PARENT));
	view_ = root_->Add(new ShelfView(this));
	view_->GamesChanged();
	view_->Restore();
	root_->SetDefaultFocusView(view_);
}

void ShelfScreen::Watch() {
	UmdDisc known = CurrentUmd();
	std::unique_lock<std::mutex> lock(watchLock_);
	while (!watchStop_) {
		lock.unlock();
		const UmdDisc found = FindUmd(known);
		lock.lock();
		if (found != known) {
			printf("[umd] %s\n", found.path.empty() ? "gone" : (found.path.ToString() + ", " + std::to_string(found.size) + " bytes").c_str());
			known = found;
			watched_ = found;
			umdChanged_ = true;
		}
		watchWake_.wait_for(lock, std::chrono::seconds(1));
	}
}

void ShelfScreen::MakeList() {
	const Path umd = CurrentUmd().path;
	games_.clear();
	if (!umd.empty())
		games_.push_back(umd);
	for (const Path &path : files_) {
		if (path != umd)
			games_.push_back(path);
	}
	if (view_)
		view_->GamesChanged();
}

void ShelfScreen::update() {
	if (umdChanged_.exchange(false)) {
		UmdDisc disc;
		{
			std::lock_guard<std::mutex> guard(watchLock_);
			disc = watched_;
		}
		const Path before = CurrentUmd().path;
		// Another disc has the same path.
		for (const Path &path : { before, disc.path }) {
			if (!path.empty())
				g_gameInfoCache->Forget(path);
			files_.erase(std::remove(files_.begin(), files_.end(), path), files_.end());
		}
		SetUmd(disc);
		MakeList();
		if (view_ && !disc.path.empty())
			view_->UmdArrived(disc.path);
	}
	// A copy that ended, maybe during a game.
	static int seen = 0;
	const UmdCopy copy = GetUmdCopy();
	if (copy.state != UmdCopy::RUNNING && copy.number != seen && view_) {
		seen = copy.number;
		if (copy.state == UmdCopy::DONE) {
			rescan_ = true;
			view_->Say(copy.title + " is on the PS5 now");
		} else {
			view_->Say(copy.state == UmdCopy::STOPPED ? "Copying stopped" : "Not copied: " + copy.error);
		}
	}
	if (rescan_ && !scanning_ && !scanned_) {
		rescan_ = false;
		Rescan();
	}
	if (scanned_.exchange(false)) {
		files_ = std::move(found_);
		MakeList();
	}
	MainScreen::update();
}

void ShelfScreen::sendMessage(UIMessage message, const char *value) {
	if (message == UIMessage::RECENT_FILES_CHANGED)
		return;  // The order changes when the shelf is next made, not under the user's thumb.
	MainScreen::sendMessage(message, value);
}

void ShelfScreen::dialogFinished(const Screen *dialog, DialogResult result) {
	if (!strcmp(dialog->tag(), "Game") && static_cast<const GameScreen *>(dialog)->GameRemoved()) {
		RecreateViews();
		Rescan();
	} else if (view_) {
		view_->Returned();
	}
}

// The pause menu.

class PauseView : public FullView {
public:
	explicit PauseView(PauseMenu *menu);
	~PauseView();
	void Update() override {
		FullView::Update();
		if (menu_->host->TakeDirty())
			sheet_.Refresh();
	}
	void Draw(UIContext &dc) override;
	void DeviceLost() override { menu_->pictures.Clear(); }

protected:
	void OnNav(Nav nav, bool repeat) override;
	bool WantsBack() const override { return !sheet_.path.empty(); }

private:
	int Slots() const { return std::max(1, g_Config.iSaveStateSlotCount); }
	bool HasSave(int slot) const { return SaveState::HasSaveInSlot(menu_->StatePrefix(), slot); }

	PauseMenu *menu_;
	Sheet sheet_;
	double openedAt_ = 0.0;
	int confirm_ = -1;  // The slot in use that Cross was pressed on once.
};

// The pages open in the menu, for when the view is made again.
static std::vector<Sheet::Page> g_pausePath;

PauseView::~PauseView() {
	menu_->tab = sheet_.tab;
	menu_->row = sheet_.row;
	g_pausePath = sheet_.path;
}

PauseView::PauseView(PauseMenu *menu) : menu_(menu), openedAt_(time_now_d()) {
	ScreenManager *screens = menu->screenManager();
	const Path path = menu->GamePath();
	const std::string id = g_paramSFO.GetDiscID();
	sheet_.title = "Paused";
	sheet_.titleIcon = ImageID("I_PAUSE");

	Sheet::Tab game{ "Game", {} };
	const auto add = [&](const char *icon, const char *title, const char *description, std::function<void()> click) -> Row & {
		Row row;
		row.icon = ImageID(icon);
		row.title = title;
		row.description = description;
		row.click = std::move(click);
		game.rows.push_back(std::move(row));
		return game.rows.back();
	};
	const auto slotText = [this](bool saving) {
		const int slot = g_Config.iCurrentStateSlot;
		const std::string date = HasSave(slot) ? SaveState::GetSlotDateAsString(menu_->StatePrefix(), slot) : "Empty";
		return StringFromFormat("Slot %d  \xC2\xB7  %s", slot + 1, saving && confirm_ == slot ? "Press again to replace" : date.c_str());
	};
	const auto changeSlot = [this](int by) {
		confirm_ = -1;
		g_Config.iCurrentStateSlot = (g_Config.iCurrentStateSlot + by + Slots()) % Slots();
	};
	add("I_PLAY", "Resume game", "Goes on where you stopped.", [=] { menu->Resume(); });
	Row &save = add("I_FILE_SAVE", "Save state", "Saves the game as it is now. Left and right choose the slot. A slot in use asks for a second press.", [this] {
		const int slot = g_Config.iCurrentStateSlot;
		if (HasSave(slot) && confirm_ != slot) {
			confirm_ = slot;
			return;
		}
		menu_->Save(slot);
	});
	save.value = [=] { return slotText(true); };
	save.change = changeSlot;
	save.clickHint = "Save";
	save.enabled = [=] { return menu->StatesAllowed(); };
	Row &load = add("I_FOLDER_OPEN", "Load state", "Goes back to a saved state. What wasn't saved since then is lost.", [this] { menu_->Load(g_Config.iCurrentStateSlot); });
	load.value = [=] { return slotText(false); };
	load.change = changeSlot;
	load.clickHint = "Load";
	load.enabled = [this] { return menu_->StatesAllowed() && HasSave(g_Config.iCurrentStateSlot); };
	Row &fast = add("I_FAST_FORWARD", "Fast forward", "Runs the game as fast as it goes. R2 does it while it's held.", nullptr);
	fast.value = [] { return std::string(PSP_CoreParameter().fastForward ? "On" : "Off"); };
	fast.change = [](int) { PSP_CoreParameter().fastForward = !PSP_CoreParameter().fastForward; };
	add("I_DISPLAY", "Take a screenshot", "Saves a picture of the game in PSP/SCREENSHOT.", [] { TakeUserScreenshot(true); }).group = true;
	add("I_THREE_DOTS", "More", "Changing discs, undoing a save, network and details.", [=] { menu->ShowMore(); });
	add("I_ROTATE_LEFT", "Restart the game", "Starts it from the beginning, as after switching the PSP on.", [=] { ConfirmAndResetGame(screens, [=] { menu->Resume(); }); }).enabled = [=] { return !menu->BootPending(); };
	add("I_HOME_ICON", "Back to the shelf", "Closes the game.", [=] { menu->Exit(); }).enabled = [=] { return !menu->BootPending(); };

	SheetHost *host = menu->host.get();
	host->path = path;
	host->open = [this](Sheet::Page page) { sheet_.Open(std::move(page)); };
	host->thisGame = [] { return false; };
	sheet_.path = std::move(g_pausePath);
	g_pausePath.clear();
	sheet_.tab = menu->tab;
	sheet_.row = menu->row;
	sheet_.SetTabs({ std::move(game), SettingsTab(host, false, true), ControlsTab(host, false), AchievementsTab(screens, path, true) });
	if (!id.empty() && !menu->BootPending()) {
		sheet_.thisGame = g_Config.HasGameConfig(id);
		sheet_.onScope = [=](bool thisGame) {
			// From here on what's changed is for this game. Going back to the settings of all games means deleting its
			// own, which PPSSPP's menu asks about first.
			if (thisGame) {
				if (g_Config.CreateGameConfig(id) && g_Config.SaveGameConfig(id, g_paramSFO.GetValueString("TITLE")))
					g_Config.LoadGameConfig(id);
				sheet_.thisGame = g_Config.HasGameConfig(id);
				UI::PlayUISound(UI::UISound::TOGGLE_ON);
			} else {
				menu->ShowMore();
			}
		};
	}
}

void PauseView::Draw(UIContext &dc) {
	Canvas c(dc);
	const float in = Smooth((float)(time_now_d() - openedAt_) * 6.0f);

	// The game stays in sight on the left. It's darker where there's something to read.
	dc.Flush();
	dc.BeginNoTex();
	const Bounds b = dc.GetBounds();
	const auto shade = [](float alpha) { return colorAlpha(CurrentTheme().bottom, alpha / 255.0f); };
	dc.Draw()->RectVGradient(b.x, b.y, b.x2(), b.y2(), shade(30 * in), shade(30 * in));
	dc.Draw()->RectVGradient(b.x, b.y, b.x2(), b.y + b.h * 0.16f, shade(190 * in), shade(0));
	dc.Draw()->RectVGradient(b.x, b.y + b.h * 0.62f, b.x2(), b.y2(), shade(0), shade(235 * in));
	dc.Flush();
	dc.Begin();

	DrawWordmark(c);
	std::string title = ReplaceAll(g_paramSFO.GetValueString("TITLE"), "\n", " ");
	if (title.empty())
		title = menu_->GamePath().GetFilename();
	c.TextFit(title, 55, 812, 1000, 42, WHITE);
	const std::string id = g_paramSFO.GetDiscID();
	std::string details = id;
	const GameRegion region = DetectGameRegionFromID(id);
	if (region < GameRegion::COUNT)
		details += "  \xC2\xB7  " + std::string(GameRegionToString(region));
	c.Text(details, 55, 860, 22, DIM);
	float x = 55;
	const auto chip = [&](const std::string &text) {
		const float w = c.TextWidth(text, 18) + 24;
		c.Round(x, 886, w, 30, 8, RGBA(255, 255, 255, 40));
		c.Text(text, x + w * 0.5f, 901, 18, WHITE, ALIGN_HCENTER);
		x += w + 10;
	};
	chip(g_Config.iInternalResolution ? StringFromFormat("%dx", g_Config.iInternalResolution) : std::string("Auto resolution"));
	if (sheet_.thisGame)
		chip("Own settings");
	if (g_Config.bEnableCheats)
		chip("Cheats");
	if (Achievements::IsActive()) {
		c.Icon(ImageID("I_WINNER_CUP"), 67, 945, 24, RGBA(250, 204, 90));
		c.TextFit(Achievements::GetGameAchievementSummary(0), 90, 945, 900, 20, DIM);
	}

	const bool slots = sheet_.tab == 0 && menu_->StatesAllowed();
	const float slide = (1.0f - in) * 120.0f;
	sheet_.Draw(c, slide, slots ? 906.0f : 969.0f);
	if (slots) {
		// The slots around the chosen one, with their pictures.
		const int shown = std::min(5, Slots()), current = g_Config.iCurrentStateSlot;
		const int first = std::clamp(current - shown / 2, 0, Slots() - shown);
		for (int i = 0; i < shown; i++) {
			const int slot = first + i;
			const float sx = 1137.0f + slide + i * 144.0f, sy = 866.0f;
			const bool used = HasSave(slot);
			c.Round(sx, sy, 120, 68, 6, RGBA(255, 255, 255, 18));
			Draw::Texture *picture = used && SaveState::HasScreenshotInSlot(menu_->StatePrefix(), slot) ?
				menu_->pictures.Get(dc.GetDrawContext(), SaveState::GenerateSaveSlotPath(menu_->StatePrefix(), slot, SaveState::SCREENSHOT_EXTENSION)) : nullptr;
			if (picture)
				c.Texture(picture, sx + 1, sy + 1, 118, 66, 0, 0, 1, 1, WHITE, WHITE);
			else
				c.Icon(ImageID("I_FILE_SAVE"), sx + 60, sy + 34, 22, used ? DIM : RGBA(255, 255, 255, 60));
			if (slot == current) {
				c.RoundLine(sx - 2, sy - 2, 124, 72, 8, CurrentTheme().accent);
				c.RoundLine(sx - 3, sy - 3, 126, 74, 9, CurrentTheme().accent);
			}
			c.Text(StringFromFormat("%d%s", slot + 1, used ? "" : "  \xC2\xB7  Empty"), sx + 60, sy + 83, 15, slot == current ? WHITE : FAINT, ALIGN_HCENTER);
		}
	}
	DrawHints(c, sheet_.Hints("Resume"));
}

void PauseView::OnNav(Nav nav, bool repeat) {
	if (nav == Nav::Up || nav == Nav::Down)
		confirm_ = -1;
	if (nav == Nav::Back)
		sheet_.Up();
	else
		sheet_.Handle(nav, repeat);
}

PauseMenu::PauseMenu(const Path &gamePath, bool bootPending) : GamePauseScreen(gamePath, bootPending), host(new SheetHost(this, GetRequesterToken())) {
	g_pausePath.clear();
}

PauseMenu::~PauseMenu() {
	g_Config.Save("SXPause");
}

void PauseMenu::CreateViews() {
	root_ = new UI::AnchorLayout(new UI::LayoutParams(UI::FILL_PARENT, UI::FILL_PARENT));
	pictures.Clear();  // One of them may be a new save's.
	PauseView *view = root_->Add(new PauseView(this));
	root_->SetDefaultFocusView(view);
}

bool PauseMenu::StatesAllowed() const {
	return !bootPending_ && !Achievements::HardcoreModeActive() && NetworkAllowSaveState();
}

void PauseMenu::Save(int slot) {
	SaveState::SaveSlot(saveStatePrefix_, slot, &ShowMessageAfterSaveStateAction);
	TriggerFinish(DR_CANCEL);
}

void PauseMenu::Load(int slot) {
	CloseAfterStateLoad([this, slot](SaveState::Callback callback) {
		SaveState::LoadSlot(saveStatePrefix_, slot, callback);
	});
}

void PauseMenu::Resume() {
	FinishNextFrame(DR_BACK);
}

void PauseMenu::Exit() {
	// Before the game's own settings are unloaded with it.
	g_Config.Save("SXPause::Exit");
	UI::EventParams e{};
	OnExit(e);
}

void PauseMenu::ShowMore() {
	screenManager()->push(new GamePauseScreen(gamePath_, bootPending_));
}

}  // namespace SX
