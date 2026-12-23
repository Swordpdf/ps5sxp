// PS5SXP: the pictures on the games' cases (SXCovers.h).
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include "ppsspp_config.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "Common/File/FileUtil.h"
#include "Common/File/VFS/VFS.h"
#include "Common/GPU/thin3d.h"
#include "Common/Render/ManagedTexture.h"
#include "Common/StringUtils.h"
#include "Common/Thread/ThreadUtil.h"
#include "Common/TimeUtil.h"
#include "Core/Config.h"
#include "UI/SXCovers.h"
#include "ps5/https/SXHttps.h"

#if !PPSSPP_PLATFORM(PS5)
#include <netdb.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#else
extern "C" {
int sceNetInit(void);
int sceNetPoolCreate(const char *name, int size, int flags);
int sceNetCtlInit(void);
int sceNetCtlGetState(int *state);
}
#endif

namespace SX {

static const char *const SUFFIX[COVER_FACES] = { "", "_back", "_spine", "_disc" };
// Width to height of the case's faces, as in SXScreens.cpp.
static constexpr float SHAPE[COVER_FACES] = { 350.0f / 590.0f, 350.0f / 590.0f, 48.0f / 590.0f, 1.0f };
static constexpr int MAX_HEIGHT = 1200;  // A case's height on a 4K screen.
static constexpr int DISC_SIZE = 1000;
// A UMD's plastic, where a picture of one has nothing.
static constexpr uint8_t SHELL[3] = { 226, 229, 236 };
static constexpr size_t MAX_FILE = 32 << 20;
static constexpr int64_t MISSING_FOR = 14 * 24 * 3600;

static void Say(const std::string &line) {
	printf("[covers] %s\n", line.c_str());
}

#if !PPSSPP_PLATFORM(PS5)
static HttpsPlatform MakePlatform(const char *name) {
	HttpsPlatform p;
	p.connect = [](const std::string &host, uint16_t port, int, int ioTimeout, std::string &error) {
		addrinfo hints{}, *list = nullptr;
		hints.ai_socktype = SOCK_STREAM;
		if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &list) != 0) {
			error = "can't find " + host;
			return -1;
		}
		int fd = -1;
		for (addrinfo *a = list; a && fd < 0; a = a->ai_next) {
			fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
			const timeval tv{ ioTimeout / 1000, 0 };
			setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
			setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
			if (connect(fd, a->ai_addr, a->ai_addrlen) != 0) {
				close(fd);
				fd = -1;
			}
		}
		freeaddrinfo(list);
		if (fd < 0)
			error = "no connection to " + host;
		return fd;
	};
	p.random = [](void *buf, size_t len) { return getrandom(buf, len, 0) == (ssize_t)len; };
	p.log = Say;
	return p;
}
static bool Online() { return true; }
#else
static HttpsPlatform MakePlatform(const char *name) {
	sceNetInit();  // Fails when it's up already.
	return MakeConsoleHttpsPlatform(sceNetPoolCreate(name, 64 * 1024, 0), Say);
}
static bool Online() {
	static const int init = sceNetCtlInit();
	int state[4] = { -1 };
	const int rc = sceNetCtlGetState(state);
	(void)init;
	return rc != 0 || state[0] < 0 || state[0] == 3;  // 3: has an address
}
#endif

HttpsClient *MakeHttpsClient(const char *name) {
	HttpsClient *made = new HttpsClient(MakePlatform(name));
	std::string error;
	if (made->Init(error))
		return made;
	Say("no https: " + error);
	delete made;
	return nullptr;
}

// Kept: reading the root certificates takes a moment. Only one shelf is there at a time.
static HttpsClient *Client() {
	static HttpsClient *client = MakeHttpsClient("ps5sxp-covers");
	return client;
}
static std::mutex g_getLock;
static bool g_getting = false;

