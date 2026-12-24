// PS5SXP: the title's start, its main loop and its end.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <thread>
#include <unistd.h>

#include "Common/GPU/GraphicsContext.h"
#include "Common/GPU/Vulkan/FrameGen/SXFrameGen.h"
#include "Common/GPU/Vulkan/VulkanContext.h"
#include "Common/GPU/Vulkan/VulkanGraphicsContext.h"
#include "Common/Log.h"
#include "Common/Log/LogManager.h"
#include "Common/System/Display.h"
#include "Common/System/NativeApp.h"
#include "Common/System/Request.h"
#include "Common/Thread/ThreadUtil.h"
#include "Common/TimeUtil.h"
#include "Core/CmdLine.h"
#include "Core/Config.h"
#include "Core/EmuThread.h"
#include "Core/HW/Display.h"
#include "Core/System.h"
#include "UI/SXUpdate.h"
#include "ps5/PS5Title.h"

static const char DATA[] = "/data/PS5SXP";

extern "C" {
int sceSystemServiceHideSplashScreen(void);
int sceSystemServiceLoadExec(const char *path, const char *argv[]);
void wsi_videoout_restore_default(void) __attribute__((weak));
}

// VulkanContext.cpp: the mode the display surface was made for.
extern int g_ps5DisplayWidth, g_ps5DisplayHeight, g_ps5DisplayMilliHz;

[[noreturn]] void PS5_Exit(int status) {
	// A 120 Hz output would outlive the title.
	if (wsi_videoout_restore_default)
		wsi_videoout_restore_default();
	printf("[main] closing (%d)\n", status);
	fflush(stdout);
	fflush(stderr);
	const int rc = sceSystemServiceLoadExec("exit", nullptr);
	for (int i = 0; rc == 0 && i < 100; i++)
		usleep(100000);
	_exit(status);
}

static std::atomic<unsigned> g_frames{0};

// stdout and stderr aren't descriptors 1 and 2 in a title: only fileno() knows them.
static bool OpenLog(const char *path) {
	// The session before is kept: the logger may not have read it yet.
	rename(path, "/data/PS5SXP/boot.1.log");
	const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (fd < 0)
		return false;  // freopen() would have closed stdout
	close(fd);
	if (!freopen(path, "a", stdout))
		return false;
	freopen(path, "a", stderr);
	// One file offset for both.
	dup2(fileno(stdout), fileno(stderr));
	setvbuf(stdout, nullptr, _IOFBF, 1 << 16);
	// Written four times a second: a write for each line costs too much, and a title that is killed flushes nothing.
	static bool ticking = false;
	if (!ticking) {
		ticking = true;
		std::thread([]() {
			unsigned last = 0;
			for (unsigned tick = 1;; tick++) {
				// Tells a title that hangs from one with nothing to say.
				if (tick % 120 == 0) {
					const unsigned now = g_frames;
					printf("[main] %u frames in 30 s\n", now - last);
					if (PSP_GetBootState() == BootState::Complete) {
						float vps = 0.0f, fps = 0.0f, actual = 0.0f;
						__DisplayGetFPS(&vps, &fps, &actual);
						printf("[game] speed %.0f%%, %.1f fps\n", vps * 100.0f / (60.0f / 1.001f), actual);
					}
					last = now;
				}
				fflush(stdout);
				fflush(stderr);
				usleep(250000);
			}
		}).detach();
	}
	return true;
}

static bool FileExists(const std::string &path) {
	return access(path.c_str(), R_OK) == 0;
}

// Out of the sandbox, /app0 isn't the title's folder any more.
static std::string FindTitleFolder() {
	static const char *const folders[] = {
		"/mnt/sandbox/" PS5SXP_TITLE_ID "_000/app0",
		"/app0",
		"/data/homebrew/" PS5SXP_TITLE_ID,
		"/data/homebrew/PS5SXP",
		"/user/app/" PS5SXP_TITLE_ID,
		"/data/PS5SXP/app",
	};
	for (const char *folder : folders) {
		if (FileExists(std::string(folder) + "/assets/asciifont_atlas.zim"))
			return folder;
	}
	for (int i = 0; i < 8; i++) {
		const std::string folder = "/mnt/usb" + std::to_string(i) + "/homebrew/" PS5SXP_TITLE_ID;
		if (FileExists(folder + "/assets/asciifont_atlas.zim"))
			return folder;
	}
	return "";
}

