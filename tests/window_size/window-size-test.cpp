// Checks the window and viewport sizes of window_size.h (ESR window_game_aspect):
//   - the window has the game's aspect, keeps the configured height when it fits the screen,
//     and never gets bigger than the screen
//   - the game then fills that window: no black bars (viewport = window, offset 0)
//   - for any window, the viewport fits inside, is centred and keeps the game's aspect
// Upstream's truncating viewport is run through the same windows to show the line it left.
// Native Linux: clang++ -std=c++20 -Id2gl/src -Id2gl/vendor/include window-size-test.cpp

#include "window_size.h"

#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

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
	// SGD2FreeRes's ESR list, D2's own, and other aspects
	std::vector<glm::uvec2> games = {
		{ 640, 480 }, { 800, 600 }, { 1024, 768 }, { 856, 480 }, { 1068, 600 }, { 1280, 720 },
		{ 1344, 700 }, { 1600, 900 }, { 1920, 1080 }, { 1440, 600 }, { 1280, 800 }, { 1280, 1024 },
	};
	std::vector<glm::uvec2> screens = {
		{ 1280, 1024 }, { 1366, 768 }, { 1600, 900 }, { 1920, 1080 }, { 1920, 1200 },
		{ 2560, 1080 }, { 2560, 1440 }, { 3440, 1440 }, { 3840, 2160 }, { 5120, 1440 },
	};

	// the cases from the feature request: a 1024x768 window
	struct Known {
		glm::uvec2 game, window;
	} known[] = {
		{ { 800, 600 }, { 1024, 768 } },
		{ { 640, 480 }, { 1024, 768 } },
		{ { 1068, 600 }, { 1367, 768 } },
		{ { 1280, 720 }, { 1365, 768 } },
		{ { 856, 480 }, { 1370, 768 } },
	};
	for (const auto& k : known) {
		const auto w = gameAspectWindowSize({ 1024, 768 }, k.game, { 1920, 1080 });
		CHECK(w == k.window, "%ux%u game: window %ux%u, expected %ux%u", k.game.x, k.game.y, w.x, w.y, k.window.x, k.window.y);
		CHECK(fills(fitViewport(w, k.game), w), "%ux%u game: bars in %ux%u", k.game.x, k.game.y, w.x, w.y);
	}

	// too wide for the screen: shrinks with the aspect
	{
		const auto w = gameAspectWindowSize({ 1920, 1080 }, { 1068, 600 }, { 1920, 1080 });
		CHECK(w == glm::uvec2(1920, 1079), "1068x600 at 1080 on 1920x1080: %ux%u", w.x, w.y);
	}
	// no game size yet: the configured size
	CHECK(gameAspectWindowSize({ 1024, 768 }, { 0, 0 }, { 1920, 1080 }) == glm::uvec2(1024, 768), "no game size");

	long cases = 0, bars = 0, upstream_bars = 0;
	for (const auto& game : games) {
		for (const auto& screen : screens) {
			for (uint32_t height = 600; height <= 2160; height++) {
				const glm::uvec2 configured = { 1024, height };
				const auto w = gameAspectWindowSize(configured, game, screen);
				cases++;

				CHECK(w.x <= screen.x && w.y <= screen.y, "%ux%u in %ux%u: window %ux%u bigger than the screen", game.x, game.y, screen.x, screen.y, w.x, w.y);
				CHECK(w.y <= height, "height %u grew to %u", height, w.y);

				const bool fits = height <= screen.y && std::lround(height * (double)game.x / game.y) <= screen.x;
				if (fits)
					CHECK(w.y == height, "%ux%u in %ux%u: height %u not kept (%u)", game.x, game.y, screen.x, screen.y, height, w.y);
				else
					CHECK(w.x == screen.x || w.y == screen.y, "%ux%u in %ux%u, height %u: shrunk to %ux%u, not to the screen", game.x, game.y, screen.x, screen.y, height, w.x, w.y);

				const auto vp = fitViewport(w, game);
				if (!fills(vp, w))
					bars++;
				CHECK(fills(vp, w), "%ux%u in window %ux%u: viewport %ux%u at %d,%d", game.x, game.y, w.x, w.y, vp.size.x, vp.size.y, vp.offset.x, vp.offset.y);

				if (!fills(upstreamViewport(w, game), w))
					upstream_bars++;
			}
		}
	}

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

	printf("game-aspect windows: %ld cases, black bars: %ld (upstream's viewport: %ld)\n", cases, bars, upstream_bars);
	printf("random windows: %ld cases\n", random_cases);
	if (failures) {
		printf("%d FAILED\n", failures);
		return 1;
	}
	printf("all passed\n");
	return 0;
}