// As squash() in tools/make_covers_index.py.
static std::string Squash(std::string_view title) {
	// U+00C0 to U+00FF without their accents.
	static const char latin[] = "aaaaaa ceeeeiiii nooooo  uuuuy  aaaaaa ceeeeiiii nooooo  uuuuy y";
	std::string plain;
	for (size_t i = 0; i < title.size(); i++) {
		const uint8_t c = title[i];
		if (c >= 'A' && c <= 'Z') {
			plain += (char)(c + 32);
		} else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
			plain += (char)c;
		} else if (c == '&') {
			plain += " and ";
		} else if (c == '+') {
			plain += " plus ";
		} else if (c == 0xC3 && i + 1 < title.size() && (uint8_t)title[i + 1] >= 0x80) {
			plain += latin[(uint8_t)title[++i] - 0x80];
		} else if (c == 0xC2 && i + 1 < title.size() && ((uint8_t)title[i + 1] == 0xAE || (uint8_t)title[i + 1] == 0xA9)) {
			i++;  // (R), (C)
		} else if (c == 0xE2 && title.substr(i, 3) == "\xE2\x84\xA2") {
			i += 2;  // TM
		} else {
			plain += ' ';
		}
	}
	static const char *const roman[] = { "ii", "iii", "iv", "v", "vi", "vii", "viii", "ix", "x", "xi", "xii" };
	std::string out;
	int count = 0;
	for (size_t at = 0; at < plain.size();) {
		const size_t start = plain.find_first_not_of(' ', at);
		if (start == std::string::npos)
			break;
		at = std::min(plain.find(' ', start), plain.size());
		std::string word = plain.substr(start, at - start);
		if (count == 0 && word == "the" && out.empty()) {
			count = -1;
			continue;
		}
		if (count > 0) {
			for (int r = 0; r < (int)ARRAY_SIZE(roman); r++) {
				if (word == roman[r]) {
					word = std::to_string(r + 2);
					break;
				}
			}
		}
		out += (out.empty() ? "" : " ") + word;
		count = 1;
	}
	return out;
}

Covers::Covers() : folder_(g_Config.memStickDirectory / "covers"), cache_(folder_ / "cache") {
	thread_ = std::thread([this] { Run(); });
}

Covers::~Covers() {
	{
		std::lock_guard<std::mutex> guard(lock_);
		stop_ = true;
	}
	wake_.notify_all();
	{
		std::lock_guard<std::mutex> guard(g_getLock);
		if (g_getting)
			Client()->Abort();
	}
	thread_.join();
	DeviceLost();
}

void Covers::Free(Entry &entry) {
	for (Draw::Texture *&texture : entry.art.face) {
		if (texture)
			texture->Release();
		texture = nullptr;
	}
}

void Covers::DeviceLost() {
	std::lock_guard<std::mutex> guard(lock_);
	for (auto &[id, entry] : entries_)
		Free(entry);
	entries_.clear();
	wanted_.clear();
}

void Covers::Want(Draw::DrawContext *draw, const std::vector<Game> &games, bool discs) {
	const double now = time_now_d();
	std::lock_guard<std::mutex> guard(lock_);
	bool made = false;
	for (const Game &game : games) {
		Entry &entry = entries_[game.id];
		entry.wantedAt = now;
		// One each frame, so that the shelf doesn't stutter.
		for (int face = 0; face < COVER_FACES && !made; face++) {
			std::unique_ptr<Picture> picture = std::move(entry.loaded[face]);
			if (!picture)
				continue;
			TempImage image;
			image.fmt = Draw::DataFormat::R8G8B8A8_UNORM;
			image.levels[0] = picture->data;
			picture->data = nullptr;
			image.width[0] = picture->w;
			image.height[0] = picture->h;
			image.numLevels = 1;
			if (entry.art.face[face])
				entry.art.face[face]->Release();
			entry.art.face[face] = CreateTextureFromTempImage(draw, image, true, "cover");
			if (face == COVER_FRONT)
				entry.art.color = picture->color;
			made = true;
		}
		for (int face = 0; face < COVER_FACES; face++)
			entry.art.none[face] = entry.done[face] && !entry.art.face[face] && !entry.loaded[face];
	}
	for (auto iter = entries_.begin(); iter != entries_.end();) {
		if (now - iter->second.wantedAt > 2.0) {
			Free(iter->second);
			iter = entries_.erase(iter);
		} else {
			++iter;
		}
	}
	if (wanted_ != games || discs_ != discs) {
		wanted_ = games;
		discs_ = discs;
		wake_.notify_all();
	}
}

