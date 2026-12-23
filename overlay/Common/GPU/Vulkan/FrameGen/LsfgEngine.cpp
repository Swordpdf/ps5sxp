// PS5SXP: Lossless Scaling's frame generation (LSFG 4.0), with the shaders of the player's own Lossless.dll (LsfgShaders.h).
// The passes come from assets/framegen: which shader, how large, and the images each one reads and writes.
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstring>
#include <map>
#include <pthread.h>
#include <sstream>
#include <vector>

#include "Common/Data/Encoding/Compression.h"
#include "Common/File/VFS/VFS.h"
#include "Common/GPU/Vulkan/FrameGen/LsfgShaders.h"
#include "Common/GPU/Vulkan/FrameGen/SXFrameGen.h"
#include "Common/GPU/Vulkan/VulkanContext.h"
#include "Common/StringUtils.h"

using namespace PPSSPP_VK;

namespace {

class LsfgEngine : public FrameGenEngine {
public:
	explicit LsfgEngine(const std::string &dll) : dll_(dll) {}
	~LsfgEngine() override;

	bool Create(VulkanContext *vulkan, uint32_t width, uint32_t height, VkFormat format, std::string *error) override;
	void Prepare(VkCommandBuffer cmd) override;
	VkImage FrameImage() override { return images_[newer_[state_]].image; }
	bool Record(VkCommandBuffer cmd, bool reset) override;
	VkImage Output() override { return images_[added_].image; }
	void Advance() override { state_ ^= 1; }
	bool TakeGpuTime(double *meanMs, double *maxMs) override;

private:
	struct Image {
		std::string name;
		VkFormat format;
		uint32_t w, h;
		VkImage image = VK_NULL_HANDLE;
		VkImageView view = VK_NULL_HANDLE;
	};
	struct Bind { int number; enum { BLOCK, READ, WRITE } kind; int image; int sampler; };
	struct Pass {
		int shader;
		uint32_t x, y;
		std::vector<Bind> binds;
		VkDescriptorSet set = VK_NULL_HANDLE;
		bool barrier = false;
	};
	struct Shader {
		VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
		VkPipelineLayout layout = VK_NULL_HANDLE;
		VkPipeline pipeline = VK_NULL_HANDLE;
	};
	enum { REAL, ADDED };

	bool CreateHere();
	bool ReadPasses();
	bool MakeImages();
	bool MakeShaders();
	bool MakeSets();
	void Run(VkCommandBuffer cmd, const std::vector<Pass> &passes);
	bool Check(VkResult result, const char *what) {
		if (result != VK_SUCCESS)
			*error_ = StringFromFormat("%s: %s", what, VulkanResultToString(result));
		return result == VK_SUCCESS;
	}

	static constexpr int TIMES = 8;

	std::string dll_;
	std::string *error_ = nullptr;
	VulkanContext *vulkan_ = nullptr;
	VkDevice device_ = VK_NULL_HANDLE;
	uint32_t width_ = 0, height_ = 0;
	VkFormat format_ = VK_FORMAT_UNDEFINED;

	std::vector<Image> images_;
	int newer_[2] = { -1, -1 };  // the last two pictures, in turn
	int added_ = -1;
	int state_ = 0;
	std::vector<Pass> passes_[2][2];  // REAL or ADDED, and the state
	std::map<int, Shader> shaders_;
	std::vector<uint8_t> block_;
	VkSampler samplers_[4]{};
	VkDeviceMemory memory_ = VK_NULL_HANDLE, blockMemory_ = VK_NULL_HANDLE;
	VkBuffer blockBuffer_ = VK_NULL_HANDLE;
	VkDescriptorPool pool_ = VK_NULL_HANDLE;
	bool prepared_ = false;

