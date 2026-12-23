// PS5SXP: frame generation, between PPSSPP's frames and the screen (SXFrameGen.h).
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <thread>

#include "Common/GPU/Vulkan/FrameGen/SXFrameGen.h"
#include "Common/GPU/Vulkan/FrameGen/ps5_framegen.h"
#include "Common/GPU/Vulkan/FrameGen/ps5_framegen_pacing.h"
#include "Common/GPU/Vulkan/VulkanContext.h"
#include "Common/Thread/ThreadUtil.h"
#include "Common/TimeUtil.h"

using namespace PPSSPP_VK;

class Fsr3Engine : public FrameGenEngine {
public:
	bool Create(VulkanContext *vulkan, uint32_t width, uint32_t height, VkFormat format, std::string *error) override {
		// Above 1080p the finest search is most of the work, and shows least.
		fg_.set_half_res_flow(height > 1080);
		return fg_.create(vulkan->GetCurrentPhysicalDevice(), vulkan->GetDevice(), width, height, *error, format);
	}
	void Prepare(VkCommandBuffer cmd) override { fg_.prepare(cmd); }
	VkImage FrameImage() override { return fg_.frame_image(); }
	bool Record(VkCommandBuffer cmd, bool reset) override { return fg_.record(cmd, reset); }
	VkImage Output() override { return fg_.output_image(); }
	void Advance() override { fg_.advance(); }
	bool TakeGpuTime(double *meanMs, double *maxMs) override {
		uint32_t count = 0;
		return fg_.take_gpu_time(*meanMs, *maxMs, count);
	}

private:
	ps5::framegen::interpolator fg_;
};

FrameGenEngine *CreateFsr3Engine() { return new Fsr3Engine(); }

namespace SXFrameGen {

using ps5::framegen::pacer;
using ps5::framegen::pacer_event;
using ps5::framegen::pacer_state;

static constexpr double PSP_HZ = 60.0 * 1000.0 / 1001.0;
static constexpr int SLOTS = 4;
static constexpr uint32_t MAX_PRESENTS = 3;

// Main thread.
static FrameGenMark g_mark;
static std::atomic<bool> g_wanted{ false };
static std::atomic<double> g_displayHz{ 59.94 };
static std::mutex g_statusLock;
static std::string g_status;
static std::string g_losslessDll;
static std::atomic<uint64_t> g_generated{ 0 };
static std::atomic<bool> g_generating{ false };
static std::atomic<double> g_renderSeconds{ 0.0 };

static void SetStatus(const std::string &status) {
	std::lock_guard<std::mutex> guard(g_statusLock);
	g_status = status;
}

void Mark(const FrameGenMark &mark) { g_mark = mark; }
FrameGenMark TakeMark() {
	const FrameGenMark mark = g_mark;
	g_mark = {};
	g_mark.mode = mark.mode;  // A menu over the game doesn't turn it off.
	return mark;
}
void SetWanted(bool wanted) { g_wanted = wanted; }
bool Wanted() { return g_wanted; }
void SetDisplayHz(double hz) { g_displayHz = hz; }
void SetLosslessDll(const std::string &path) { g_losslessDll = path; }
std::string Status() {
	std::lock_guard<std::mutex> guard(g_statusLock);
	return g_status;
}

uint64_t Generated() { return g_generated; }
bool Generating() { return g_generating; }
double RenderThreadSeconds() { return g_renderSeconds; }

// Render thread, from here on.
struct Slot {
	VkCommandPool pool = VK_NULL_HANDLE;
	VkCommandBuffer cmd = VK_NULL_HANDLE;
	VkFence fence = VK_NULL_HANDLE;
	VkSemaphore acquired[MAX_PRESENTS]{};
	bool pending = false;
};

enum class Building { NO, RUNNING, READY, FAILED };

struct State {
	FrameGenMode mode = FrameGenMode::OFF;
	std::unique_ptr<FrameGenEngine> engine;
	std::thread builder;
	std::atomic<Building> building{ Building::NO };
	std::string error;

	Slot slots[SLOTS];
	int slot = 0;
	bool haveSlots = false;
	std::vector<VkSemaphore> presentable;  // for each swapchain image

	pacer pacing;
	pacer_state shownState = pacer_state::Warming;
	int lastVblanks = 0, lastFlips = -1;
	uint32_t presents = 0;  // since the game's last new picture
	bool reset = true;
	bool backlog = false;