static void SetDriverEnvironment(const std::string &titleFolder) {
	// Mesa only keeps a shader cache for a process whose real and effective IDs are the same.
	if (getegid() != getgid())
		setegid(getgid());
	const std::string cache = std::string(DATA) + "/cache";
	const std::string tmp = cache + "/tmp";
	mkdir(cache.c_str(), 0777);
	mkdir(tmp.c_str(), 0777);
	setenv("MESA_SHADER_CACHE_DIR", (cache + "/radv").c_str(), 0);
	setenv("TMPDIR", tmp.c_str(), 1);
	setenv("HOME", DATA, 1);
	// The driver records commands on a thread of its own.
	setenv("RADV_THREADED_RECORDING", "1", 0);
	const std::string param = titleFolder + "/sce_sys/param.json";
	if (FileExists(param))
		setenv("PS5_VIDEOOUT_PARAM_JSON", param.c_str(), 0);
	printf("[main] shader cache %s (uid %d/%d, gid %d/%d)\n", getenv("MESA_SHADER_CACHE_DIR"), (int)getuid(), (int)geteuid(), (int)getgid(), (int)getegid());
}

// Which firmware and chip: the first questions about any report.
static void PrintConsole() {
	uint32_t firmware = 0, chip = 0;
	size_t size = sizeof(firmware);
	sysctlbyname("kern.sdk_version", &firmware, &size, nullptr, 0);
	size = sizeof(chip);
	sysctlbyname("hw.sce_main_socid", &chip, &size, nullptr, 0);
	printf("[boot] firmware %x.%02x, SoC %#x\n", firmware >> 24, (firmware >> 16) & 0xff, chip);
}

[[noreturn]] static void Fail(const std::string &reason) {
	printf("[main] FAILED: %s\n", reason.c_str());
	PS5_Notify("PS5SXP: " + reason);
	sleep(4);
	PS5_Exit(1);
}

// The logger knows a session by this file. Only the folder's owner can make files in it on some consoles, and that is the
// user from before elevation: called before and after it.
static bool WritePid() {
	chmod(DATA, 0777);
	FILE *file = fopen("/data/PS5SXP/pid.txt", "w");
	if (!file)
		return false;
	const bool written = fprintf(file, "%d\n", (int)getpid()) > 0;
	const bool closed = fclose(file) == 0;
	// Written again by another user after elevation.
	chmod("/data/PS5SXP/pid.txt", 0666);
	return written && closed;
}

