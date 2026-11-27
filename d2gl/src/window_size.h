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