const Covers::Art *Covers::Find(const std::string &id) const {
	// Only the main thread adds, removes or changes these.
	const auto iter = entries_.find(id);
	return iter != entries_.end() ? &iter->second.art : nullptr;
}

void Covers::ReadList() {
	size_t size = 0;
	uint8_t *data = g_VFS.ReadFile("psp-covers.txt", &size);
	if (!data) {
		Say("no psp-covers.txt");
		return;
	}
	const std::string_view text((const char *)data, size);
	for (size_t at = 0; at < text.size();) {
		const size_t end = std::min(text.find('\n', at), text.size());
		const std::string_view line = text.substr(at, end - at);
		at = end + 1;
		if (line.empty() || line[0] == '#')
			continue;
		size_t space = line[0] == '~' ? line.find('|') : line.find(' ');
		if (space == std::string_view::npos)
			continue;
		Links links;
		const std::string key(line.substr(0, space));
		if (line[space] == '|')
			space++;
		while (space < line.size()) {
			const size_t start = space + 1;
			space = std::min(line.find(' ', start), line.size());
			std::string_view part = line.substr(start, space - start);
			if (part.size() < 3 || part[1] != '=')
				continue;
			const int face = part[0] == 'f' ? COVER_FRONT : part[0] == 'b' ? COVER_BACK : part[0] == 's' ? COVER_SPINE : part[0] == 'd' ? COVER_DISC : -1;
			part.remove_prefix(2);
			if (part.back() == '*')
				part.remove_suffix(1);
			// It becomes part of an address.
			if (face >= 0 && part.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == std::string_view::npos)
				links.file[face] = part;
		}
		links_.emplace(key, std::move(links));
	}
	delete[] data;
	Say(StringFromFormat("%d games in the list", (int)links_.size()));
}

const Covers::Links *Covers::LinksOf(const Game &game) const {
	auto iter = links_.find(game.id);
	if (iter == links_.end())
		iter = links_.find("~" + Squash(game.title));
	return iter != links_.end() ? &iter->second : nullptr;
}

// A UMD's picture is the whole thing, cut out: what isn't clear is as large as the UMD.
void Covers::FitDisc(const uint32_t *pixels, int w, int h, float *sx, float *sy, float *sw, float *sh) {
	int x0 = w, y0 = h, x1 = -1, y1 = -1;
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			if ((pixels[(size_t)y * w + x] >> 24) < 128)
				continue;
			x0 = std::min(x0, x);
			x1 = std::max(x1, x);
			y0 = std::min(y0, y);
			y1 = y;
		}
	}
	// Something else than a UMD, or nearly empty: as it is.
	const int bw = x1 - x0 + 1, bh = y1 - y0 + 1;
	if (bw < w / 3 || bh < h / 3 || bw > bh * 5 / 4 || bh > bw * 5 / 4)
		return;
	*sx = (float)x0;
	*sy = (float)y0;
	*sw = (float)bw;
	*sh = (float)bh;
}

