// Stand-in for d2gl/src/pch.h: just enough of App and the command buffer for
// glide3x/src/glide/texture_manager.cpp, which atlas-test.cpp compiles natively.
#pragma once
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>
#include <glm/glm.hpp>

namespace d2gl {
struct CommandBuffer {
	void textureUpdate(uint8_t* data, uint16_t tex_num, glm::vec<2, uint16_t> size, glm::vec<2, uint16_t> offset);
};
struct Context {
	CommandBuffer command_buffer;
	CommandBuffer* getCommandBuffer() { return &command_buffer; }
};
struct AppStub {
	std::unique_ptr<Context> context;
};
extern AppStub App;
}