int main(int argc, char *argv[]) {
	// Before elevation /data may not be there, the log then starts after it.
	bool logOpen = OpenLog("/data/PS5SXP/boot.log");
	PS5_InstallCrashLog();
	printf("[main] PS5SXP " PS5SXP_VERSION ", pid %d\n", (int)getpid());
	const bool pidBefore = WritePid();
	const bool elevated = PS5_Elevate();
	mkdir(DATA, 0777);
	if (!logOpen)
		logOpen = OpenLog("/data/PS5SXP/boot.log");
	printf("[main] PS5SXP " PS5SXP_VERSION ", elevated: %s\n", elevated ? "yes" : "no");
	// The installer looks for this text in eboot.bin, and for the process with this ID.
	printf("[boot] build=" PS5SXP_TAG "\n");
	printf("[boot] pid=%d\n", (int)getpid());
	PrintConsole();
	// Not again when it's there: a new time would look like a new session.
	if (!pidBefore && !WritePid())
		printf("[logs] pid.txt can't be written (errno %d): this session isn't reported\n", errno);
	if (!elevated)
		Fail("not elevated: no ELF loader answered. Run your jailbreak first, then open PS5SXP again.");
	// Handlers can be lost with the change of credentials.
	PS5_InstallCrashLog();

	const std::string folder = FindTitleFolder();
	if (folder.empty())
		Fail("its assets folder wasn't found.");
	printf("[main] title folder: %s\n", folder.c_str());
	SetDriverEnvironment(folder);
	mkdir((std::string(DATA) + "/games").c_str(), 0777);
	// The player's own file, for frame generation with Lossless.
	mkdir((std::string(DATA) + "/lossless").c_str(), 0777);
	SXFrameGen::SetLosslessDll(std::string(DATA) + "/lossless/Lossless.dll");

	TimeInit();
	SetCurrentThreadName("Main");

	CommandLineOptions options{};
	const std::string assets = folder + "/assets";
	const std::string data = std::string(DATA) + "/";
	const char *args[] = { "PS5SXP" };
	g_display.pixel_xres = 1920;
	g_display.pixel_yres = 1080;
	NativeInit(1, args, options, data.c_str(), assets.c_str(), nullptr);
	g_Config.iGPUBackend = (int)GPUBackend::VULKAN;
	// PPSSPP's own errors. Some games cause the same one all the time, so not without end.
	g_logManager.AddExternalLogCallback([](const LogMessage &message, void *) {
		static std::atomic<int> count{0};
		constexpr int MOST = 2000;
		if (message.level > LogLevel::LERROR)
			return;
		const int n = count++;
		if (n < MOST)
			printf("[ppsspp] %s: %s%s", message.log ? message.log : "", message.msg.c_str(), message.msg.empty() || message.msg.back() != '\n' ? "\n" : "");
		else if (n == MOST)
			printf("[ppsspp] no more errors are written\n");
	}, nullptr);
	printf("[main] PPSSPP is set up\n");
	PS5_StartLogger();

	std::string error;
	VulkanGraphicsContext *graphics = new VulkanGraphicsContext();
	if (!graphics->InitAPI(nullptr, &g_Config.sVulkanDevice, &error))
		Fail("Vulkan didn't start: " + error);
	VulkanContext *vulkan = (VulkanContext *)graphics->GetAPIContext();
	vulkan->SetCbGetDrawSize([]() {
		return VkExtent2D{ (uint32_t)g_ps5DisplayWidth, (uint32_t)g_ps5DisplayHeight };
	});
	if (!graphics->InitSurface(WINDOWSYSTEM_DISPLAY, nullptr, nullptr, &error))
		Fail("the display didn't open: " + error);
	printf("[main] display: %dx%d, %.2f Hz\n", g_ps5DisplayWidth, g_ps5DisplayHeight, g_ps5DisplayMilliHz / 1000.0);
	PS5_SetDisplay(g_ps5DisplayWidth, g_ps5DisplayHeight, g_ps5DisplayMilliHz / 1000.0f);
	g_display.display_hz = g_ps5DisplayMilliHz / 1000.0f;
	Native_UpdateScreenScale(g_ps5DisplayWidth, g_ps5DisplayHeight, 1.0f);

	PS5_AudioStart();
	PS5_PadStart();

	std::thread emuThread([&]() {
		RunMainLoop(graphics, new NativeApplication(), [](GraphicsContext *graphics) {
			NativeFrame(graphics);
			static int milliHz = g_ps5DisplayMilliHz;
			if (milliHz != g_ps5DisplayMilliHz) {
				milliHz = g_ps5DisplayMilliHz;
				printf("[main] display: %dx%d, %.2f Hz\n", g_ps5DisplayWidth, g_ps5DisplayHeight, milliHz / 1000.0);
				PS5_SetDisplay(g_ps5DisplayWidth, g_ps5DisplayHeight, milliHz / 1000.0f);
				g_display.display_hz = milliHz / 1000.0f;
			}
			g_frames++;
			static bool shown = false;
			if (!shown) {
				shown = true;
				sceSystemServiceHideSplashScreen();
				printf("[main] first frame\n");
			}
			return !PS5_QuitRequested() && !PS5_RestartRequested();
		});
	});
	while (!PS5_QuitRequested() && !PS5_RestartRequested()) {
		PS5_RunMainThreadTasks();
		usleep(10000);
	}
	printf("[main] leaving\n");
	emuThread.join();
	PS5_PadStop();
	PS5_AudioStop();
	graphics->ShutdownSurface();
	graphics->ShutdownAPI();
	delete graphics;
	NativeShutdown();
	PS5_Exit(0);
}
