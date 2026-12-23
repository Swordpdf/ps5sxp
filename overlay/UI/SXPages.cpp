// PS5SXP: PPSSPP's settings as pages of the shelf's sheet. See SXPages.h.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <memory>

#include "Common/Data/Text/I18n.h"
#include "Common/StringUtils.h"
#include "Common/System/OSD.h"
#include "Common/UI/PopupScreens.h"
#include "Common/UI/ScreenManager.h"
#include "Common/UI/UIScreen.h"
#include "Common/UI/View.h"
#include "Common/UI/ViewGroup.h"
#include "Core/Config.h"
#include "Core/ConfigSettings.h"
#include "UI/CwCheatScreen.h"
#include "UI/SXPages.h"
#include "UI/SXUpdate.h"

namespace SX {

SheetHost::SheetHost(UIScreen *screen, int token) : screen_(screen), token_(token) {
	ReadSystemPageState(&state);
}

ScreenManager *SheetHost::PageScreenManager() {
	return screen_->screenManager();
}

int SheetHost::PageRequesterToken() {
	return token_;
}

void SheetHost::RestartOrDo(std::function<void()>) {
	g_OSD.Show(OSDType::MESSAGE_INFO, "Changes the next time PS5SXP starts.", 4.0f, "sxrestart");
}

namespace {

enum Category { PICTURE, TEXTURES, SPEED, SOUND, SAVES, CONSOLE, NETWORK, APP, CATEGORIES, CONTROLS = CATEGORIES, NOWHERE };

const struct { const char *name, *note, *icon; uint32_t color; } CATEGORY_INFO[CATEGORIES] = {
	{ "Picture", "Resolution, screen, camera, overlay", "I_DISPLAY", RGBA(163, 133, 255) },
	{ "Textures", "Upscaling, filters, texture packs", "I_GRID", RGBA(66, 204, 189) },
	{ "Speed", "Clock, frame rate, speed hacks", "I_FAST_FORWARD", RGBA(255, 168, 71) },
	{ "Sound", "Volume, playback, menu sounds", "I_SPEAKER_MAX", RGBA(250, 128, 173) },
	{ "Saves and cheats", "Save states, rewind, savedata", "I_FILE_SAVE", RGBA(97, 168, 255) },
	{ "PSP console", "Language, model, name, storage", "I_PSP", RGBA(107, 214, 122) },
	{ "Network", "Multiplayer, chat, servers", "I_WIFI", RGBA(90, 200, 245) },
	{ "PS5SXP", "Updates, theme, language, tools", "I_GEAR", RGBA(250, 204, 87) },
};

enum Source { GRAPHICS, SYSTEM, AUDIO, CONTROL, GENERAL, NETWORKING, TOOLS, SOURCES };

bool Is(const SettingText &text, const char *key) {
	return text.key && !strcmp(text.key, key);
}

bool IsAny(const SettingText &text, std::initializer_list<const char *> keys) {
	return std::any_of(keys.begin(), keys.end(), [&](const char *key) { return Is(text, key); });
}

Category CategoryOf(Source source, const SettingText &header, const SettingItem &item) {
	switch (source) {
	case GRAPHICS:
		if (item.ptr == &g_Config.bReplaceTextures || IsAny(header, { "Texture upscaling", "Texture Filtering" }))
			return TEXTURES;
		if (item.ptr == &g_Config.iBloomHack || Is(item.text, "Speed Hacks") || IsAny(header, { "Frame Rate Control", "Latency" }))
			return SPEED;
		return PICTURE;
	case SYSTEM:
		return Is(header, "Emulation") ? SPEED : IsAny(header, { "Cheats", "Save states" }) ? SAVES : CONSOLE;
	case AUDIO:
		return SOUND;
	case CONTROL:
		return IsAny(item.text, { "Control mapping", "Calibrate analog stick" }) ? NOWHERE : CONTROLS;
	case GENERAL:
		return item.ptr == &g_Config.iRewindSnapshotInterval ? SAVES : Is(header, "Camera") ? CONSOLE : APP;
	case NETWORKING:
		return NETWORK;
	case TOOLS:
		return Is(item.text, "Savedata Manager") ? SAVES : APP;
	default:
		return NOWHERE;
	}
}

// What a PS5 has no use for, and what's elsewhere in the sheet.
bool Useless(const SettingItem &item) {
	static const void *const settings[] = {
		&g_Config.iGPUBackend, &g_Config.bFullScreen, &g_Config.bFullScreenMulti, &g_Config.bAllowFullScreenExclusive,
		&g_Config.bPauseOnLostFocus, &g_Config.bMuteOnLostFocus, &g_Config.bCheckForNewVersion, &g_Config.bSystemControls,
		&g_Config.sAudioDevice, &g_Config.iSDLAudioBufferSize, &g_Config.bAutoSwitchAudioDevice, &g_Config.bDiscordRichPresence,
	};
	if (item.type == SettingType::Description || !item.visible)
		return true;
	if (item.ptr && std::find(std::begin(settings), std::end(settings), item.ptr) != std::end(settings))
		return true;
	return IsAny(item.text, { "Theme", "RetroAchievements", "Quick start guide for multiplayer", "Open PPSSPP Multiplayer Wiki Page",
		"Show FPS Counter", "Show Speed", "Show Memory Stick folder", "Enable Compatibility Server Reports" });
}

// Links whose page is short enough to be a group of the page they're on.
bool Unfolds(const SettingItem &item) {
	return item.type == SettingType::Link && IsAny(item.text, { "Speed Hacks", "PSP system settings", "Chat", "User interface" });
}

bool ForOneGame(const SettingItem &item) {
	if (item.ptr) {
		const ConfigSettingRef *ref = Config::FindSetting(item.ptr);
		return ref && ref->setting->PerGame();
	}
	return IsAny(item.text, { "Display layout & effects", "GPU texture upscaler (fast)", "Stereo rendering", "Speed Hacks", "PSP system settings",
		"Show FPS Counter", "Show Speed" });
}

// PPSSPP says little about most of its settings.
const char *About(const void *setting) {
	static const struct { const void *setting; const char *text; } texts[] = {
		{ &g_Config.iInternalResolution, "What the game is drawn at. 4x is about 1080p, 8x about 4K and 12x about 6K, which is heavy. Auto fits the screen." },
		{ &g_Config.bSoftwareRendering, "Draws with the CPU: very exact and very slow. For games that look wrong otherwise." },
		{ &g_Config.iMultiSampleLevel, "Smooths the edges of 3D objects. Costs more at high resolutions." },
		{ &g_Config.bVSync, "Shows only whole frames. Off can tear, with a little less delay." },
		{ &g_Config.bLowLatencyPresent, "Always shows the newest frame, for less delay." },
		{ &g_Config.bReplaceTextures, "Uses the texture packs in PSP/TEXTURES." },
		{ &g_Config.iTexScalingLevel, "Redraws the game's textures at a higher resolution. Works the CPU hard while a game loads new ones." },
		{ &g_Config.iTexScalingType, "How textures are redrawn when upscaling is on." },
		{ &g_Config.iAnisotropyLevel, "Keeps the ground sharp into the distance. Costs next to nothing here." },
		{ &g_Config.iTexFiltering, "Auto does what the game asks for." },
		{ &g_Config.iAltSpeedPercent1, "The speed that the alternative speed button switches to." },
		{ &g_Config.iAltSpeedPercent2, "The speed that the second alternative speed button switches to." },
		{ &g_Config.iFrameSkip, "Leaves out frames so that a slow game keeps its speed." },
		{ &g_Config.bAutoFrameSkip, "Leaves out frames only when the game falls behind." },
		{ &g_Config.iInflightFrames, "How many frames may wait for the screen. Fewer means less delay." },
		{ &g_Config.b3DCameraHacks, "Turns on the camera changes below, for 3D games." },
		{ &g_Config.iLockedCPUSpeed, "Runs the PSP's processor faster than the game asks for. Smooths out games that slowed down on a real PSP. Can break others." },
		{ &g_Config.bEnableSound, "The sound of games." },
		{ &g_Config.bUISound, "The sounds of the menus." },
		{ &g_Config.iGamePreviewVolume, "The music a game plays while it's chosen on the shelf." },
		{ &g_Config.bEnableCheats, "Uses the game's file in PSP/Cheats. Choose which ones in the game's menu." },
		{ &g_Config.bEnablePlugins, "Loads the plugins in PSP/PLUGINS." },
		{ &g_Config.iSaveStateSlotCount, "How many save states each game can have." },
		{ &g_Config.iAutoLoadSaveState, "Which save state is loaded when a game starts." },
		{ &g_Config.iRewindSnapshotInterval, "How often a point to rewind to is kept. Uses memory." },
		{ &g_Config.iLanguage, "The language that games see." },
		{ &g_Config.iPSPModel, "The PSP that games see. The later ones have more memory." },
		{ &g_Config.iButtonPreference, "Which button confirms in the PSP's own dialogs." },
		{ &g_Config.fAnalogTriggerThreshold, "How far a trigger moves before it counts as pressed." },
		{ &g_Config.fAnalogStickThreshold, "How far the stick moves before it counts as a pressed direction." },
		{ &g_Config.iRapidFireInterval, "The time between two presses with the rapid-fire button." },
	};
	for (const auto &entry : texts) {
		if (entry.setting == setting)
			return entry.text;
	}
	return "";
}

// A page with its views, which are never shown: they hold what PPSSPP does with a setting that isn't in its description, and
// open its dialogs. The rows keep it alive.
struct Made {
	Made(I18NCat category, SheetHost *host) : page(category, host), root(ORIENT_VERTICAL) {}
	void MakeViews(SheetHost *host) { CreateSettingViews(page, &root, host->PageScreenManager(), &views); }