	VkQueryPool times_ = VK_NULL_HANDLE;
	uint64_t recorded_ = 0;
	double timeSum_ = 0.0, timeMost_ = 0.0;
	int timeCount_ = 0;
};

LsfgEngine::~LsfgEngine() {
	if (!device_)
		return;
	for (Image &image : images_) {
		if (image.view)
			vkDestroyImageView(device_, image.view, nullptr);
		if (image.image)
			vkDestroyImage(device_, image.image, nullptr);
	}
	for (auto &[id, shader] : shaders_) {
		if (shader.pipeline)
			vkDestroyPipeline(device_, shader.pipeline, nullptr);
		if (shader.layout)
			vkDestroyPipelineLayout(device_, shader.layout, nullptr);
		if (shader.setLayout)
			vkDestroyDescriptorSetLayout(device_, shader.setLayout, nullptr);
	}
	for (VkSampler sampler : samplers_) {
		if (sampler)
			vkDestroySampler(device_, sampler, nullptr);
	}
	if (pool_)
		vkDestroyDescriptorPool(device_, pool_, nullptr);
	if (blockBuffer_)
		vkDestroyBuffer(device_, blockBuffer_, nullptr);
	if (blockMemory_)
		vkFreeMemory(device_, blockMemory_, nullptr);
	if (memory_)
		vkFreeMemory(device_, memory_, nullptr);
	if (times_)
		vkDestroyQueryPool(device_, times_, nullptr);
}

bool LsfgEngine::Create(VulkanContext *vulkan, uint32_t width, uint32_t height, VkFormat format, std::string *error) {
	vulkan_ = vulkan;
	device_ = vulkan->GetDevice();
	width_ = width;
	height_ = height;
	format_ = format;
	error_ = error;
	// The compilers want more stack than a thread may get by default.
	struct Call { LsfgEngine *engine; bool ok; } call{ this, false };
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, 8 * 1024 * 1024);
	pthread_t thread;
	const int res = pthread_create(&thread, &attr, [](void *p) -> void * {
		((Call *)p)->ok = ((Call *)p)->engine->CreateHere();
		return nullptr;
	}, &call);
	pthread_attr_destroy(&attr);
	if (res != 0) {
		*error = "no thread";
		return false;
	}
	pthread_join(thread, nullptr);
	return call.ok;
}

bool LsfgEngine::CreateHere() {
	return ReadPasses() && MakeImages() && MakeShaders() && MakeSets();
}

