// PS5SXP: the shelf (instead of PPSSPP's main screen) and the pause menu.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "UI/MainScreen.h"
#include "UI/PauseScreen.h"
#include "UI/SXUI.h"

namespace SX {

class ShelfView;
class PauseView;
class SheetHost;

// PPSSPP's own main screen stays as the file browser: Triangle opens it.
class ShelfScreen : public MainScreen {
public:
	ShelfScreen();
	~ShelfScreen();

	const char *tag() const override { return "Shelf"; }

	const std::vector<Path> &Games() const { return games_; }
	bool Scanning() const { return scanning_; }
	void Rescan();
	SheetHost *Host() { return host_.get(); }
	using MainScreen::GetRequesterToken;

protected:
	void CreateViews() override;
	void DrawBackground(UIContext &dc) override {}
	void update() override;
	void sendMessage(UIMessage message, const char *value) override;
	void dialogFinished(const Screen *dialog, DialogResult result) override;
	bool key(const KeyInput &key) override { return UIBaseScreen::key(key); }

private:
	void Scan();

	std::unique_ptr<SheetHost> host_;
	ShelfView *view_ = nullptr;
	std::vector<Path> games_;

	std::thread scanner_;
	std::atomic<bool> scanning_{ false };
	std::atomic<bool> scanned_{ false };
	bool cancel_ = false;
	std::vector<Path> found_;  // The scanner's until scanned_.
};

class PauseMenu : public GamePauseScreen {
public:
	PauseMenu(const Path &gamePath, bool bootPending);
	~PauseMenu();

	// For the view.
	const Path &GamePath() const { return gamePath_; }
	const std::string &StatePrefix() const { return saveStatePrefix_; }
	bool BootPending() const { return bootPending_; }
	bool StatesAllowed() const;
	void Save(int slot);
	void Load(int slot);
	void Resume();
	void Exit();
	void ShowMore();

	Pictures pictures;
	std::unique_ptr<SheetHost> host;
	int tab = 0;
	int row = 0;

protected:
	void CreateViews() override;
};

}  // namespace SX