// Makes a picture its face's shape, without changing its own: a little off is stretched or cut, a lot off gets the case's color around it.
std::unique_ptr<Covers::Picture> Covers::Decode(const std::string &file, CoverFace face) const {
	TempImage image;
	if (!image.LoadTextureLevelsFromFileData((const uint8_t *)file.data(), file.size(), ImageFileType::DETECT, 8192, 8192) || image.type == ImageFileType::ZIM)
		return nullptr;
	int w = image.width[0], h = image.height[0];
	const uint32_t *pixels = (const uint32_t *)image.levels[0];
	if (w < 8 || h < 8)
		return nullptr;
	std::vector<uint32_t> turned;
	if (face == COVER_SPINE && w > h) {
		// Lying down: stood up so that it reads from the top.
		turned.resize((size_t)w * h);
		for (int y = 0; y < h; y++)
			for (int x = 0; x < w; x++)
				turned[(size_t)x * h + (h - 1 - y)] = pixels[(size_t)y * w + x];
		pixels = turned.data();
		std::swap(w, h);
	}
	const float shape = SHAPE[face], aspect = (float)w / h, off = std::max(aspect / shape, shape / aspect);  // A UMD's isn't looked at.
	const float stretch = face == COVER_SPINE ? 1.12f : 1.04f, cut = face == COVER_SPINE ? 1.60f : 1.12f;
	float sx = 0, sy = 0, sw = (float)w, sh = (float)h;
	const bool disc = face == COVER_DISC;
	if (disc)
		FitDisc(pixels, w, h, &sx, &sy, &sw, &sh);
	else if (off > stretch && off <= cut) {
		if (aspect > shape) {
			sw = h * shape;
			sx = (w - sw) * 0.5f;
		} else {
			sh = w / shape;
			sy = (h - sh) * 0.5f;
		}
	}
	auto out = std::make_unique<Picture>();
	out->h = disc ? std::clamp((int)std::max(sw, sh), 16, DISC_SIZE) : std::clamp((int)(off > cut && aspect > shape ? w / shape : sh), 16, MAX_HEIGHT);
	out->w = std::max(4, (int)lroundf(out->h * shape));
	int dx = 0, dy = 0, dw = out->w, dh = out->h;
	if (off > cut && !disc) {
		if (aspect > shape)
			dh = std::max(1, (int)(dw / aspect));
		else
			dw = std::max(1, (int)(dh * aspect));
		dx = (out->w - dw) / 2;
		dy = (out->h - dh) / 2;
	}
	out->data = (uint8_t *)malloc((size_t)out->w * out->h * 4);
	if (!out->data)
		return nullptr;
	uint32_t *to = (uint32_t *)out->data;
	std::fill(to, to + (size_t)out->w * out->h, 0xFF2A1611u);
	// Each pixel is the average of the ones it covers, or between its neighbours when it's enlarged.
	const float stepX = sw / dw, stepY = sh / dh;
	for (int y = 0; y < dh; y++) {
		const float y0 = sy + y * stepY;
		for (int x = 0; x < dw; x++) {
			const float x0 = sx + x * stepX;
			float sum[4]{}, weight = 0.0f;
			const auto add = [&](int px, int py, float k) {
				const uint8_t *p = (const uint8_t *)&pixels[(size_t)std::clamp(py, 0, h - 1) * w + std::clamp(px, 0, w - 1)];
				for (int i = 0; i < 4; i++)
					sum[i] += p[i] * k;
				weight += k;
			};
			if (stepX > 1.0f || stepY > 1.0f) {
				const float x1 = x0 + std::max(stepX, 1.0f), y1 = y0 + std::max(stepY, 1.0f);
				for (int py = (int)y0; py < y1; py++) {
					const float ky = std::min(y1, py + 1.0f) - std::max(y0, (float)py);
					for (int px = (int)x0; px < x1; px++)
						add(px, py, std::max(0.0f, ky * (std::min(x1, px + 1.0f) - std::max(x0, (float)px))));
				}
			} else {
				const float cx = x0 + stepX * 0.5f - 0.5f, cy = y0 + stepY * 0.5f - 0.5f;
				const int px = (int)floorf(cx), py = (int)floorf(cy);
				const float fx = cx - px, fy = cy - py;
				add(px, py, (1 - fx) * (1 - fy)); add(px + 1, py, fx * (1 - fy));
				add(px, py + 1, (1 - fx) * fy); add(px + 1, py + 1, fx * fy);
			}
			// The decoder multiplied by alpha: over black, or a UMD's plastic.
			const float clear = disc ? 1.0f - std::min(1.0f, sum[3] / std::max(weight, 0.0001f) / 255.0f) : 0.0f;
			const auto part = [&](int i) { return (uint32_t)std::clamp(sum[i] / std::max(weight, 0.0001f) + clear * SHELL[i] + 0.5f, 0.0f, 255.0f); };
			to[(size_t)(y + dy) * out->w + x + dx] = part(0) | part(1) << 8 | part(2) << 16 | 0xFF000000u;
		}
	}
	if (face == COVER_FRONT) {
		uint64_t sum[3]{}, count = 0;
		for (int y = out->h / 8; y < out->h * 7 / 8; y++) {
			for (int x = dx; x < dx + std::max(1, dw / 14); x++, count++) {
				const uint8_t *p = (const uint8_t *)&to[(size_t)y * out->w + x];
				for (int i = 0; i < 3; i++)
					sum[i] += p[i];
			}
		}
		out->color = 0xFF000000u;
		for (int i = 0; i < 3; i++)
			out->color |= (uint32_t)(sum[i] / count) << (8 * i);
	}
	return out;
}