bool LsfgEngine::ReadPasses() {
	size_t size = 0;
	const std::string name = StringFromFormat("framegen/lsfg4-%ux%u.gz", width_, height_);
	uint8_t *data = g_VFS.ReadFile(name, &size);
	if (!data) {
		*error_ = StringFromFormat("it works at 1080p, 1440p and 4K, not at %ux%u", width_, height_);
		return false;
	}
	std::string text;
	const bool unpacked = decompress_string(std::string((const char *)data, size), &text);
	delete[] data;
	std::map<std::string, int> imageAt;
	std::vector<Pass> *list = nullptr;
	bool ended = false, ok = unpacked;
	int phase = -1;
	std::istringstream lines(text);
	std::string line;
	while (ok && std::getline(lines, line)) {
		std::istringstream in(line);
		std::string key;
		if (!(in >> key) || key[0] == '#')
			continue;
		if (key == "block") {
			std::string hex, word;
			in >> hex >> word >> phase;
			for (size_t i = 0; i + 1 < hex.size(); i += 2)
				block_.push_back((uint8_t)strtoul(hex.substr(i, 2).c_str(), nullptr, 16));
			ok = phase >= 0 && phase + 4 <= (int)block_.size();
		} else if (key == "image") {
			Image image;
			std::string format, role;
			in >> image.name >> format >> image.w >> image.h >> role;
			image.format = format == "rgba8" ? VK_FORMAT_R8G8B8A8_UNORM : format == "r8" ? VK_FORMAT_R8_UNORM : format == "r16f" ? VK_FORMAT_R16_SFLOAT :
				format == "rg16f" ? VK_FORMAT_R16G16_SFLOAT : format == "rgba16f" ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_UNDEFINED;
			ok = !in.fail() && image.format != VK_FORMAT_UNDEFINED && image.w && image.h;
			const int index = (int)images_.size();
			if (role == "newer" || role == "older") {
				image.format = format_;  // They're copies of the screen's.
				newer_[role == "older"] = index;
			} else if (role == "added") {
				added_ = index;
			}
			imageAt[image.name] = index;
			images_.push_back(image);
		} else if (key == "list") {
			std::string kind;
			int state = -1;
			in >> kind >> state;
			ok = (state == 0 || state == 1) && (kind == "real" || kind == "added");
			if (ok)
				list = &passes_[kind == "added" ? ADDED : REAL][state];
		} else if (key == "pass") {
			Pass pass;
			char s;
			in >> s >> pass.shader >> pass.x >> pass.y;
			ok = list && !in.fail();
			if (ok)
				list->push_back(pass);
		} else if (key == "bind") {
			Bind bind{};
			std::string kind, image, edge, filter;
			in >> bind.number >> kind;
			bind.kind = kind == "read" ? Bind::READ : kind == "write" ? Bind::WRITE : Bind::BLOCK;
			ok = list && !list->empty() && !in.fail();
			if (bind.kind != Bind::BLOCK) {
				in >> image;
				if (bind.kind == Bind::READ)
					in >> edge >> filter;
				ok = ok && imageAt.count(image);
				if (ok)
					bind.image = imageAt[image];
				bind.sampler = (edge == "zero" ? 1 : 0) | (filter == "nearest" ? 2 : 0);
			}
			if (ok)
				list->back().binds.push_back(bind);
		} else if (key == "end") {
			ended = true;
		}
	}
	ok = ok && ended && newer_[0] >= 0 && newer_[1] >= 0 && added_ >= 0;
	for (int i = 0; i < 4 && ok; i++)
		ok = !passes_[i / 2][i % 2].empty();
	if (!ok) {
		*error_ = "its list of passes can't be read";
		return false;
	}
	const float half = 0.5f;
	memcpy(block_.data() + phase, &half, 4);

	// The passes name the last picture and the one before. Those two change places from one frame to the next.
	for (int kind = 0; kind < 2; kind++) {
		for (Pass &pass : passes_[kind][1]) {
			for (Bind &bind : pass.binds) {
				if (bind.kind != Bind::BLOCK && (bind.image == newer_[0] || bind.image == newer_[1]))
					bind.image = bind.image == newer_[0] ? newer_[1] : newer_[0];
			}
		}
		// A pass waits for the ones before it when it uses what they wrote, or writes what they read.
		for (int state = 0; state < 2; state++) {
			std::vector<bool> read(images_.size()), written(images_.size());
			for (Pass &pass : passes_[kind][state]) {
				for (const Bind &bind : pass.binds) {
					if (bind.kind != Bind::BLOCK && (written[bind.image] || (bind.kind == Bind::WRITE && read[bind.image])))
						pass.barrier = true;
				}
				if (pass.barrier) {
					std::fill(read.begin(), read.end(), false);
					std::fill(written.begin(), written.end(), false);
				}
				for (const Bind &bind : pass.binds) {
					if (bind.kind != Bind::BLOCK)
						(bind.kind == Bind::WRITE ? written : read)[bind.image] = true;
				}
			}
		}
	}
	return true;
}

