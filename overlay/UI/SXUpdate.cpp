// PS5SXP: updates. See SXUpdate.h.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include "ppsspp_config.h"
#include "Common/Data/Format/JSONReader.h"
#include "Common/Thread/ThreadUtil.h"
#include "UI/SXCovers.h"
#include "UI/SXUpdate.h"
#include "ps5/https/SXHttps.h"
#if PPSSPP_PLATFORM(PS5)
#include "ps5/PS5Title.h"
#endif

namespace SX {

// The same repository as installer/src/config.h's.
static const char API[] = "https://api.github.com/repos/Swordpdf/ps5sxp/releases/latest";

static std::mutex g_lock;
static UpdateStatus g_status;

static void Set(UpdateStatus::State state, std::string tag, std::string error) {
	printf("[update] state %d, tag \"%s\", %s\n", state, tag.c_str(), error.empty() ? "no error" : error.c_str());
	std::lock_guard<std::mutex> guard(g_lock);
	g_status = { state, std::move(tag), std::move(error) };
}

UpdateStatus GetUpdateStatus() {
	std::lock_guard<std::mutex> guard(g_lock);
	return g_status;
}

static bool Numbers(const std::string &tag, std::vector<long> *numbers) {
	if (tag.compare(0, 4, "sxp-") != 0)
		return false;
	for (const char *at = tag.c_str() + 4;; at++) {
		char *end = nullptr;
		if (*at < '0' || *at > '9')
			return false;
		numbers->push_back(strtol(at, &end, 10));
		at = end;
		if (!*at)
			return true;
		if (*at != '-')
			return false;
	}
}

std::string VersionOf(const std::string &tag) {
	std::vector<long> numbers;
	if (!Numbers(tag, &numbers))
		return tag;
	std::string version;
	for (long number : numbers)
		version += (version.empty() ? "" : ".") + std::to_string(number);
	return version;
}

int CompareTags(const std::string &a, const std::string &b) {
	std::vector<long> an, bn;
	if (!Numbers(a, &an) || !Numbers(b, &bn) || an.size() != bn.size())
		return a == b ? 0 : 2;
	return an < bn ? -1 : an > bn ? 1 : 0;
}

static void Look() {
	std::string answer, error;
	int status = -1;
	const char *test = getenv("SX_RELEASE");  // A file with GitHub's answer, for the checks on a PC.
	if (test) {
		if (FILE *file = fopen(test, "rb")) {
			char part[4096];
			for (size_t n; (n = fread(part, 1, sizeof(part), file)) > 0;)
				answer.append(part, n);
			fclose(file);
			status = 200;
		}
	} else if (HttpsClient *client = MakeHttpsClient("ps5sxp-update")) {
		status = client->Get(API, false, 0, 0, [&](const void *data, size_t size) {
			answer.append((const char *)data, size);
			return answer.size() < 4 * 1024 * 1024;
		}, 30000, &error);
		delete client;
	}
	if (status == 404)
		return Set(UpdateStatus::FAILED, "", "No release is out yet.");
	if (status == 403 || status == 429)
		return Set(UpdateStatus::FAILED, "", "GitHub wants a pause. Try again in an hour.");
	if (status != 200)
		return Set(UpdateStatus::FAILED, "", "GitHub can't be reached. Is the PS5 online?");

	json::JsonReader reader(answer.data(), answer.size());
	const json::JsonGet root = reader.ok() ? reader.root() : json::JsonGet(JsonValue(JSON_NULL));
	std::string tag;
	if (!reader.ok() || !root.getString("tag_name", &tag) || CompareTags(PS5SXP_TAG, tag) == 2)
		return Set(UpdateStatus::FAILED, "", "GitHub's answer makes no sense.");
	if (CompareTags(PS5SXP_TAG, tag) >= 0)
		return Set(UpdateStatus::CURRENT, tag, "");
	// The installer checks the file. Here only whether there's one.
	bool file = false;
	if (const JsonNode *assets = root.getArray("assets")) {
		for (const JsonNode *asset : assets->value) {
			std::string name;
			if (asset->value.getTag() == JSON_OBJECT && json::JsonGet(asset->value).getString("name", &name))
				file = file || (name.compare(0, 7, "PS5SXP-") == 0 && name.size() > 11 && name.compare(name.size() - 4, 4, ".zip") == 0);
		}
	}
	if (!file)
		return Set(UpdateStatus::FAILED, "", "The new release has no file yet. Try again later.");
	Set(UpdateStatus::AVAILABLE, tag, "");
}

void CheckForUpdate() {
	{
		std::lock_guard<std::mutex> guard(g_lock);
		if (g_status.state == UpdateStatus::CHECKING || g_status.state >= UpdateStatus::STARTING)
			return;
		g_status = { UpdateStatus::CHECKING, "", "" };
	}
	std::thread([] {
		SetCurrentThreadName("Update");
		Look();
	}).detach();
}

void InstallUpdate() {
	std::string tag;
	{
		std::lock_guard<std::mutex> guard(g_lock);
		if (g_status.state != UpdateStatus::AVAILABLE)
			return;
		g_status.state = UpdateStatus::STARTING;
		tag = g_status.tag;
	}
	std::thread([tag] {
		SetCurrentThreadName("Update");
		std::string error = "Only on a PS5.";
#if PPSSPP_PLATFORM(PS5)
		const bool started = PS5_StartInstaller(PS5SXP_TAG, tag, &error);
#else
		const bool started = false;
#endif
		Set(started ? UpdateStatus::STARTED : UpdateStatus::FAILED, tag, started ? "" : error);
	}).detach();
}

}  // namespace SX
