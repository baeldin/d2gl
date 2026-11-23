// Checks the boxes behind item labels on the ground (hd_text/label_box.h) against the way D2Client
// 1.10f places the labels (builder 0x6FB09F60, overlap resolver 0x6FB09D80):
//   rectangle: left = x, right = x + w + 8, top = bottom - h + 4, w and h from getFramedTextSize
//   a label that collides moves up to bottom = other.top - 3, down to top = other.bottom + 5,
//   or sideways to left = other.right + 1
// For every loot filter size (0.5 to 3), mixed sizes, screen positions and output scales, the
// boxes of stacked labels must keep at least one pixel between them, and a framed box must stay
// inside its rectangle. Positions go through half floats (VertexMod), then onto output pixels:
// framed boxes are snapped to the nearest pixel edge (mod.glsl), others by pixel centers.
// The old fixed 18-pixel box is run through the same checks to show what it got wrong.
// Native Linux: clang++ -std=c++20 -Id2gl/src/modules label-box-test.cpp

#include "hd_text/label_box.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

using namespace d2gl::modules;

static const float FONT = 14.5f; // font 16 (and 1, which measures): ExocetBlizzard 14.5, no letter spacing

static float half(float v) { return (float)(_Float16)v; }

struct Box {
	float top, bottom, left, right;
};

// the box as drawn, from its position and size
static Box drawn(float x, float y, float w, float h) { return { half(y), half(y + h), half(x), half(x + w) }; }

// rows (or columns) of output pixels a box edge pair covers: [first, end)
static int edge(float v, float scale, bool snapped) { return snapped ? (int)std::floor(v * scale + 0.5f) : (int)std::ceil(v * scale - 0.5f); }

struct Geometry {
	const char* name;
	// box top and height for a label rectangle with this bottom
	float (*top)(float y, float text_h, float f);
	float (*height)(float text_h, float f);
	// framed box: left and width for a rectangle with this left, text w wide
	float (*left)(float x, float f);
	float (*width)(float text_w, float f);
};

static const Geometry g_new = {
	"new",
	[](float y, float, float f) { return label_box::boxTop(y, 1, f); },
	[](float text_h, float f) { return text_h + 2.0f * label_box::padY(text_h, 1, f); },
	[](float x, float f) { return label_box::textLeft(x, f) - label_box::padX(f, true); },
	[](float text_w, float f) { return text_w + 2.0f * label_box::padX(f, true); },
};

// before: padding { 3.4 (+ 2 framed), max(1.4, (18 - font size) / 2) }, centred on (h * factor)
static const Geometry g_old = {
	"old",
	[](float y, float text_h, float f) { return y - text_h - (20.0f * f - text_h) / 2.0f; },
	[](float text_h, float) { return text_h + 2.0f * std::max(1.4f, (18.0f - text_h) / 2.0f); },
	[](float x, float) { return x + 5.0f; },
	[](float text_w, float) { return text_w + 2.0f * 5.4f; },
};

static const float g_scales[] = { 1.0f, 1.2f, 1.25f, 1.5f, 1.8f, 1.7978f, 2.0f, 2.4f, 2.5f, 3.0f, 3.6f };

struct Result {
	long checks = 0, overlaps = 0, no_gap = 0, outside = 0;
	float worst = 0.0f; // deepest overlap, in game pixels
	float worst_size = 0.0f;
};

// a label of size fb stacked above (up) or below (down) a label of size fa whose rectangle ends at y
static void stack(const Geometry& g, float fa, float fb, int y, bool up, Result& r)
{
	const int ha = (int)label_box::slotHeight(1, fa), hb = (int)label_box::slotHeight(1, fb);
	const int top_a = y - ha + 4;
	const int bottom_b = up ? top_a - 3 : y + 5 + hb - 4;
	const float sa = FONT * fa, sb = FONT * fb;
	const Box a = drawn(0, g.top((float)y, sa, fa), 10, g.height(sa, fa));
	const Box b = drawn(0, g.top((float)bottom_b, sb, fb), 10, g.height(sb, fb));
	const Box& upper = up ? b : a;
	const Box& lower = up ? a : b;
	const float depth = upper.bottom - lower.top;
	if (depth > r.worst)
		r.worst = depth, r.worst_size = up ? fb : fa;
	for (const float scale : g_scales) {
		for (const bool snapped : { true, false }) {
			r.checks++;
			const int gap = edge(lower.top, scale, snapped) - edge(upper.bottom, scale, snapped);
			if (gap < 0)
				r.overlaps++;
			else if (gap < 1)
				r.no_gap++;
		}
	}
}

