// Native test of glide3x/src/glide/texture_manager.cpp: the scenario of
// d2gs/documentation/d2gl-texture-atlas-test.c (which drives the released DLL), on the source.
// 400 live textures, mostly small, each in its own 64 KB block of Glide memory; every frame some
// move to new addresses or get new content ("churn"). After each frame, every draw's atlas slot
// must hold that draw's texture, which is what the GPU samples: a frame's uploads are applied
// before its draws. When getSubTextureInfo returns null, grTexSource leaves the previous draw's
// slot in place, so the draw samples that.
//
//   c++ -std=c++20 -O2 -Itests/atlas/stub -Id2gl/vendor/include -Iglide3x/src/glide \
//       tests/atlas/atlas-test.cpp glide3x/src/glide/texture_manager.cpp -o atlas-test
//   ./atlas-test frames draws churn seed
#include "pch.h"
#include "texture_manager.h"
#include <cstdio>
#include <cstdlib>

namespace d2gl {
AppStub App;
static std::map<uint64_t, uint32_t> slot_content;
static uint64_t slotKey(uint16_t tex_num, glm::vec<2, uint16_t> offset) { return ((uint64_t)tex_num << 32) | ((uint32_t)offset.x << 16) | offset.y; }
void CommandBuffer::textureUpdate(uint8_t* data, uint16_t tex_num, glm::vec<2, uint16_t>, glm::vec<2, uint16_t> offset)
{
	uint32_t content;
	memcpy(&content, data, 4);
	slot_content[slotKey(tex_num, offset)] = content;
}
}
using namespace d2gl;

static uint32_t rng;
static uint32_t rnd() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

struct Tex { int lod, block; uint32_t addr, content; };
enum { BLOCKS = 3 * 256, LIVE = 400, TEX_MEMORY = 16 << 20 };
static bool block_used[BLOCKS];
static void place(Tex& t)
{
	int b;
	do b = rnd() % BLOCKS; while (block_used[b]);
	block_used[b] = true;
	t.block = b;
	const int side = 1 << t.lod, room = (65536 - side * side) / 256 + 1;
	t.addr = (b / 256) * TEX_MEMORY + (b % 256) * 65536 + (rnd() % room) * 256; // tmu * GLIDE_TEX_MEMORY + offset
}

int main(int argc, char** argv)
{
	if (argc < 5) { fprintf(stderr, "usage: %s frames draws churn seed\n", argv[0]); return 2; }
	const int frames = atoi(argv[1]), draws = atoi(argv[2]), churn = atoi(argv[3]);
	rng = (uint32_t)atoi(argv[4]) | 1;

	App.context = std::make_unique<Context>();
	g_glide_texture.memory = new uint8_t[TEX_MEMORY * 3]();
	TextureManager tm({ { 256, 256 }, { 128, 154 }, { 64, 64 }, { 32, 32 }, { 16, 5 }, { 8, 1 } }); // as in Wrapper::Wrapper

	static const int lods[] = { 3, 3, 4, 4, 4, 5, 5, 6, 7, 8 };
	std::vector<Tex> live(LIVE);
	for (auto& t : live) { t.lod = lods[rnd() % 10]; place(t); t.content = 0; }

	uint32_t next_content = 1;
	uint64_t last_slot = ~0ull;
	long long total = 0, bad = 0, bad_frames = 0;
	int first_bad = -1;
	std::vector<std::pair<uint64_t, uint32_t>> frame_draws;
	for (int f = 1; f <= frames; f++) {
		for (int c = 0; c < churn; c++) {
			Tex& t = live[rnd() % LIVE];
			if (rnd() % 4) { block_used[t.block] = false; place(t); }
			t.content = 0;
		}
		frame_draws.clear();
		for (int d = 0; d < draws; d++) {
			Tex& t = live[rnd() % LIVE];
			const uint16_t side = 1 << t.lod;
			if (!t.content) { // grTexDownloadMipMap: copy + hash
				t.content = next_content++;
				for (int i = 0; i < side * side; i += 4)
					memcpy(g_glide_texture.memory + t.addr + i, &t.content, 4);
				g_glide_texture.hash[t.addr] = t.content;
			}
			if (const auto info = tm.getSubTextureInfo(t.addr, side, side, side, f)) // grTexSource
				last_slot = slotKey(info->tex_num, info->offset);
			frame_draws.push_back({ last_slot, t.content });
		}
		int fb = 0;
		for (auto& d : frame_draws) {
			total++;
			const auto it = slot_content.find(d.first);
			if (it == slot_content.end() || it->second != d.second) { bad++; fb++; }
		}
		if (fb) { bad_frames++; if (first_bad < 0) first_bad = f; }
	}
	printf("RESULT draws %lld wrong %lld frames_with_wrong %lld first_wrong_frame %d\n", total, bad, bad_frames, first_bad);
	return bad ? 1 : 0;
}
