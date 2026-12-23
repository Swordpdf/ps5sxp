// PS5SXP: PPSSPP's settings as pages of the shelf's sheet, by category. They're made from the lists that PPSSPP's own settings
// screens are made from (SettingsPage), so what PPSSPP adds shows up here too.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "Common/File/Path.h"
#include "UI/SXUI.h"
#include "UI/Settings/MainSettingsPages.h"
#include "UI/SettingsPage.h"

class UIScreen;

namespace SX {

// What the settings' handlers need from the screen they're on. Lives as long as the screen, as dialogs keep a pointer to it.
class SheetHost : public SettingsPageHost {
public:
	SheetHost(UIScreen *screen, int token);

	ScreenManager *PageScreenManager() override;
	int PageRequesterToken() override;
	void RecreatePageViews() override { dirty_ = true; }
	const Path &PageGamePath() const override { return path; }
	void RestartOrDo(std::function<void()> otherwise) override;

	// Whether the rows have to be made again.
	bool TakeDirty() { const bool was = dirty_; dirty_ = false; return was; }

	Path path;
	SystemPageState state;
	std::function<void(Sheet::Page)> open;  // The view's: opens a page of its sheet.
	std::function<bool()> thisGame;         // The view's: whether the settings are one game's.

private:
	UIScreen *screen_;
	int token_;  // The screen's, for the dialogs' results.
	bool dirty_ = false;
};

// The categories, as tiles. For one game only the ones with settings a game can have of its own.
std::vector<Row> CategoryTiles(SheetHost *host, bool thisGame, bool inGame);
// PPSSPP's settings for the controls, after the sheet's own.
std::vector<Row> ControlRows(SheetHost *host, bool thisGame);

}  // namespace SX