// a framed label's box inside its rectangle, for a text measured w wide at size 1
static void inside(const Geometry& g, float f, float w, int x, Result& r)
{
	const uint32_t measured = (uint32_t)(w + 10.0f); // getFramedTextSize at font 1
	const uint32_t scaled = f == 1.0f ? measured : (uint32_t)((float)measured * f + 0.5f);
	const int right = x + (int)scaled + 8; // inclusive
	const Box box = drawn(g.left((float)x, f), 0, g.width(w * f, f), 10);
	for (const float scale : g_scales) {
		r.checks++;
		if (edge(box.left, scale, true) < edge((float)x, scale, true) || edge(box.right, scale, true) > edge((float)(right + 1), scale, true))
			r.outside++;
	}
}

static float parseSize(int hundredths) { return strtof(std::to_string(hundredths / 100.0).c_str(), nullptr); }

static Result run(const Geometry& g)
{
	Result r;
	std::mt19937 rng(12345);
	for (int i = 50; i <= 300; i++) {
		const float f = parseSize(i);
		for (int y = 20; y <= 1200; y += 7) {
			stack(g, f, f, y, true, r);
			stack(g, f, f, y, false, r);
		}
		for (int k = 0; k < 400; k++) {
			const float other = parseSize(50 + (int)(rng() % 251));
			const int y = 20 + (int)(rng() % 1180);
			stack(g, f, other, y, true, r);
			stack(g, other, f, y, true, r);
			stack(g, f, other, y, false, r);
		}
		for (float w = 0.0f; w <= 600.0f; w += 1.37f)
			inside(g, f, w, 3 + (int)(rng() % 1500), r);
	}
	return r;
}

int main()
{
	int failed = 0;

	// size 1 without a frame: the box upstream D2GL draws
	for (const float y : { 17.0f, 300.0f, 599.0f }) {
		if (g_new.top(y, FONT, 1.0f) != g_old.top(y, FONT, 1.0f) || g_new.height(FONT, 1.0f) != g_old.height(FONT, 1.0f)) {
			printf("FAIL: size 1 differs from upstream at y %.0f\n", y);
			failed++;
		}
	}
	if (label_box::padX(1.0f, false) != 3.4f || std::fabs(label_box::textLeft(0.0f, 1.0f) - label_box::padX(1.0f, false) - 5.0f) > 1e-5f) {
		printf("FAIL: size 1 unframed padding or position differs from upstream\n");
		failed++;
	}

	for (const Geometry* g : { &g_old, &g_new }) {
		const Result r = run(*g);
		printf("%s: %ld checks, %ld overlapping, %ld touching, %ld framed boxes outside their rectangle", g->name, r.checks, r.overlaps, r.no_gap, r.outside);
		if (r.worst > 0.0f)
			printf("; worst overlap %.2f px at size %.2f", r.worst, r.worst_size);
		printf("\n");
		if (g == &g_new && (r.overlaps || r.no_gap || r.outside))
			failed++;
	}

	// the text in its box: the padding left above and below (the game's 1-pixel gap takes 2 of
	// every slot, so the smallest sizes are tight); hd_text_scale (0.8 to 1.2) scales the text only
	for (const float text_scale : { 0.8f, 1.0f, 1.2f }) {
		float least = 1e9f, at = 0.0f;
		for (int i = 50; i <= 300; i++) {
			const float f = parseSize(i);
			const float pad = label_box::padY(FONT * text_scale * f, 1, f);
			if (pad < least)
				least = pad, at = f;
		}
		printf("hd_text_scale %.1f: least text padding %.2f px (size %.2f)\n", text_scale, least, at);
		if (text_scale == 1.0f && least < 0.0f)
			failed++;
	}

	printf(failed ? "FAILED\n" : "OK\n");
	return failed ? 1 : 0;
}
