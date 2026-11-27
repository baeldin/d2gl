// Checks the window and viewport sizes of window_size.h (ESR window_game_aspect):
//   - the window has the game's aspect, keeps the configured height when it fits the screen,
//     and never gets bigger than the screen
//   - the game then fills that window: no black bars (viewport = window, offset 0)
//   - for any window, the viewport fits inside, is centred and keeps the game's aspect
// Upstream's truncating viewport is run through the same windows to show the line it left.
// Resizing by the user (window_resizable):
//   - the limits keep the aspect, are at least 800x600 and fit the work area
//   - WM_SIZING (aspectSizingRect), for each of the 8 edges and random drags: the client keeps
//     the aspect within a pixel and stays within the limits, the edges that aren't dragged stay
//     put, the dragged edge follows the mouse, and the result doesn't change when Windows sends it
//     back (it does, on every mouse move)
//   - a resize seen afterwards (wine) goes back to the aspect by the side that changed; a size
//     at the aspect (what a Windows drag ends with) stays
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

	// --- resizing by the user ---
	// the aspect a client size has: within rounding (the side that decides is exact)
	auto atAspect = [](glm::uvec2 c, double a) { return std::abs(c.x - c.y * a) <= 0.5 + 1e-9 || std::abs(c.y - c.x / a) <= 0.5 + 1e-9; };
	auto within = [](glm::uvec2 c, const SizeLimits& l) { return c.x >= l.min.x && c.y >= l.min.y && c.x <= l.max.x && c.y <= l.max.y; };

	const glm::ivec2 frames[] = { { 16, 39 }, { 0, 0 }, { 6, 29 }, { 22, 54 } }; // Win10/11 thick frame + caption, none (wine), others
	long limit_cases = 0;
	for (const auto& game : games) {
		const double a = (double)game.x / game.y;
		for (const auto& screen : screens) {
			for (const auto& frame : frames) {
				const glm::uvec2 area = { screen.x - frame.x, screen.y - 40 - frame.y }; // 40: a taskbar
				const auto lim = aspectLimits(a, area);
				limit_cases++;
				CHECK((lim.min.x >= 800 && lim.min.y >= 600) || lim.min == lim.max, "%ux%u: min %ux%u below 800x600", game.x, game.y, lim.min.x, lim.min.y);
				CHECK(lim.max.x <= area.x && lim.max.y <= area.y, "%ux%u: max %ux%u outside %ux%u", game.x, game.y, lim.max.x, lim.max.y, area.x, area.y);
				CHECK(lim.max.x == area.x || lim.max.y == area.y, "%ux%u: max %ux%u fills no side of %ux%u", game.x, game.y, lim.max.x, lim.max.y, area.x, area.y);
				CHECK(atAspect(lim.min, a) && atAspect(lim.max, a), "%ux%u: limits %ux%u..%ux%u off the aspect", game.x, game.y, lim.min.x, lim.min.y, lim.max.x, lim.max.y);
				CHECK(lim.min.x <= lim.max.x && lim.min.y <= lim.max.y, "%ux%u: min above max", game.x, game.y);
			}
		}
	}
	{
		const auto lim = aspectLimits(1068.0 / 600, { 1904, 1001 });
		CHECK(lim.min == glm::uvec2(1068, 600) && lim.max == glm::uvec2(1782, 1001), "1068x600 limits on 1920x1080: %ux%u..%ux%u", lim.min.x, lim.min.y, lim.max.x, lim.max.y);
		const auto small = aspectLimits(4.0 / 3, { 780, 560 });
		CHECK(small.min == small.max, "screen smaller than 800x600: min %ux%u max %ux%u", small.min.x, small.min.y, small.max.x, small.max.y);
	}

	// WM_SIZING
	const int edges[] = { EDGE_LEFT, EDGE_RIGHT, EDGE_TOP, EDGE_TOPLEFT, EDGE_TOPRIGHT, EDGE_BOTTOM, EDGE_BOTTOMLEFT, EDGE_BOTTOMRIGHT };
	auto hasLeft = [](int e) { return e == EDGE_LEFT || e == EDGE_TOPLEFT || e == EDGE_BOTTOMLEFT; };
	auto hasRight = [](int e) { return e == EDGE_RIGHT || e == EDGE_TOPRIGHT || e == EDGE_BOTTOMRIGHT; };
	auto hasTop = [](int e) { return e == EDGE_TOP || e == EDGE_TOPLEFT || e == EDGE_TOPRIGHT; };
	auto hasBottom = [](int e) { return e == EDGE_BOTTOM || e == EDGE_BOTTOMLEFT || e == EDGE_BOTTOMRIGHT; };
	std::uniform_int_distribution<int> drag(-400, 400), pos(-200, 1500), pick(0, 1 << 30);
	long sizing_cases = 0, followed = 0, held = 0;
	for (long i = 0; i < 2000000; i++) {
		const auto& game = games[pick(rng) % games.size()];
		const auto& screen = screens[pick(rng) % screens.size()];
		const auto& frame = frames[pick(rng) % 4];
		const double a = (double)game.x / game.y;
		const auto lim = aspectLimits(a, { screen.x - frame.x, screen.y - 40 - frame.y });

		// a window at the aspect, somewhere within the limits
		const glm::uvec2 start = aspectDragSize({ 0, lim.min.y + (uint32_t)pick(rng) % (lim.max.y - lim.min.y + 1) }, a, false, lim);
		const Rect r0 = { pos(rng), pos(rng), 0, 0 };
		const Rect before = { r0.left, r0.top, r0.left + (int)start.x + frame.x, r0.top + (int)start.y + frame.y };

		// Windows moves the dragged edges with the mouse
		const int edge = edges[pick(rng) % 8];
		Rect proposed = before;
		const int mx = drag(rng), my = drag(rng);
		if (hasLeft(edge)) proposed.left += mx;
		if (hasRight(edge)) proposed.right += mx;
		if (hasTop(edge)) proposed.top += my;
		if (hasBottom(edge)) proposed.bottom += my;

		const Rect r = aspectSizingRect(proposed, edge, frame, start, a, lim);
		const glm::uvec2 client = { (uint32_t)(r.right - r.left - frame.x), (uint32_t)(r.bottom - r.top - frame.y) };
		sizing_cases++;

		CHECK(atAspect(client, a), "edge %d: client %ux%u off %ux%u's aspect", edge, client.x, client.y, game.x, game.y);
		CHECK(within(client, lim), "edge %d: client %ux%u outside %ux%u..%ux%u", edge, client.x, client.y, lim.min.x, lim.min.y, lim.max.x, lim.max.y);

		// the sides opposite the dragged ones stay; a side edge moves the bottom, top/bottom the right
		CHECK(hasLeft(edge) ? r.right == before.right : r.left == before.left, "edge %d: wrong horizontal anchor", edge);
		CHECK(hasTop(edge) ? r.bottom == before.bottom : r.top == before.top, "edge %d: wrong vertical anchor", edge);

		// the dragged edge is where the mouse is, unless a limit holds it
		const glm::uvec2 pc = { (uint32_t)std::max(proposed.right - proposed.left - frame.x, 0), (uint32_t)std::max(proposed.bottom - proposed.top - frame.y, 0) };
		const bool x_free = pc.x >= lim.min.x && pc.x <= lim.max.x, y_free = pc.y >= lim.min.y && pc.y <= lim.max.y;
		const bool x_follows = hasLeft(edge) ? r.left == proposed.left : r.right == proposed.right;
		const bool y_follows = hasTop(edge) ? r.top == proposed.top : r.bottom == proposed.bottom;
		if (edge == EDGE_LEFT || edge == EDGE_RIGHT) {
			CHECK(x_follows || !x_free, "edge %d: width %u not followed (%u)", edge, pc.x, client.x);
		} else if (edge == EDGE_TOP || edge == EDGE_BOTTOM) {
			CHECK(y_follows || !y_free, "edge %d: height %u not followed (%u)", edge, pc.y, client.y);
		} else {
			const bool by_width = widthDecides(pc, start);
			CHECK((by_width ? x_follows || !x_free : y_follows || !y_free), "edge %d: corner not followed", edge);
		}
		if (x_follows || y_follows)
			followed++;
		else
			held++;

		// the end of the sizing loop (snapToAspect) keeps what the drag gave
		CHECK(snapToAspect(client, start, a, lim) == client, "edge %d: %ux%u moved at the end", edge, client.x, client.y);

		// Windows sends the result back with the next mouse move: no change
		const Rect again = aspectSizingRect(r, edge, frame, start, a, lim);
		CHECK(again.left == r.left && again.top == r.top && again.right == r.right && again.bottom == r.bottom, "edge %d: not stable", edge);
	}

	// a resize seen afterwards: only the width or only the height changed -> that side is kept
	long after_cases = 0;
	for (const auto& game : games) {
		const double a = (double)game.x / game.y;
		const auto lim = aspectLimits(a, { 1904, 1001 });
		const glm::uvec2 start = aspectDragSize({ 0, 768 }, a, false, lim);
		for (uint32_t v = lim.min.x; v <= lim.max.x; v++) {
			const glm::uvec2 dragged = { v, start.y };
			if (dragged == start)
				continue;
			const auto size = snapToAspect(dragged, start, a, lim);
			CHECK(size.x == v && atAspect(size, a), "%ux%u: width %u -> %ux%u", game.x, game.y, v, size.x, size.y);
			CHECK(snapToAspect(size, start, a, lim) == size, "%ux%u: %ux%u not kept", game.x, game.y, size.x, size.y);
			after_cases++;
		}
		for (uint32_t v = lim.min.y; v <= lim.max.y; v++) {
			const glm::uvec2 dragged = { start.x, v };
			if (dragged == start)
				continue;
			const auto size = snapToAspect(dragged, start, a, lim);
			CHECK(size.y == v && atAspect(size, a), "%ux%u: height %u -> %ux%u", game.x, game.y, v, size.x, size.y);
			CHECK(snapToAspect(size, start, a, lim) == size, "%ux%u: %ux%u not kept", game.x, game.y, size.x, size.y);
			after_cases++;
		}
	}

	printf("game-aspect windows: %ld cases, black bars: %ld (upstream's viewport: %ld)\n", cases, bars, upstream_bars);
	printf("random windows: %ld cases\n", random_cases);
	printf("resize limits: %ld cases; WM_SIZING: %ld drags (%ld followed, %ld held by a limit); resized afterwards: %ld\n", limit_cases, sizing_cases, followed, held, after_cases);
	if (failures) {
		printf("%d FAILED\n", failures);
		return 1;
	}
	printf("all passed\n");
	return 0;
}
