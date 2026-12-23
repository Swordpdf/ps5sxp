// PS5SXP: frame generation, between PPSSPP's frames and the screen. A frame between two of the game's is made from the finished
// pictures and presented before the second one.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "Common/GPU/Vulkan/VulkanLoader.h"

class VulkanContext;

enum class FrameGenMode : int {
	OFF = 0,
	FSR3 = 1,
	LSFG4 = 2,
};

// What the emulation knows about the frame being presented. Made by the main thread, used by the render thread.
struct FrameGenMark {
	FrameGenMode mode = FrameGenMode::OFF;
	bool game = false;      // the game is on the screen and running, not a menu
	int vblanks = 0;        // the PSP's, counted since the game started
	int flips = 0;          // how many pictures the game has shown. The same number again: a repeat
	double speed = 100.0;   // percent of full speed
	bool nominal = true;    // no fast forward or other speed
};

// One way of making the frame in between. All on the render thread, but Create on a thread of its own.
class FrameGenEngine {
public:
	virtual ~FrameGenEngine() {}
	virtual bool Create(VulkanContext *vulkan, uint32_t width, uint32_t height, VkFormat format, std::string *error) = 0;
	// Puts the images in GENERAL the first time.
	virtual void Prepare(VkCommandBuffer cmd) = 0;
	// Where this frame's picture is copied to (GENERAL).
	virtual VkImage FrameImage() = 0;
	// Returns whether Output() was made. With reset, the frame before isn't one to go from.
	virtual bool Record(VkCommandBuffer cmd, bool reset) = 0;
	virtual VkImage Output() = 0;  // GENERAL, ready for a transfer
	virtual void Advance() = 0;
	virtual bool TakeGpuTime(double *meanMs, double *maxMs) { return false; }
};

FrameGenEngine *CreateFsr3Engine();
FrameGenEngine *CreateLsfgEngine(const std::string &dll);

namespace SXFrameGen {
	// Main thread.
	void Mark(const FrameGenMark &mark);   // for the frame that is presented next
	FrameGenMark TakeMark();
	void SetWanted(bool wanted);           // the display should run at twice the game's rate, in order
	bool Wanted();
	void SetDisplayHz(double hz);
	void SetLosslessDll(const std::string &path);  // before the first frame
	std::string Status();                  // for the setting's description. Empty when there's nothing to say

	// For the info box. How many frames were made so far, whether they're being made, and the render thread's own time.
	uint64_t Generated();
	bool Generating();
	double RenderThreadSeconds();

	// Render thread: before the game's picture is presented. Presents the generated one first, if there is one, and returns
	// the semaphore the game's present has to wait for.
	VkSemaphore BeforePresent(VulkanContext *vulkan, const std::vector<VkImage> &images, uint32_t image, VkSemaphore rendered, const FrameGenMark &mark);
	// With the render thread stopped and the queue idle.
	void Shutdown(VulkanContext *vulkan);
}
