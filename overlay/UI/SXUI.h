// PS5SXP: the drawing and the settings sheet its shelf and pause menu share. The look is PS5SX2's.
// Everything is laid out on a 1920x1080 screen (units below), whatever PPSSPP's own UI scale.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "Common/File/Path.h"
#include "Common/Input/InputState.h"
#include "Common/Render/TextureAtlas.h"
#include "Common/UI/Context.h"
#include "Common/UI/View.h"

class ScreenManager;
namespace Draw { class Texture; }

namespace SX {

constexpr uint32_t RGBA(int r, int g, int b, int a = 255) {
	return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)a << 24);
}
constexpr uint32_t WHITE = RGBA(255, 255, 255);
constexpr uint32_t DIM = RGBA(168, 177, 206);
constexpr uint32_t FAINT = RGBA(112, 121, 150);

// The colors that a theme sets. Its name is PPSSPP's theme, which colors PPSSPP's own screens to match.
struct Theme {
	const char *name, *label;
	uint32_t top, bottom, glow, ribbons[3];  // The backdrop.
	uint32_t light;                          // Behind the chosen case.
	uint32_t accent, focus, panel, line;
};
const Theme &CurrentTheme();

// Draws in 1920x1080 units.
class Canvas {
public:
	explicit Canvas(UIContext &dc) : dc_(dc), u_(dc.GetBounds().h / 1080.0f), left_((dc.GetBounds().w - 1920.0f * dc.GetBounds().h / 1080.0f) * 0.5f) {}

	UIContext &DC() { return dc_; }
	float X(float x) const { return left_ + x * u_; }
	float S(float s) const { return s * u_; }
	Bounds B(float x, float y, float w, float h) const { return Bounds(X(x), S(y), S(w), S(h)); }

	void Rect(float x, float y, float w, float h, uint32_t color);
	void Round(float x, float y, float w, float h, float radius, uint32_t color);
	void RoundLine(float x, float y, float w, float h, float radius, uint32_t color);
	void Glow(float cx, float cy, float rx, float ry, uint32_t color);
	void Icon(ImageID image, float cx, float cy, float size, uint32_t color);
	// Around an outline, for what has the focus.
	void Halo(float x, float y, float w, float h, float size, uint32_t color);
	// x is the left, centre or right edge as align says. y is the middle of the line.
	void Text(std::string_view text, float x, float y, float size, uint32_t color, int align = 0, bool bold = false);
	// Shortened with an ellipsis when it's wider.
	void TextFit(std::string_view text, float x, float y, float width, float size, uint32_t color, int align = 0, bool bold = false);
	// Wrapped. y is the top.
	void TextBox(std::string_view text, float x, float y, float w, float h, float size, uint32_t color, int align = 0);
	float TextWidth(std::string_view text, float size, bool bold = false);
	// The texture is drawn from its (u1, v1) to (u2, v2), with a color at the top and one at the bottom.
	void Texture(Draw::Texture *texture, float x, float y, float w, float h, float u1, float v1, float u2, float v2, uint32_t top, uint32_t bottom);

	// A rectangle of cols by rows cells, with a texture when there's one. color gives a corner's from where it is, 0 to 1 across and down.
	using MeshColor = std::function<uint32_t(float, float)>;
	void Mesh(Draw::Texture *texture, float x, float y, float w, float h, float u1, float v1, float u2, float v2, int cols, int rows, const MeshColor &color);

	// Any surface, cols by rows cells: at gives a corner. z goes along PushPlane's out.
	struct Vertex { float x, y, z, u, v; uint32_t color; };
	void Surface(Draw::Texture *texture, int cols, int rows, const std::function<Vertex(int, int)> &at);

	// Until Pop, what's drawn lies on a plane in space. The three are canvas coordinates times w, and w: at the drawing's (0, 0), and what
	// a step to the right and one down add.
	void PushPlane(const float origin[3], const float right[3], const float down[3], const float *out = nullptr);
	void Pop();

private:
	UIContext &dc_;
	float u_;
	float left_;
};

// The dark blue and its ribbons behind everything. For PPSSPP's own screens too.
void DrawBackdrop(UIContext &dc, float alpha);
// Without the name while the intro brings it.
void DrawWordmark(Canvas &c, bool name = true);

struct Hint {
	std::vector<const char *> buttons;  // "x", "o", "square", "triangle", "leftright", "updown", or a text like "L1"
	std::string text;
};
void DrawHints(Canvas &c, const std::vector<Hint> &hints);

// Pictures from files, kept until Clear.
class Pictures {
public:
	~Pictures() { Clear(); }
	// nullptr when there's no such picture.
	Draw::Texture *Get(Draw::DrawContext *draw, const Path &path);
	void Clear();

private:
	std::map<std::string, Draw::Texture *> textures_;
};

