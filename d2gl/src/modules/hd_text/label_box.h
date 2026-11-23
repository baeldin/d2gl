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

// The box behind an item label on the ground, at a loot filter text size (factor; 1 = normal).
//
// D2Client 1.10f (label builder 0x6FB09F60) turns the GetFramedTextSize result (w, h) into the
// label rectangle left = x - (w + 8) / 2, right = left + w + 8, top = y - h + 4, bottom = y, and
// moves a label that collides with another one up to bottom = other.top - 3 or sideways to
// left = other.right + 1 (0x6FB09D80). Stacked labels are therefore h - 1 apart. D2GL measures
// a one-line label as h = 20 (18 per line + 2) and draws an 18-pixel box: a 1-pixel gap.
// getFramedTextSize scales h by the factor, so the box is h - 2 at every size (a fixed 18 made
// the boxes of labels smaller than 1 overlap). Its bottom stays where the normal one has it,
// 0.75 below the rectangle's bottom, and the text keeps its place in the rectangle's middle.
// tests/label_box checks this against the game's spacing.

#pragma once

#include <cstdint>

namespace d2gl::modules::label_box {

// the label height the game spaces labels by: getFramedTextSize's, rounded the same way
inline uint32_t slotHeight(int line_count, float factor)
{
	const uint32_t height = (uint32_t)(line_count * 18 + 2);
	return factor == 1.0f ? height : (uint32_t)((float)height * factor + 0.5f);
}

inline float boxHeight(int line_count, float factor) { return (float)slotHeight(line_count, factor) - 2.0f; }

// y: the bottom of the game's label rectangle
inline float boxTop(float y, int line_count, float factor) { return y + 0.75f - boxHeight(line_count, factor); }

// the text's offset in the box; a frame keeps 2 more pixels (at size 1) off the text
inline float padX(float factor, bool frame) { return (frame ? 5.4f : 3.4f) * factor; }
inline float padY(float text_height, int line_count, float factor) { return (boxHeight(line_count, factor) - text_height) / 2.0f; }

// x: the left of the game's label rectangle, which is (w + 10) * factor + 8 wide for a text w wide
inline float textLeft(float x, float factor) { return x + 5.0f * factor + 3.4f; }

}
