// Checks the viewport of window_size.h: for any window it fits inside, is centred, keeps the
// game's aspect and fills one side; a window of the game's aspect is filled (no black line).
// Upstream's truncating viewport is run through windows of the game's aspect to show the line.
// Native Linux: clang++ -std=c++20 -Id2gl/src -Id2gl/vendor/include window-size-test.cpp

#include "window_size.h"

#include <cstdio>
#include <cstdlib>
#include <random>

using namespace d2gl::win32;

static int failures = 0;

#define CHECK(cond, ...)                                    \
	do {                                                    \
		if (!(cond)) {                                      \
			if (failures < 20) {                            \
				printf("FAIL %s:%d: ", __FILE__, __LINE__); \
				printf(__VA_ARGS__);                        \
				printf("\n");                               \
			}                                               \
			failures++;                                     \
		}                                                   \
	} while (0)

// upstream setWindowMetrics (D2GL 1.3.3)
static Viewport upstreamViewport(glm::uvec2 window, glm::uvec2 game)
{
	Viewport vp;
	vp.size.x = window.x;
	vp.size.y = (uint32_t)(((float)game.y / game.x) * window.x);
	if (vp.size.y > window.y) {
		vp.size.x = (uint32_t)(((float)game.x / game.y) * window.y);
		vp.size.y = window.y;
	}
	vp.offset.x = window.x / 2 - vp.size.x / 2;
	vp.offset.y = window.y / 2 - vp.size.y / 2;
	return vp;
}

static bool fills(const Viewport& vp, glm::uvec2 window) { return vp.size == window && vp.offset == glm::ivec2(0, 0); }

// The viewport is within one pixel of the game's aspect: it is the rounded size of an exact fit.
static bool keepsAspect(const Viewport& vp, glm::uvec2 game)
{
	const double a = (double)game.x / game.y;
	return std::abs(vp.size.x - vp.size.y * a) <= 0.5 + 1e-9 || std::abs(vp.size.y - vp.size.x / a) <= 0.5 + 1e-9;
}

int main()
{
	// windows of the game's aspect (width = height * aspect, rounded): the game fills them
	const glm::uvec2 games[] = { { 640, 480 }, { 800, 600 }, { 856, 480 }, { 1068, 600 }, { 1280, 720 }, { 1344, 700 }, { 1440, 600 }, { 1280, 1024 } };
	long cases = 0, bars = 0, upstream_bars = 0;
	for (const auto& game : games) {
		for (uint32_t height = 600; height <= 2160; height++) {
			const glm::uvec2 w = { (uint32_t)std::lround(height * (double)game.x / game.y), height };
			const auto vp = fitViewport(w, game);
			cases++;
			if (!fills(vp, w))
				bars++;
			CHECK(fills(vp, w), "%ux%u in window %ux%u: viewport %ux%u at %d,%d", game.x, game.y, w.x, w.y, vp.size.x, vp.size.y, vp.offset.x, vp.offset.y);
			if (!fills(upstreamViewport(w, game), w))
				upstream_bars++;
		}
	}
	CHECK(upstreamViewport({ 1367, 768 }, { 1068, 600 }).size == glm::uvec2(1367, 767), "upstream 1068x600 in 1367x768");

	// any window (fullscreen, or window_game_aspect off): inside, centred, game's aspect, one side filled
	std::mt19937 rng(1);
	std::uniform_int_distribution<uint32_t> wd(800, 5120), hd(600, 2880), gw(640, 2560), gh(480, 1440);
	const long random_cases = 2000000;
	for (long i = 0; i < random_cases; i++) {
		const glm::uvec2 window = { wd(rng), hd(rng) }, game = { gw(rng), gh(rng) };
		const auto vp = fitViewport(window, game);
		CHECK(vp.size.x <= window.x && vp.size.y <= window.y, "viewport %ux%u outside %ux%u", vp.size.x, vp.size.y, window.x, window.y);
		CHECK(vp.size.x == window.x || vp.size.y == window.y, "viewport %ux%u fills no side of %ux%u", vp.size.x, vp.size.y, window.x, window.y);
		CHECK(keepsAspect(vp, game), "viewport %ux%u for game %ux%u", vp.size.x, vp.size.y, game.x, game.y);
		const int dx = (int)(window.x - vp.size.x) - 2 * vp.offset.x, dy = (int)(window.y - vp.size.y) - 2 * vp.offset.y;
		CHECK(vp.offset.x >= 0 && vp.offset.y >= 0 && dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1, "not centred: %ux%u at %d,%d in %ux%u", vp.size.x, vp.size.y, vp.offset.x, vp.offset.y, window.x, window.y);
	}

	printf("windows of the game's aspect: %ld cases, black bars: %ld (upstream's viewport: %ld)\n", cases, bars, upstream_bars);
	printf("random windows: %ld cases\n", random_cases);
	if (failures) {
		printf("%d FAILED\n", failures);
		return 1;
	}
	printf("all passed\n");
	return 0;
}