	uint64_t generated = 0, gameFrames = 0;
	double statsTime = 0.0;
};
static State g;

#ifdef PS5SXP_HOST
// For the tests on a PC: SX_FG_DUMP=<folder> writes the pictures of a few frames.
struct Dump {
	VkBuffer buffer = VK_NULL_HANDLE;
	VkDeviceMemory memory = VK_NULL_HANDLE;
	uint8_t *map = nullptr;
	int n = 0;
	bool full = false, made = false;
};
static Dump g_dump[SLOTS];
static int g_dumped;

static void DumpRecord(VulkanContext *vulkan, VkCommandBuffer cmd, int slot, bool made) {
	if (!getenv("SX_FG_DUMP") || g_dumped >= 12)
		return;
	Dump &d = g_dump[slot];
	const VkExtent2D size{ (uint32_t)vulkan->GetBackbufferWidth(), (uint32_t)vulkan->GetBackbufferHeight() };
	const VkDeviceSize bytes = (VkDeviceSize)size.width * size.height * 4;
	if (!d.buffer) {
		VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
		info.size = bytes * 2;
		info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
		vkCreateBuffer(vulkan->GetDevice(), &info, nullptr, &d.buffer);
		VkMemoryRequirements req;
		vkGetBufferMemoryRequirements(vulkan->GetDevice(), d.buffer, &req);
		VkMemoryAllocateInfo alloc{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
		alloc.allocationSize = req.size;
		vulkan->MemoryTypeFromProperties(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &alloc.memoryTypeIndex);
		vkAllocateMemory(vulkan->GetDevice(), &alloc, nullptr, &d.memory);
		vkBindBufferMemory(vulkan->GetDevice(), d.buffer, d.memory, 0);
		vkMapMemory(vulkan->GetDevice(), d.memory, 0, VK_WHOLE_SIZE, 0, (void **)&d.map);
	}
	VkBufferImageCopy copy{};
	copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
	copy.imageExtent = { size.width, size.height, 1 };
	vkCmdCopyImageToBuffer(cmd, g.engine->FrameImage(), VK_IMAGE_LAYOUT_GENERAL, d.buffer, 1, &copy);
	copy.bufferOffset = bytes;
	if (made)
		vkCmdCopyImageToBuffer(cmd, g.engine->Output(), VK_IMAGE_LAYOUT_GENERAL, d.buffer, 1, &copy);
	d.n = g_dumped++;
	d.full = true;
	d.made = made;
}

static void DumpWrite(VulkanContext *vulkan, int slot) {
	Dump &d = g_dump[slot];
	if (!d.full)
		return;
	d.full = false;
	const int w = vulkan->GetBackbufferWidth(), h = vulkan->GetBackbufferHeight();
	for (int i = 0; i < (d.made ? 2 : 1); i++) {
		char name[512];
		snprintf(name, sizeof(name), "%s/%02d%s.ppm", getenv("SX_FG_DUMP"), d.n, i ? "-generated" : "-game");
		FILE *f = fopen(name, "wb");
		if (!f)
			return;
		// The generated picture is RGBA, the game's as the swapchain.
		const bool bgr = i == 0 && vulkan->GetSwapchainFormat() == VK_FORMAT_B8G8R8A8_UNORM;
		fprintf(f, "P6 %d %d 255\n", w, h);
		const uint8_t *p = d.map + (size_t)i * w * h * 4;
		std::vector<uint8_t> rgb((size_t)w * h * 3);
		for (size_t k = 0; k < (size_t)w * h; k++) {
			rgb[k * 3] = p[k * 4 + (bgr ? 2 : 0)];
			rgb[k * 3 + 1] = p[k * 4 + 1];
			rgb[k * 3 + 2] = p[k * 4 + (bgr ? 0 : 2)];
		}
		fwrite(rgb.data(), 1, rgb.size(), f);
		fclose(f);
	}
}

static void DumpFree(VulkanContext *vulkan) {
	for (Dump &d : g_dump) {
		if (d.buffer)
			vkDestroyBuffer(vulkan->GetDevice(), d.buffer, nullptr);
		if (d.memory)
			vkFreeMemory(vulkan->GetDevice(), d.memory, nullptr);
		d = {};
	}
}
#else
static void DumpRecord(VulkanContext *, VkCommandBuffer, int, bool) {}
static void DumpWrite(VulkanContext *, int) {}
static void DumpFree(VulkanContext *) {}
#endif

static void WaitForSlot(VulkanContext *vulkan, int index) {
	Slot &slot = g.slots[index];
	if (!slot.pending)
		return;
	vkWaitForFences(vulkan->GetDevice(), 1, &slot.fence, VK_TRUE, UINT64_MAX);
	vkResetFences(vulkan->GetDevice(), 1, &slot.fence);
	slot.pending = false;
	DumpWrite(vulkan, index);
}

static void DropEngine(VulkanContext *vulkan) {
	if (g.builder.joinable())
		g.builder.join();
	for (int i = 0; i < SLOTS; i++)
		WaitForSlot(vulkan, i);
	g.engine.reset();
	g.building = Building::NO;
	g.mode = FrameGenMode::OFF;
	g.pacing = {};
	g.lastFlips = -1;
	g.reset = true;
	g.backlog = false;
}

static bool MakeSlots(VulkanContext *vulkan, size_t images) {
	if (g.haveSlots)
		return true;
	const VkDevice device = vulkan->GetDevice();
	const VkSemaphoreCreateInfo semaphore{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
	bool ok = true;
	for (Slot &slot : g.slots) {
		VkCommandPoolCreateInfo pool{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
		pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
		pool.queueFamilyIndex = vulkan->GetGraphicsQueueFamilyIndex();
		ok = ok && vkCreateCommandPool(device, &pool, nullptr, &slot.pool) == VK_SUCCESS;
		VkCommandBufferAllocateInfo alloc{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
		alloc.commandPool = slot.pool;
		alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		alloc.commandBufferCount = 1;
		ok = ok && vkAllocateCommandBuffers(device, &alloc, &slot.cmd) == VK_SUCCESS;
		const VkFenceCreateInfo fence{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
		ok = ok && vkCreateFence(device, &fence, nullptr, &slot.fence) == VK_SUCCESS;
		for (VkSemaphore &s : slot.acquired)
			ok = ok && vkCreateSemaphore(device, &semaphore, nullptr, &s) == VK_SUCCESS;
	}
	g.presentable.resize(images);
	for (VkSemaphore &s : g.presentable)
		ok = ok && vkCreateSemaphore(device, &semaphore, nullptr, &s) == VK_SUCCESS;
	g.haveSlots = true;
	return ok;
}

void Shutdown(VulkanContext *vulkan) {
	DropEngine(vulkan);
	DumpFree(vulkan);
	const VkDevice device = vulkan->GetDevice();
	for (Slot &slot : g.slots) {
		if (slot.pool)
			vkDestroyCommandPool(device, slot.pool, nullptr);
		if (slot.fence)
			vkDestroyFence(device, slot.fence, nullptr);
		for (VkSemaphore s : slot.acquired) {
			if (s)
				vkDestroySemaphore(device, s, nullptr);
		}
		slot = {};
	}
	for (VkSemaphore s : g.presentable) {
		if (s)
			vkDestroySemaphore(device, s, nullptr);
	}
	g.presentable.clear();
	g.haveSlots = false;
}

static const char *ModeName(FrameGenMode mode) { return mode == FrameGenMode::LSFG4 ? "Lossless 4.0" : "FSR 3"; }

// The passes take a while to compile, so the game goes on without them until they're there.
static void StartBuilding(VulkanContext *vulkan, FrameGenMode mode) {
	g.mode = mode;
	g.error.clear();
	g.engine.reset(mode == FrameGenMode::LSFG4 ? CreateLsfgEngine(g_losslessDll) : CreateFsr3Engine());
	g.building = Building::RUNNING;
	const uint32_t width = vulkan->GetBackbufferWidth(), height = vulkan->GetBackbufferHeight();
	const VkFormat format = vulkan->GetSwapchainFormat();
	g.builder = std::thread([=]() {
		SetCurrentThreadName("FrameGenBuild");
		const double start = time_now_d();
		const bool ok = g.engine->Create(vulkan, width, height, format, &g.error);
		if (ok)
			printf("[framegen] %s: ready for %ux%u in %.0f ms\n", ModeName(mode), width, height, (time_now_d() - start) * 1000.0);
		g.building = ok ? Building::READY : Building::FAILED;
	});
	SetStatus("Getting ready.");
}

static const char *StateText(pacer_state state) {
	switch (state) {
	case pacer_state::Warming: return "Waiting for the game to run steadily.";
	case pacer_state::NoRoom: return "Idle: the game is already as fast as the display. 60 fps games need a 120 Hz display.";
	case pacer_state::Unsteady: return "Idle: the game's frame rate isn't steady here.";
	case pacer_state::NotNominal: return "Idle while the game runs at another speed.";
	case pacer_state::Paused: return "Paused: it was slowing the game down.";
	case pacer_state::Generating: return "Working.";
	}
	return "";
}

static void ReportState() {
	if (g.pacing.take_event() == pacer_event::Paused)
		printf("[framegen] the game fell to %.0f%% speed: none for %.0f s\n", g.pacing.slow_speed(), g.pacing.pause_seconds());
	const pacer_state state = g.pacing.state();
	if (state != g.shownState || g.statsTime == 0.0) {
		g.shownState = state;
		printf("[framegen] %s (%.1f of the PSP's vblanks a frame, display %.2f Hz)\n", StateText(state), g.pacing.median_ticks(), g_displayHz.load());
		SetStatus(StateText(state));
	}
	const double now = time_now_d();
	if (g.statsTime == 0.0)
		g.statsTime = now;
	if (now - g.statsTime >= 30.0) {
		double mean = 0.0, most = 0.0;
		const bool timed = g.engine->TakeGpuTime(&mean, &most);
		if (g.generated)
			printf("[framegen] %llu frames of the game, %llu generated, GPU %.2f ms each (most %.2f)\n", (unsigned long long)g.gameFrames, (unsigned long long)g.generated, timed ? mean : 0.0, most);
		g.generated = g.gameFrames = 0;
		g.statsTime = now;
	}
}

static void ImageBarrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags srcStage, VkAccessFlags srcAccess, VkPipelineStageFlags dstStage, VkAccessFlags dstAccess) {
	VkImageMemoryBarrier barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
	barrier.srcAccessMask = srcAccess;
	barrier.dstAccessMask = dstAccess;
	barrier.oldLayout = from;
	barrier.newLayout = to;
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.image = image;
	barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
	vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

VkSemaphore BeforePresent(VulkanContext *vulkan, const std::vector<VkImage> &images, uint32_t image, VkSemaphore rendered, const FrameGenMark &mark) {
	timespec ts{};
	if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
		g_renderSeconds = ts.tv_sec + ts.tv_nsec * 1e-9;
	g_generating = g.building == Building::READY && mark.game && mark.mode == g.mode && g.pacing.state() == pacer_state::Generating;
	if (mark.mode != g.mode) {
		if (g.building == Building::RUNNING)
			return rendered;
		DropEngine(vulkan);
		SetStatus("");
		if (mark.mode != FrameGenMode::OFF && mark.game)
			StartBuilding(vulkan, mark.mode);
	}
	if (mark.mode == FrameGenMode::OFF || g.building == Building::NO || g.building == Building::RUNNING)
		return rendered;
	if (g.builder.joinable())
		g.builder.join();
	if (g.building == Building::FAILED) {
		if (!g.error.empty()) {
			printf("[framegen] %s doesn't work: %s\n", ModeName(g.mode), g.error.c_str());
			SetStatus("Doesn't work: " + g.error + ".");
			g.error.clear();
			g.engine.reset();
		}
		return rendered;
	}

	// A menu is on the screen, or the game's last picture again.
	if (!mark.game) {
		g.reset = true;
		g.lastFlips = -1;
		return rendered;
	}
	if (mark.flips == g.lastFlips) {
		g.presents++;
		return rendered;
	}
	// The first one, or a game that started over: a long wait.
	const uint32_t ticks = g.lastFlips < 0 || mark.vblanks <= g.lastVblanks ? pacer::kGapTicks + 1 : mark.vblanks - g.lastVblanks;
	g.lastFlips = mark.flips;
	g.lastVblanks = mark.vblanks;
	const ps5::framegen::pacer_decision decision = g.pacing.frame(ticks, g.presents, PSP_HZ, g_displayHz, time_now_d(), mark.speed, mark.nominal);
	g.presents = 1;
	ReportState();
	if (!decision.engaged) {
		g.reset = true;
		return rendered;
	}
	if (!MakeSlots(vulkan, images.size())) {
		g.error = "out of memory";
		g.building = Building::FAILED;
		return rendered;
	}

	const VkDevice device = vulkan->GetDevice();
	const int index = g.slot;
	g.slot = (g.slot + 1) % SLOTS;
	WaitForSlot(vulkan, index);
	Slot &slot = g.slots[index];
	vkResetCommandPool(device, slot.pool, 0);
	VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
	begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	if (vkBeginCommandBuffer(slot.cmd, &begin) != VK_SUCCESS)
		return rendered;

	const int width = vulkan->GetBackbufferWidth(), height = vulkan->GetBackbufferHeight();
	constexpr VkPipelineStageFlags TRANSFER = VK_PIPELINE_STAGE_TRANSFER_BIT;

	// The game's picture, as it is shown. The submit waits for it at the transfer stage.
	g.engine->Prepare(slot.cmd);
	ImageBarrier(slot.cmd, images[image], VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, TRANSFER, 0, TRANSFER, VK_ACCESS_TRANSFER_READ_BIT);
	// The frame before the last one may still be read by the passes of the last one.
	ImageBarrier(slot.cmd, g.engine->FrameImage(), VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | TRANSFER, 0, TRANSFER, VK_ACCESS_TRANSFER_WRITE_BIT);
	VkImageCopy copy{};
	copy.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
	copy.dstSubresource = copy.srcSubresource;
	copy.extent = { (uint32_t)width, (uint32_t)height, 1 };
	vkCmdCopyImage(slot.cmd, images[image], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g.engine->FrameImage(), VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
	ImageBarrier(slot.cmd, images[image], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, TRANSFER, 0, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
	ImageBarrier(slot.cmd, g.engine->FrameImage(), VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, TRANSFER, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | TRANSFER, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);

	const bool made = g.engine->Record(slot.cmd, decision.reset || g.reset);
	g.reset = false;
	DumpRecord(vulkan, slot.cmd, index, made);

	VkSemaphore waits[1 + MAX_PRESENTS] = { rendered };
	VkPipelineStageFlags stages[1 + MAX_PRESENTS] = { TRANSFER };
	VkSemaphore signals[1 + MAX_PRESENTS] = { g.presentable[image] };
	uint32_t shown[MAX_PRESENTS];
	uint32_t count = 0;
	// Every image was queued last time: one frame without, so that the queue gets shorter.
	if (made && !g.backlog) {
		for (uint32_t i = 0; i < std::min(decision.presents, MAX_PRESENTS); i++) {
			uint32_t target = 0;
			const double start = time_now_d();
			const VkResult res = vkAcquireNextImageKHR(device, vulkan->GetSwapchain(), 100000000ULL, slot.acquired[i], VK_NULL_HANDLE, &target);
			if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR)
				break;
			if (i == 0 && time_now_d() - start > 0.002)
				g.backlog = true;
			ImageBarrier(slot.cmd, images[target], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, TRANSFER, 0, TRANSFER, VK_ACCESS_TRANSFER_WRITE_BIT);
			VkImageBlit blit{};
			blit.srcSubresource = copy.srcSubresource;
			blit.dstSubresource = copy.srcSubresource;
			blit.srcOffsets[1] = { width, height, 1 };
			blit.dstOffsets[1] = { width, height, 1 };
			vkCmdBlitImage(slot.cmd, g.engine->Output(), VK_IMAGE_LAYOUT_GENERAL, images[target], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
			ImageBarrier(slot.cmd, images[target], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, TRANSFER, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
			shown[count] = target;
			count++;
			waits[count] = slot.acquired[i];
			stages[count] = TRANSFER;
			signals[count] = g.presentable[target];
		}
	} else {
		g.backlog = false;
	}
	vkEndCommandBuffer(slot.cmd);

	VkSubmitInfo submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
	submit.waitSemaphoreCount = 1 + count;
	submit.pWaitSemaphores = waits;
	submit.pWaitDstStageMask = stages;
	submit.commandBufferCount = 1;
	submit.pCommandBuffers = &slot.cmd;
	submit.signalSemaphoreCount = 1 + count;
	submit.pSignalSemaphores = signals;
	vulkan->LockQueue();
	const VkResult res = vkQueueSubmit(vulkan->GetGraphicsQueue(), 1, &submit, slot.fence);
	vulkan->UnlockQueue();
	_assert_msg_(res == VK_SUCCESS, "vkQueueSubmit failed (frame generation)! result=%s", VulkanResultToString(res));
	slot.pending = true;
	g.engine->Advance();
	g.gameFrames++;

	for (uint32_t i = 0; i < count; i++) {
		const VkSwapchainKHR swapchain = vulkan->GetSwapchain();
		VkPresentInfoKHR present{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
		present.swapchainCount = 1;
		present.pSwapchains = &swapchain;
		present.pImageIndices = &shown[i];
		present.waitSemaphoreCount = 1;
		present.pWaitSemaphores = &g.presentable[shown[i]];
		// What's wrong with the swapchain shows at the game's own present.
		vkQueuePresentKHR(vulkan->GetGraphicsQueue(), &present);
	}
	// Once, however often it's shown.
	if (count) {
		g.generated++;
		g_generated++;
	}
	return g.presentable[image];
}

}  // namespace SXFrameGen