bool LsfgEngine::MakeImages() {
	std::vector<bool> stored(images_.size());
	for (auto &kind : passes_) {
		for (auto &list : kind) {
			for (const Pass &pass : list) {
				for (const Bind &bind : pass.binds) {
					if (bind.kind == Bind::WRITE)
						stored[bind.image] = true;
				}
			}
		}
	}
	std::vector<VkDeviceSize> places;
	VkDeviceSize total = 0;
	uint32_t types = ~0u;
	for (size_t i = 0; i < images_.size(); i++) {
		Image &image = images_[i];
		VkImageCreateInfo info{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
		info.imageType = VK_IMAGE_TYPE_2D;
		info.format = image.format;
		info.extent = { image.w, image.h, 1 };
		info.mipLevels = 1;
		info.arrayLayers = 1;
		info.samples = VK_SAMPLE_COUNT_1_BIT;
		info.tiling = VK_IMAGE_TILING_OPTIMAL;
		info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | (stored[i] ? VK_IMAGE_USAGE_STORAGE_BIT : 0);
		if (!Check(vkCreateImage(device_, &info, nullptr, &image.image), "image"))
			return false;
		VkMemoryRequirements req;
		vkGetImageMemoryRequirements(device_, image.image, &req);
		total = (total + req.alignment - 1) & ~(req.alignment - 1);
		places.push_back(total);
		total += req.size;
		types &= req.memoryTypeBits;
	}
	VkMemoryAllocateInfo alloc{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
	alloc.allocationSize = total;
	if (!vulkan_->MemoryTypeFromProperties(types, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &alloc.memoryTypeIndex)) {
		*error_ = "no memory for its images";
		return false;
	}
	if (!Check(vkAllocateMemory(device_, &alloc, nullptr, &memory_), "memory"))
		return false;
	for (size_t i = 0; i < images_.size(); i++) {
		Image &image = images_[i];
		if (!Check(vkBindImageMemory(device_, image.image, memory_, places[i]), "image memory"))
			return false;
		VkImageViewCreateInfo view{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
		view.image = image.image;
		view.viewType = VK_IMAGE_VIEW_TYPE_2D;
		view.format = image.format;
		view.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		if (!Check(vkCreateImageView(device_, &view, nullptr, &image.view), "image view"))
			return false;
	}
	return true;
}

bool LsfgEngine::MakeShaders() {
	std::map<int, std::string> glsl;
	if (!LsfgReadDll(dll_, &glsl, error_))
		return false;
	for (auto &kind : passes_) {
		for (const Pass &pass : kind[0]) {
			if (shaders_.count(pass.shader))
				continue;
			Shader &shader = shaders_[pass.shader];
			std::vector<VkDescriptorSetLayoutBinding> bindings;
			for (const Bind &bind : pass.binds) {
				VkDescriptorSetLayoutBinding b{};
				b.binding = bind.number;
				b.descriptorType = bind.kind == Bind::BLOCK ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : bind.kind == Bind::READ ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
				b.descriptorCount = 1;
				b.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
				bindings.push_back(b);
			}
			VkDescriptorSetLayoutCreateInfo set{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
			set.bindingCount = (uint32_t)bindings.size();
			set.pBindings = bindings.data();
			if (!Check(vkCreateDescriptorSetLayout(device_, &set, nullptr, &shader.setLayout), "set layout"))
				return false;
			VkPipelineLayoutCreateInfo layout{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
			layout.setLayoutCount = 1;
			layout.pSetLayouts = &shader.setLayout;
			if (!Check(vkCreatePipelineLayout(device_, &layout, nullptr, &shader.layout), "pipeline layout"))
				return false;

			std::vector<uint32_t> spirv;
			std::string message;
			if (!GLSLtoSPV(VK_SHADER_STAGE_COMPUTE_BIT, glsl[pass.shader].c_str(), GLSLVariant::VULKAN, spirv, &message)) {
				*error_ = StringFromFormat("shader %d doesn't compile", pass.shader);
				return false;
			}
			VkShaderModule module;
			if (!vulkan_->CreateShaderModule(spirv, &module, "lsfg")) {
				*error_ = StringFromFormat("shader %d", pass.shader);
				return false;
			}
			VkComputePipelineCreateInfo pipeline{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
			pipeline.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
			pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
			pipeline.stage.module = module;
			pipeline.stage.pName = "main";
			pipeline.layout = shader.layout;
			const VkResult res = vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &shader.pipeline);
			vkDestroyShaderModule(device_, module, nullptr);
			if (!Check(res, "pipeline"))
				return false;
		}
	}
	return true;
}

bool LsfgEngine::MakeSets() {
	for (int i = 0; i < 4; i++) {
		VkSamplerCreateInfo info{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
		info.magFilter = info.minFilter = i & 2 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
		info.addressModeU = info.addressModeV = info.addressModeW = i & 1 ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		info.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
		if (!Check(vkCreateSampler(device_, &info, nullptr, &samplers_[i]), "sampler"))
			return false;
	}

	VkBufferCreateInfo buffer{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
	buffer.size = block_.size();
	buffer.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
	if (!Check(vkCreateBuffer(device_, &buffer, nullptr, &blockBuffer_), "buffer"))
		return false;
	VkMemoryRequirements req;
	vkGetBufferMemoryRequirements(device_, blockBuffer_, &req);
	VkMemoryAllocateInfo alloc{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
	alloc.allocationSize = req.size;
	void *map = nullptr;
	if (!vulkan_->MemoryTypeFromProperties(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &alloc.memoryTypeIndex) ||
		vkAllocateMemory(device_, &alloc, nullptr, &blockMemory_) != VK_SUCCESS || vkBindBufferMemory(device_, blockBuffer_, blockMemory_, 0) != VK_SUCCESS ||
		vkMapMemory(device_, blockMemory_, 0, VK_WHOLE_SIZE, 0, &map) != VK_SUCCESS) {
		*error_ = "no memory for its constants";
		return false;
	}
	memcpy(map, block_.data(), block_.size());
	vkUnmapMemory(device_, blockMemory_);

	uint32_t sets = 0, counts[3]{};
	for (auto &kind : passes_) {
		for (auto &list : kind) {
			sets += (uint32_t)list.size();
			for (const Pass &pass : list) {
				for (const Bind &bind : pass.binds)
					counts[bind.kind]++;
			}
		}
	}
	const VkDescriptorPoolSize sizes[3] = {
		{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, std::max(counts[Bind::BLOCK], 1u) },
		{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, std::max(counts[Bind::READ], 1u) },
		{ VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, std::max(counts[Bind::WRITE], 1u) },
	};
	VkDescriptorPoolCreateInfo pool{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
	pool.maxSets = sets;
	pool.poolSizeCount = 3;
	pool.pPoolSizes = sizes;
	if (!Check(vkCreateDescriptorPool(device_, &pool, nullptr, &pool_), "descriptor pool"))
		return false;
	const VkDescriptorBufferInfo block{ blockBuffer_, 0, VK_WHOLE_SIZE };
	for (auto &kind : passes_) {
		for (auto &list : kind) {
			for (Pass &pass : list) {
				VkDescriptorSetAllocateInfo set{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
				set.descriptorPool = pool_;
				set.descriptorSetCount = 1;
				set.pSetLayouts = &shaders_[pass.shader].setLayout;
				if (!Check(vkAllocateDescriptorSets(device_, &set, &pass.set), "descriptor set"))
					return false;
				std::vector<VkDescriptorImageInfo> infos(pass.binds.size());
				std::vector<VkWriteDescriptorSet> writes(pass.binds.size());
				for (size_t i = 0; i < pass.binds.size(); i++) {
					const Bind &bind = pass.binds[i];
					VkWriteDescriptorSet &w = writes[i];
					w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
					w.dstSet = pass.set;
					w.dstBinding = bind.number;
					w.descriptorCount = 1;
					if (bind.kind == Bind::BLOCK) {
						w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
						w.pBufferInfo = &block;
						continue;
					}
					w.descriptorType = bind.kind == Bind::READ ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
					infos[i] = { bind.kind == Bind::READ ? samplers_[bind.sampler] : VK_NULL_HANDLE, images_[bind.image].view, VK_IMAGE_LAYOUT_GENERAL };
					w.pImageInfo = &infos[i];
				}
				vkUpdateDescriptorSets(device_, (uint32_t)writes.size(), writes.data(), 0, nullptr);
			}
		}
	}

	VkQueryPoolCreateInfo times{ VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
	times.queryType = VK_QUERY_TYPE_TIMESTAMP;
	times.queryCount = TIMES * 2;
	return Check(vkCreateQueryPool(device_, &times, nullptr, &times_), "query pool");
}

void LsfgEngine::Prepare(VkCommandBuffer cmd) {
	if (prepared_)
		return;
	prepared_ = true;
	std::vector<VkImageMemoryBarrier> barriers;
	for (const Image &image : images_) {
		VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
		b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
		b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
		b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		b.image = image.image;
		b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		barriers.push_back(b);
	}
	vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
		0, nullptr, 0, nullptr, (uint32_t)barriers.size(), barriers.data());
}

static void Wait(VkCommandBuffer cmd, VkPipelineStageFlags from, VkAccessFlags wrote, VkPipelineStageFlags to, VkAccessFlags uses) {
	VkMemoryBarrier barrier{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
	barrier.srcAccessMask = wrote;
	barrier.dstAccessMask = uses;
	vkCmdPipelineBarrier(cmd, from, to, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

constexpr VkPipelineStageFlags COMPUTE = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, TRANSFER = VK_PIPELINE_STAGE_TRANSFER_BIT;
constexpr VkAccessFlags SHADER_ALL = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;

void LsfgEngine::Run(VkCommandBuffer cmd, const std::vector<Pass> &passes) {
	int bound = -1;
	for (const Pass &pass : passes) {
		if (pass.barrier)
			Wait(cmd, COMPUTE, VK_ACCESS_SHADER_WRITE_BIT, COMPUTE, SHADER_ALL);
		const Shader &shader = shaders_[pass.shader];
		if (pass.shader != bound)
			vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, shader.pipeline);
		bound = pass.shader;
		vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, shader.layout, 0, 1, &pass.set, 0, nullptr);
		vkCmdDispatch(cmd, pass.x, pass.y, 1);
	}
}

bool LsfgEngine::Record(VkCommandBuffer cmd, bool reset) {
	const uint32_t query = (uint32_t)(recorded_ % TIMES) * 2;
	if (recorded_ >= TIMES) {
		uint64_t at[2]{};
		if (vkGetQueryPoolResults(device_, times_, query, 2, sizeof(at), at, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && at[1] >= at[0]) {
			const double ms = (double)(at[1] - at[0]) * vulkan_->GetPhysicalDeviceProperties().properties.limits.timestampPeriod / 1e6;
			timeSum_ += ms;
			timeMost_ = std::max(timeMost_, ms);
			timeCount_++;
		}
	}
	recorded_++;
	vkCmdResetQueryPool(cmd, times_, query, 2);
	vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, times_, query);

	// What the frame before left.
	Wait(cmd, COMPUTE | TRANSFER, VK_ACCESS_SHADER_WRITE_BIT, COMPUTE | TRANSFER, SHADER_ALL | VK_ACCESS_TRANSFER_WRITE_BIT);
	if (reset) {
		const VkClearColorValue none{};
		const VkImageSubresourceRange all{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		for (const Image &image : images_) {
			if (image.image != FrameImage())
				vkCmdClearColorImage(cmd, image.image, VK_IMAGE_LAYOUT_GENERAL, &none, 1, &all);
		}
		Wait(cmd, TRANSFER, VK_ACCESS_TRANSFER_WRITE_BIT, COMPUTE, SHADER_ALL);
	}
	Run(cmd, passes_[REAL][state_]);
	if (!reset) {
		Wait(cmd, COMPUTE, VK_ACCESS_SHADER_WRITE_BIT, COMPUTE, SHADER_ALL);
		Run(cmd, passes_[ADDED][state_]);
		Wait(cmd, COMPUTE, VK_ACCESS_SHADER_WRITE_BIT, TRANSFER, VK_ACCESS_TRANSFER_READ_BIT);
	}
	vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, times_, query + 1);
	return !reset;
}

bool LsfgEngine::TakeGpuTime(double *meanMs, double *maxMs) {
	if (!timeCount_)
		return false;
	*meanMs = timeSum_ / timeCount_;
	*maxMs = timeMost_;
	timeSum_ = timeMost_ = 0.0;
	timeCount_ = 0;
	return true;
}

}  // namespace

FrameGenEngine *CreateLsfgEngine(const std::string &dll) { return new LsfgEngine(dll); }
