// PS5SXP: the pictures on the games' cases. Each console gets them itself from LaunchBox's Games Database, for the games on its shelf, and keeps
// them. PS5SX2's cover service, made smaller.
//   covers/<ID>.jpg, <ID>_back.jpg, <ID>_spine.jpg, <ID>_disc.png   the player's own, always first (.jpg or .png)
//   covers/cache/                                             the downloads
//   covers/nodownload                                         an empty file with this name turns the downloads off
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "Common/File/Path.h"

namespace Draw { class DrawContext; class Texture; }

namespace SX {

enum CoverFace { COVER_FRONT, COVER_BACK, COVER_SPINE, COVER_DISC, COVER_FACES };

class HttpsClient;
// A new one that's ready, or null. The name is its network memory's.
HttpsClient *MakeHttpsClient(const char *name);

class Covers {
public:
	struct Game {
		std::string id;
		std::string title;
		bool operator==(const Game &other) const { return id == other.id && title == other.title; }
	};
	// What there is of a game so far.
	struct Art {
		Draw::Texture *face[COVER_FACES]{};
		bool none[COVER_FACES]{};  // There won't be one.
		uint32_t color = 0;        // The front's, along the spine. 0 until there's a front.
	};

	Covers();
	~Covers();

	// The games to have pictures for, the most wanted first. Each frame: what isn't wanted any more is freed.
	// With discs the shelf shows UMDs: their pictures, and the fronts of the games that have none.
	void Want(Draw::DrawContext *draw, const std::vector<Game> &games, bool discs);
	const Art *Find(const std::string &id) const;
	void DeviceLost();

private:
	struct Picture {
		int w = 0, h = 0;
		uint8_t *data = nullptr;  // RGBA, malloc's.
		uint32_t color = 0;
		Picture() = default;
		Picture(const Picture &) = delete;
		Picture &operator=(const Picture &) = delete;
		~Picture() { free(data); }
	};
	struct Entry {
		Art art;                                        // The main thread's.
		std::unique_ptr<Picture> loaded[COVER_FACES];  // Waiting to become textures.
		bool looked[COVER_FACES]{};                    // On the disk.
		bool done[COVER_FACES]{};                      // Has one, or there is none.
		double wantedAt = 0.0;
	};
	struct Links { std::string file[COVER_FACES]; };

	void Run();
	void ReadList();
	const Links *LinksOf(const Game &game) const;
	bool Load(const std::string &id, CoverFace face);
	bool Download(const Game &game, CoverFace face, const std::string &url);
	static void FitDisc(const uint32_t *pixels, int w, int h, float *sx, float *sy, float *sw, float *sh);
	std::unique_ptr<Picture> Decode(const std::string &file, CoverFace face) const;
	void Finish(const std::string &id, CoverFace face, std::unique_ptr<Picture> picture);
	static void Free(Entry &entry);

	Path folder_, cache_;
	std::thread thread_;
	std::mutex lock_;
	std::condition_variable wake_;
	bool stop_ = false;
	std::vector<Game> wanted_;
	bool discs_ = false;
	std::map<std::string, Entry> entries_;

	// The thread's.
	std::unordered_map<std::string, Links> links_;
	double retryAt_ = 0.0;
	double retryIn_ = 0.0;
};

}  // namespace SX