	SettingsPage page;
	UI::LinearLayout root;
	std::vector<UI::View *> views;
};

std::shared_ptr<Made> Make(Source source, SheetHost *host) {
	static const I18NCat categories[SOURCES] = { I18NCat::GRAPHICS, I18NCat::SYSTEM, I18NCat::AUDIO, I18NCat::CONTROLS, I18NCat::SYSTEM,
		I18NCat::NETWORKING, I18NCat::MAINSETTINGS };
	std::shared_ptr<Made> made = std::make_shared<Made>(categories[source], host);
	SettingsPage *page = &made->page;
	switch (source) {
	case GRAPHICS: BuildGraphicsSettings(page); break;
	case SYSTEM: BuildSystemSettings(page, &host->state); break;
	case AUDIO: BuildAudioSettings(page); break;
	case CONTROL: BuildControlsSettings(page); break;
	case GENERAL: BuildGeneralSettings(page, &host->state); break;
	case NETWORKING: BuildNetworkingSettings(page); break;
	case TOOLS: BuildToolsSettings(page); break;
	default: break;
	}
	return made;
}

void Notify(const SettingItem &item, UI::View *view) {
	if (item.configOnChanged)
		item.configOnChanged();
	if (item.onChange) {
		UI::EventParams e{};
		e.v = view;
		item.onChange(e);
	}
}

std::string ChoiceText(const char *text, I18NCat category) {
	const bool words = std::any_of(text, text + strlen(text), [](unsigned char c) { return isalpha(c); }) && !isdigit((unsigned char)text[0]);
	return words ? std::string(T(category, text)) : std::string(text);
}

// The rows of one view that has no value of ours: a button, a text or a line of buttons.
void ViewRows(std::vector<Row> &rows, const std::shared_ptr<Made> &made, UI::View *view, Row row, bool first) {
	if (UI::Clickable *button = dynamic_cast<UI::Clickable *>(view)) {
		if (!first)
			row.title = view->DescribeText();
		if (row.title.empty())
			row.title = "Edit";
		row.enabled = [made, view] { return view->IsEnabled(); };
		row.why = [made, view] { ShowWhyViewDisabled(view); };
		if (UI::CheckBox *box = dynamic_cast<UI::CheckBox *>(view)) {
			row.value = [made, box] { return std::string(box->Toggled() ? "On" : "Off"); };
			row.change = [made, box](int) { box->PerformClick(); };
		} else {
			if (UI::AbstractChoiceWithValueDisplay *value = dynamic_cast<UI::AbstractChoiceWithValueDisplay *>(view))
				row.value = [made, value] { return value->CurrentValue(); };
			row.click = [made, button] { button->PerformClick(); };
		}
		rows.push_back(std::move(row));
	} else if (UI::ViewGroup *group = dynamic_cast<UI::ViewGroup *>(view)) {
		for (int i = 0; i < group->GetNumSubviews(); i++) {
			ViewRows(rows, made, group->GetViewByIndex(i), row, first && i == 0);
			row.group = false;
			row.header.clear();
		}
	} else {
		rows.push_back(std::move(row));  // Something to read.
	}
}

void ItemRows(std::vector<Row> &rows, SheetHost *host, const std::shared_ptr<Made> &made, size_t index, bool thisGame, bool group, const std::string &header) {
	const SettingItem &item = made->page.Items()[index];
	UI::View *view = made->views[index];
	const I18NCat category = made->page.DefaultCat();
	Row row;
	row.title = item.searchLabel.empty() ? std::string(item.text.Translate(category)) : item.searchLabel;
	row.group = group;
	row.header = header;
	row.description = item.hint.empty() ? About(item.ptr) : std::string(item.hint.Translate(category));
	if (view) {
		row.enabled = [made, view] { return view->IsEnabled(); };
		row.why = [made, view] { ShowWhyViewDisabled(view); };
	}
	void *setting = item.ptr;
	if (setting && Config::FindSetting(setting)) {
		row.reset = [made, &item, view, setting] {
			ResetSetting(setting);
			Notify(item, view);
		};
	}

	switch (item.type) {
	case SettingType::IntChoice: {
		int *value = (int *)setting;
		const I18NCat texts = item.text.hasCat ? item.text.cat : category;
		row.value = [made, &item, value, texts] {
			const int at = *value - item.minVal;
			return at >= 0 && at < item.numChoices ? ChoiceText(item.choices[at], texts) : StringFromFormat("%d", *value);
		};
		row.change = [made, &item, view, value](int by) {
			const UI::PopupMultiChoice *choice = dynamic_cast<UI::PopupMultiChoice *>(view);
			int at = std::clamp(*value - item.minVal, 0, item.numChoices - 1);
			for (int tries = 0; tries < item.numChoices; tries++) {
				at = (at + (by < 0 ? -1 : 1) + item.numChoices) % item.numChoices;
				if (!choice || !choice->IsChoiceHidden(at))
					break;
			}
			*value = at + item.minVal;
			Notify(item, view);
		};
		break;
	}
	case SettingType::StringChoice: {
		std::string *value = (std::string *)setting;
		const auto at = [&item, value] {
			const std::vector<std::string> &values = item.choiceValues.empty() ? item.choiceNames : item.choiceValues;
			const auto found = std::find(values.begin(), values.end(), *value);
			return found == values.end() ? 0 : (int)(found - values.begin());
		};
		row.value = [made, &item, at] { return item.choiceNames.empty() ? std::string() : item.choiceNames[at()]; };
		row.change = [made, &item, view, value, at](int by) {
			const std::vector<std::string> &values = item.choiceValues.empty() ? item.choiceNames : item.choiceValues;
			if (values.empty())
				return;
			*value = values[(at() + (by < 0 ? -1 : 1) + values.size()) % values.size()];
			Notify(item, view);
		};
		break;
	}
	case SettingType::IntSlider: {
		int *value = (int *)setting;
		row.fast = (item.maxValue - item.minValue) / std::max(1, item.step) > 40;
		row.change = [made, &item, view, value](int by) {
			if (item.restrictTo) {
				int at = 0;
				while (at + 1 < (int)item.restrictCount && item.restrictTo[at] < *value)
					at++;
				*value = item.restrictTo[std::clamp(at + (by < 0 ? -1 : 1), 0, (int)item.restrictCount - 1)];
			} else {
				*value = std::clamp(*value + by * item.step, item.minValue, item.maxValue);
			}
			Notify(item, view);
		};
		break;
	}
	case SettingType::FloatSlider: {
		float *value = (float *)setting;
		const float step = item.fStep > 0.0f ? item.fStep : (item.fMaxValue - item.fMinValue) / 100.0f;
		row.fast = (item.fMaxValue - item.fMinValue) / step > 40.0f;
		row.change = [made, &item, view, value, step](int by) {
			*value = std::clamp(roundf((*value + by * step) / step) * step, item.fMinValue, item.fMaxValue);
			Notify(item, view);
		};
		break;
	}
	case SettingType::Info: {
		const std::string text = item.rightText;
		row.value = [text] { return text; };
		break;
	}
	case SettingType::Link: {
		Sheet::Page page;
		page.title = row.title;
		page.icon = ImageID("I_GEAR");
		page.color = CATEGORY_INFO[APP].color;
		const std::function<void(SettingsPage *)> build = item.linkBuild;
		const I18NCat texts = item.linkCat;
		page.build = [host, build, texts, thisGame] {
			std::vector<Row> made_rows;
			std::shared_ptr<Made> linked = std::make_shared<Made>(texts, host);
			build(&linked->page);
			linked->MakeViews(host);
			bool starts = true;
			std::string name;
			for (size_t i = 0; i < linked->page.Items().size(); i++) {
				const SettingItem &inner = linked->page.Items()[i];
				if (inner.type == SettingType::Header) {
					starts = true;
					name = inner.text.Translate(texts);
				} else if (!Useless(inner)) {
					ItemRows(made_rows, host, linked, i, thisGame, starts, name);
					starts = false;
					name.clear();
				}
			}
			return made_rows;
		};
		row.click = [host, page] {
			if (host->open)
				host->open(page);
		};
		rows.push_back(std::move(row));
		return;
	}
	default:  // Bool, Choice, Custom
		if (view)
			ViewRows(rows, made, view, std::move(row), true);
		return;
	}
	if (item.type == SettingType::IntSlider || item.type == SettingType::FloatSlider) {
		if (UI::AbstractChoiceWithValueDisplay *shown = dynamic_cast<UI::AbstractChoiceWithValueDisplay *>(view))
			row.value = [made, shown] { return shown->CurrentValue(); };
	}
	rows.push_back(std::move(row));
}

// What a page has for a category. Without rows it only says whether there's anything.
bool AddRows(std::vector<Row> *rows, SheetHost *host, const std::shared_ptr<Made> &made, const std::function<bool(const SettingText &, const SettingItem &)> &wanted, bool thisGame, std::string header, bool unfolded) {
	const I18NCat category = made->page.DefaultCat();
	SettingText group;
	bool starts = true, any = false;
	for (size_t i = 0; i < made->page.Items().size(); i++) {
		const SettingItem &item = made->page.Items()[i];
		if (item.type == SettingType::Header) {
			group = item.text;
			if (!item.text.empty() || !unfolded || any)
				header = item.text.Translate(category);
			starts = true;
			continue;
		}
		if (Useless(item) || (unfolded && item.restoresDefaults) || !wanted(group, item) || (thisGame && !ForOneGame(item)))
			continue;
		if (Unfolds(item)) {
			std::shared_ptr<Made> inner = std::make_shared<Made>(item.linkCat, host);
			item.linkBuild(&inner->page);
			if (rows)
				inner->MakeViews(host);
			any |= AddRows(rows, host, inner, [](const SettingText &, const SettingItem &) { return true; }, thisGame, std::string(item.text.Translate(category)), true);
			starts = true;
			header.clear();
			continue;
		}
		any = true;
		if (!rows)
			return true;
		ItemRows(*rows, host, made, i, thisGame, starts, header);
		starts = false;
		header.clear();
	}
	return any;
}

std::vector<Row> CategoryRows(SheetHost *host, int category, bool thisGame, bool inGame) {
	std::vector<Row> rows;
	if (category == PICTURE)
		rows = PictureRows();
	if (category == APP && !thisGame) {
		if (!inGame)
			rows.push_back(UpdateRow());
		rows.push_back(ThemeRow());
		if (!inGame)
			rows.push_back(ShelfRow());
		rows.push_back(LogsRow());
	}
	if (category == SAVES && inGame) {
		Row cheats;
		cheats.title = "Choose cheats";
		cheats.description = "Turns single cheats on and off.";
		cheats.click = [host] { host->PageScreenManager()->push(new CwCheatScreen(host->path)); };
		cheats.enabled = [] { return g_Config.bEnableCheats; };
		rows.push_back(std::move(cheats));
	}
	for (int source = 0; source < SOURCES; source++) {
		std::shared_ptr<Made> made = Make((Source)source, host);
		const auto wanted = [=](const SettingText &header, const SettingItem &item) { return CategoryOf((Source)source, header, item) == category; };
		if (!AddRows(nullptr, host, made, wanted, thisGame, "", false))
			continue;
		made->MakeViews(host);
		AddRows(&rows, host, made, wanted, thisGame, "", false);
	}
	if (category == APP && !thisGame) {
		Row about;
		about.title = "About PS5SXP";
		about.value = [] { return std::string(PS5SXP_VERSION); };
		about.description = "By swordpdf. Free software under the GNU GPL, without any warranty. The licenses are in PS5SXP's folder, the credits on GitHub.";
		about.group = true;
		rows.push_back(std::move(about));
	}
	return rows;
}

}  // namespace

std::vector<Row> CategoryTiles(SheetHost *host, bool thisGame, bool inGame) {
	bool has[CATEGORIES]{};
	for (int source = 0; source < SOURCES; source++) {
		std::shared_ptr<Made> made = Make((Source)source, host);
		for (int category = 0; category < CATEGORIES; category++) {
			has[category] = has[category] || AddRows(nullptr, host, made, [=](const SettingText &header, const SettingItem &item) {
				return CategoryOf((Source)source, header, item) == category;
			}, thisGame, "", false);
		}
	}
	std::vector<Row> tiles;
	for (int category = 0; category < CATEGORIES; category++) {
		if (!has[category])
			continue;
		const auto &info = CATEGORY_INFO[category];
		Row tile;
		tile.tile = true;
		tile.icon = ImageID(info.icon);
		tile.color = info.color;
		tile.title = info.name;
		tile.note = info.note;
		Sheet::Page page;
		page.title = info.name;
		page.note = info.note;
		page.icon = tile.icon;
		page.color = info.color;
		page.build = [=] { return CategoryRows(host, category, host->thisGame ? host->thisGame() : thisGame, inGame); };
		tile.click = [host, page] {
			if (host->open)
				host->open(page);
		};
		tiles.push_back(std::move(tile));
	}
	return tiles;
}

std::vector<Row> ControlRows(SheetHost *host, bool thisGame) {
	std::vector<Row> rows;
	std::shared_ptr<Made> made = Make(CONTROL, host);
	made->MakeViews(host);
	AddRows(&rows, host, made, [](const SettingText &header, const SettingItem &item) { return CategoryOf(CONTROL, header, item) == CONTROLS; }, thisGame, "", false);
	return rows;
}

}  // namespace SX