enum class Nav {
	Up, Down, Left, Right,
	Accept, Back, Triangle, Square, Options,
	L1, R1, L2, R2, R3,
};

// One view for a whole screen, that gets the pad as Nav presses, with repeats.
class FullView : public UI::View {
public:
	FullView() : UI::View(new UI::LayoutParams(UI::FILL_PARENT, UI::FILL_PARENT)) {}

	bool Key(const KeyInput &key) override;
	void Axis(const AxisInput &axis) override;
	void Update() override;

protected:
	// Called from Update.
	virtual void OnNav(Nav nav, bool repeat) = 0;
	// Whether Back does something here. If not it goes on to the screen, which may close.
	virtual bool WantsBack() const = 0;
	// The right stick, -1 to 1 across.
	float StickX() const { return stickX_; }

private:
	std::mutex lock_;
	std::vector<Nav> pressed_;
	int held_ = -1;
	double heldAt_ = 0.0;
	double nextRepeat_ = 0.0;
	std::atomic<float> stickX_{ 0.0f };
	bool l2_ = false;
	bool r2_ = false;
};

struct Row {
	ImageID icon = ImageID::invalid();
	std::string title;
	std::string description;
	std::function<std::string()> value;     // Shown on the right.
	std::function<void(int)> change;        // Left (-1) and right (+1). Cross as well when there's no click.
	std::function<void()> click;
	const char *clickHint = "Select";       // What Cross does, at the bottom of the screen.
	std::function<void()> reset;            // Triangle. Back to its default, or for one game to what all games have.
	std::function<std::string()> describe;  // Instead of the description, when that changes.
	std::function<bool()> enabled;
	std::function<void()> why;              // Says why it isn't enabled.
	bool fast = false;                      // Goes in bigger steps while left or right is held.
	bool group = false;                     // Starts a new group,
	std::string header;                     // with this name over it.
	// A category: half as wide, with a colored icon and a line under the title.
	bool tile = false;
	uint32_t color = 0;
	std::string note;
};

// The panel on the right: tabs of rows.
class Sheet {
public:
	struct Tab {
		std::string title;
		std::vector<Row> rows;
	};

	// A page over the first tab's rows.
	struct Page {
		std::string title, note;
		ImageID icon = ImageID::invalid();
		uint32_t color = 0;
		std::function<std::vector<Row>()> build;
		int from = 0;  // The row it was opened from.
	};

	std::string title;
	ImageID titleIcon = ImageID::invalid();
	std::vector<Tab> tabs;
	std::vector<Page> path;  // The open pages, the top one last.
	// "This game" and "All games": who the settings are for. No pills without onScope.
	bool thisGame = false;
	std::function<void(bool)> onScope;

	int tab = 0;
	int row = 0;

	// x is an offset, for sliding in. bottom is where the rows and the description end.
	void Draw(Canvas &c, float x, float bottom = 969.0f);
	// Whether it was for the sheet.
	bool Handle(Nav nav, bool repeat);
	const Row *Focused() const;
	void SetTabs(std::vector<Tab> newTabs);
	void Open(Page page);
	// Back from a page. False when there was none.
	bool Up();
	// Makes the page's rows again.
	void Refresh();
	const std::vector<Row> &Rows() const { return path.empty() ? tabs[tab].rows : pageRows_; }
	// The pause menu's own tab isn't about settings, and achievements are the account's.
	bool HasScope() const { return onScope && (tabs.size() <= 3 || tab == 1 || tab == 2); }
	// The buttons PS5SX2's sheet shows, with what circle does.
	std::vector<Hint> Hints(const char *circle) const;

private:
	void MoveRow(int by);
	void SetTab(int newTab);
	void Retire(std::vector<Row> &&rows);
	std::vector<Row> pageRows_;
	std::vector<std::vector<Row>> retired_;  // A dialog may still be on its way back to the last ones.
	float scroll_ = 0.0f;
	double pageAt_ = 0.0;
};

// The settings most people change, with a way to all of PPSSPP's. forGame can be empty.
// One setting back to its default, or for one game to what all games have.
void ResetSetting(void *setting);
std::vector<Row> PictureRows();
Row ThemeRow();
Row ShelfRow();
Row LogsRow();
Row UpdateRow();

class SheetHost;
Sheet::Tab SettingsTab(SheetHost *host, bool thisGame, bool inGame);
Sheet::Tab ControlsTab(SheetHost *host, bool thisGame);
Sheet::Tab AchievementsTab(ScreenManager *screens, const Path &gamePath, bool inGame);

std::string ClockText();
// 0 to 1, slow at both ends.
float Smooth(float t);

}  // namespace SX
