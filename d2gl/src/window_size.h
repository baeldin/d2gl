/*
	D2GL: Diablo 2 LoD Glide/DDraw to OpenGL Wrapper.
	Copyright (C) 2023  Bayaraa

	This program is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	This program is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with this program.  If not, see <https://www.gnu.org/licenses/>.
*/

// Window and viewport sizes (ESR). Header-only so that tests/window_size can check them natively.
//
// Windowed with window_game_aspect, the window takes the game resolution's aspect ratio: its
// height is the configured window_height, its width follows from the game's aspect, so a 16:9
// game gets a 16:9 window instead of a 4:3 one with black bars above and below. If that is too
// big for the screen, the window shrinks and keeps the aspect.
//
// With window_resizable the user can resize the window with the mouse; it keeps its aspect (the
// game's with window_game_aspect, else its own), between 800x600 (the smallest window_width and
// window_height) and the screen's work area. On Windows the drag itself is held to the aspect
// (WM_SIZING, aspectSizingRect); a resize seen only afterwards (wine: the X window manager does
// it) is put back to the aspect once it ends (snapToAspect).
//
// The viewport (where the game is drawn in the window) keeps the game's aspect and is rounded to
// the nearest pixel. Upstream truncated it, so a window made for the game's aspect still showed
// a black line (1068x600 in 1367x768 came out 1367x767).

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>

namespace d2gl::win32 {

inline glm::uvec2 gameAspectWindowSize(glm::uvec2 configured, glm::uvec2 game, glm::uvec2 screen)
{
	if (!game.x || !game.y)
		return configured;

	const double aspect = (double)game.x / game.y;
	uint32_t h = std::min(configured.y, screen.y);
	uint32_t w = (uint32_t)std::lround(h * aspect);
	if (w > screen.x) {
		w = screen.x;
		h = (uint32_t)std::lround(w / aspect);
	}
	return { w, h };
}

// The smallest and largest client sizes with `aspect` (width / height): at least 800 wide and 600
// high, at most `area` (the work area without the window frame). A screen too small for the
// minimum gets its maximum as the minimum.
struct SizeLimits {
	glm::uvec2 min, max;
};

inline SizeLimits aspectLimits(double aspect, glm::uvec2 area)
{
	SizeLimits lim;
	lim.min = { (uint32_t)std::lround(600 * aspect), 600 };
	if (lim.min.x < 800)
		lim.min = { 800, (uint32_t)std::lround(800 / aspect) };

	lim.max = { (uint32_t)std::lround(area.y * aspect), area.y };
	if (lim.max.x > area.x)
		lim.max = { area.x, (uint32_t)std::lround(area.x / aspect) };

	if (lim.max.x < lim.min.x || lim.max.y < lim.min.y)
		lim.min = lim.max;
	return lim;
}

// A client size the user dragged to, back at `aspect`: the width decides (left or right edge) or
// the height (top or bottom edge), the other side follows.
inline glm::uvec2 aspectDragSize(glm::uvec2 dragged, double aspect, bool by_width, const SizeLimits& lim)
{
	glm::uvec2 size;
	if (by_width) {
		size.x = std::clamp(dragged.x, lim.min.x, lim.max.x);
		size.y = (uint32_t)std::lround(size.x / aspect);
	} else {
		size.y = std::clamp(dragged.y, lim.min.y, lim.max.y);
		size.x = (uint32_t)std::lround(size.y * aspect);
	}
	return glm::clamp(size, lim.min, lim.max);
}

// For a corner, or a resize seen afterwards: the side that changed more, relative to `start`.
inline bool widthDecides(glm::uvec2 dragged, glm::uvec2 start)
{
	const int64_t dx = std::abs((int64_t)dragged.x - start.x), dy = std::abs((int64_t)dragged.y - start.y);
	return dx * start.y > dy * start.x;
}

// A resize seen once it's over (wine, or the end of Windows' sizing loop): back to the aspect by the
// side that changed more. A size already at the aspect stays as it is.
inline glm::uvec2 snapToAspect(glm::uvec2 dragged, glm::uvec2 start, double aspect, const SizeLimits& lim)
{
	const bool by_width = widthDecides(dragged, start);
	const glm::uvec2 size = aspectDragSize(dragged, aspect, by_width, lim);
	return dragged == aspectDragSize(dragged, aspect, !by_width, lim) ? dragged : size;
}

// WM_SIZING's edges (winuser.h WMSZ_*)
enum SizingEdge { EDGE_LEFT = 1, EDGE_RIGHT, EDGE_TOP, EDGE_TOPLEFT, EDGE_TOPRIGHT, EDGE_BOTTOM, EDGE_BOTTOMLEFT, EDGE_BOTTOMRIGHT };

struct Rect {
	int left, top, right, bottom;
};

// WM_SIZING: the window rectangle `r` the user is dragging `edge` of, made to hold a client area at
// the aspect. The dragged edge follows the mouse as far as the aspect and the limits let it; the
// other side moves at the bottom or on the right, except where a top or left corner is dragged.
// `frame` = window size minus client size; `start` = client size when the drag began.
inline Rect aspectSizingRect(Rect r, int edge, glm::ivec2 frame, glm::uvec2 start, double aspect, const SizeLimits& lim)
{
	const glm::uvec2 client = { (uint32_t)std::max(r.right - r.left - frame.x, 0), (uint32_t)std::max(r.bottom - r.top - frame.y, 0) };
	const bool by_width = edge == EDGE_LEFT || edge == EDGE_RIGHT || (edge != EDGE_TOP && edge != EDGE_BOTTOM && widthDecides(client, start));
	glm::uvec2 size = aspectDragSize(client, aspect, by_width, lim);

	// already at the aspect (Windows sending the last result back): stays, whichever side decided
	if (client == aspectDragSize(client, aspect, !by_width, lim))
		size = client;

	if (edge == EDGE_LEFT || edge == EDGE_TOPLEFT || edge == EDGE_BOTTOMLEFT)
		r.left = r.right - (int)size.x - frame.x;
	else
		r.right = r.left + (int)size.x + frame.x;

	if (edge == EDGE_TOP || edge == EDGE_TOPLEFT || edge == EDGE_TOPRIGHT)
		r.top = r.bottom - (int)size.y - frame.y;
	else
		r.bottom = r.top + (int)size.y + frame.y;
	return r;
}

struct Viewport {
	glm::uvec2 size;
	glm::ivec2 offset;
};

// The largest rectangle with the game's aspect that fits the window, centred.
inline Viewport fitViewport(glm::uvec2 window, glm::uvec2 game)
{
	Viewport vp;
	vp.size.x = window.x;
	vp.size.y = (uint32_t)std::lround(((double)game.y / game.x) * window.x);

	if (vp.size.y > window.y) {
		vp.size.x = std::min((uint32_t)std::lround(((double)game.x / game.y) * window.y), window.x);
		vp.size.y = window.y;
	}

	vp.offset.x = window.x / 2 - vp.size.x / 2;
	vp.offset.y = window.y / 2 - vp.size.y / 2;
	return vp;
}

}