void Covers::Finish(const std::string &id, CoverFace face, std::unique_ptr<Picture> picture) {
	std::lock_guard<std::mutex> guard(lock_);
	const auto iter = entries_.find(id);
	if (iter == entries_.end())
		return;
	iter->second.loaded[face] = std::move(picture);
	iter->second.done[face] = true;
}

bool Covers::Load(const std::string &id, CoverFace face) {
	const std::string name = id + SUFFIX[face];
	for (const Path &path : { folder_ / (name + ".png"), folder_ / (name + ".jpg"), folder_ / (name + ".jpeg"), cache_ / (name + ".jpg") }) {
		std::string file;
		if (!File::Exists(path) || !File::ReadBinaryFileToString(path, &file))
			continue;
		if (std::unique_ptr<Picture> picture = Decode(file, face)) {
			Finish(id, face, std::move(picture));
			return true;
		}
		Say("can't read " + path.ToVisualString());
	}
	return false;
}

// Whether that settled it. If not it's tried again later.
bool Covers::Download(const Game &game, CoverFace face, const std::string &file) {
	const std::string name = game.id + SUFFIX[face];
	// Where there was nothing isn't asked again for two weeks.
	const Path missing = cache_ / (name + ".missing");
	std::string mark;
	if (File::Exists(missing) && File::ReadBinaryFileToString(missing, &mark)) {
		const size_t space = mark.find(' ');
		const int64_t age = (int64_t)time(nullptr) - atoll(mark.c_str());
		if (space != std::string::npos && mark.substr(space + 1) == file && age >= 0 && age < MISSING_FOR) {
			Finish(game.id, face, nullptr);
			return true;
		}
	}
	int status = -1;
	bool gone = true;
	std::unique_ptr<Picture> picture;
	std::string body;
	HttpsClient *client = Online() ? Client() : nullptr;
	// LaunchBox has two servers with the same pictures: when one is down for maintenance the other still answers.
	for (const char *server : { "https://gamesdb-images.launchbox.gg/", "https://images.launchbox-app.com/" }) {
		if (!client) {
			Say(name + ": offline");
			gone = false;
			break;
		}
		const std::string url = server + file;
		body.clear();
		{
			std::lock_guard<std::mutex> guard(g_getLock);
			g_getting = true;
		}
		status = client->Get(url, false, 0, 0, [&](const void *data, size_t size) {
			body.append((const char *)data, size);
			return body.size() <= MAX_FILE;
		}, 60000);
		{
			std::lock_guard<std::mutex> guard(g_getLock);
			g_getting = false;
		}
		if (status == 200 && body.size() <= MAX_FILE)
			picture = Decode(body, face);
		Say(StringFromFormat("%s: %s: %d, %d bytes%s", name.c_str(), url.c_str(), status, (int)body.size(), status == 200 && !picture ? ", not a picture" : ""));
		gone = gone && (status == 200 || status == 403 || status == 404 || status == 410);
		if (picture || status == 429 || status == HttpsClient::kAborted)
			break;
	}
	if (picture) {
		// Renamed when it's whole.
		File::CreateFullPath(cache_);
		const Path part = cache_ / (name + ".part");
		if (File::WriteDataToFile(false, body.data(), body.size(), part))
			File::Rename(part, cache_ / (name + ".jpg"));
		Finish(game.id, face, std::move(picture));
		retryIn_ = 0.0;
		return true;
	}
	if (gone) {
		File::CreateFullPath(cache_);
		File::WriteStringToFile(false, StringFromFormat("%lld ", (long long)time(nullptr)) + file, missing);
		Finish(game.id, face, nullptr);
		return true;
	}
	// No network, or the server is busy: longer each time. Asked to slow down: a quarter of an hour.
	retryIn_ = status == 429 ? 900.0 : std::clamp(retryIn_ * 2.0, 30.0, 300.0);
	retryAt_ = time_now_d() + retryIn_;
	return false;
}

void Covers::Run() {
	SetCurrentThreadName("Covers");
	ReadList();
	const bool downloads = !File::Exists(folder_ / "nodownload");
	std::unique_lock<std::mutex> lock(lock_);
	while (!stop_) {
		// What's on the disk first, then the fronts, then the rest. Backs only near the selection, they're seen when a case is turned.
		Game game;
		int face = -1;
		bool onDisk = false;
		const auto pick = [&](bool disk, CoverFace want, size_t count) {
			for (size_t i = 0; i < std::min(count, wanted_.size()) && face < 0; i++) {
				const auto iter = entries_.find(wanted_[i].id);
				if (iter == entries_.end() || (disk ? iter->second.looked[want] : iter->second.done[want]))
					continue;
				game = wanted_[i];
				face = want;
				onDisk = disk;
			}
		};
		if (discs_) {
			// A front only stands in for a UMD that has no picture.
			const auto fronts = [&](bool disk) {
				for (size_t i = 0; i < wanted_.size() && face < 0; i++) {
					const auto iter = entries_.find(wanted_[i].id);
					if (iter == entries_.end() || !iter->second.done[COVER_DISC] || iter->second.loaded[COVER_DISC] || iter->second.art.face[COVER_DISC] ||
						(disk ? iter->second.looked[COVER_FRONT] : iter->second.done[COVER_FRONT]))
						continue;
					game = wanted_[i];
					face = COVER_FRONT;
					onDisk = disk;
				}
			};
			pick(true, COVER_DISC, 1000);
			fronts(true);
			if (downloads && time_now_d() >= retryAt_) {
				pick(false, COVER_DISC, 1000);
				fronts(false);
			}
		} else {
			for (CoverFace f : { COVER_FRONT, COVER_SPINE, COVER_BACK })
				pick(true, f, 1000);
		}
		if (!discs_ && downloads && time_now_d() >= retryAt_) {
			pick(false, COVER_FRONT, 3);
			pick(false, COVER_BACK, 1);
			pick(false, COVER_FRONT, 1000);
			pick(false, COVER_SPINE, 1000);
			pick(false, COVER_BACK, 3);
		}
		if (face < 0) {
			wake_.wait_for(lock, std::chrono::seconds(retryAt_ > time_now_d() ? 1 : 3600));
			continue;
		}
		if (onDisk)
			entries_[game.id].looked[face] = true;
		lock.unlock();
		if (onDisk) {
			if (!Load(game.id, (CoverFace)face)) {
				const Links *links = LinksOf(game);
				if (!downloads || !links || links->file[face].empty())
					Finish(game.id, (CoverFace)face, nullptr);
			}
		} else if (const Links *links = LinksOf(game)) {
			Download(game, (CoverFace)face, links->file[face]);
		}
		lock.lock();
	}
}

}  // namespace SX
