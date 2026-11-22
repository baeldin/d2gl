// Checks the 1-pixel border of mod.glsl (flags y = 4, the loot filter's frame and the chat input
// box): renders framed boxes at many sub-pixel positions, sizes and screen scales, and checks that
// the border is exactly one pixel on all four sides. Native Linux, offscreen (EGL surfaceless,
// Mesa's software renderer), no display needed:
//   clang++ -std=c++20 -DSHADER_H='"<path>/mod.glsl.h"' frame-test.cpp -lEGL -lOpenGL
//   LIBGL_ALWAYS_SOFTWARE=1 ./a.out
// Positions and sizes go through half floats, as in D2GL's VertexMod.

#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

static const char* g_shader_mod = {
#include SHADER_H
};

static GLuint compile(GLenum type, const char* define, const char* version = "#version 330\n")
{
	const std::string src = std::string(version) + define + g_shader_mod;
	const char* p = src.c_str();
	GLuint id = glCreateShader(type);
	glShaderSource(id, 1, &p, nullptr);
	glCompileShader(id);
	GLint ok;
	glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[4096];
		glGetShaderInfoLog(id, sizeof(log), nullptr, log);
		printf("%s compile failed: %s\n", define, log);
		exit(2);
	}
	return id;
}

struct Vertex {
	float pos[2], tex[2], color1[4], color2[4];
	GLuint tex_ids[2], flags[4];
	float extra[2];
};

static float half(float v) { return (float)(_Float16)v; }

struct Scenario {
	const char* name;
	int game_w, game_h, win_w, win_h, vp_x, vp_y, vp_w, vp_h;
};

int main()
{
	EGLDisplay dpy = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
	if (!dpy || !eglInitialize(dpy, nullptr, nullptr)) {
		printf("no EGL display\n");
		return 2;
	}
	eglBindAPI(EGL_OPENGL_API);
	const EGLint cfg_attr[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE };
	EGLConfig cfg;
	EGLint n = 0;
	eglChooseConfig(dpy, cfg_attr, &cfg, 1, &n);
	const EGLint ctx_attr[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
	EGLContext ctx = eglCreateContext(dpy, n ? cfg : EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, ctx_attr);
	if (!ctx || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
		printf("no GL 3.3 context\n");
		return 2;
	}
	printf("renderer: %s, %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
	// D2GL compiles with the context's version, as here (4.6 where available)
	GLint major = 0, minor = 0;
	glGetIntegerv(GL_MAJOR_VERSION, &major);
	glGetIntegerv(GL_MINOR_VERSION, &minor);
	const std::string version = "#version " + std::to_string(major) + std::to_string(minor) + "0\n";
	compile(GL_VERTEX_SHADER, "#define VERTEX 1\n", version.c_str());
	compile(GL_FRAGMENT_SHADER, "#define FRAGMENT 1\n", version.c_str());
	printf("compiles as %s", version.c_str());

	GLuint prog = glCreateProgram();
	glAttachShader(prog, compile(GL_VERTEX_SHADER, "#define VERTEX 1\n"));
	glAttachShader(prog, compile(GL_FRAGMENT_SHADER, "#define FRAGMENT 1\n"));
	glLinkProgram(prog);
	GLint linked;
	glGetProgramiv(prog, GL_LINK_STATUS, &linked);
	if (!linked) {
		printf("link failed\n");
		return 2;
	}
	glUseProgram(prog);

	GLuint vao, vbo, ibo;
	glGenVertexArrays(1, &vao);
	glBindVertexArray(vao);
	glGenBuffers(1, &vbo);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glGenBuffers(1, &ibo);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
	const GLuint indices[] = { 0, 1, 2, 2, 3, 0 }; // as in Context
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);
	for (int i = 0; i < 7; i++)
		glEnableVertexAttribArray(i);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, pos));
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, tex));
	glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, color1));
	glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, color2));
	glVertexAttribIPointer(4, 2, GL_INT, sizeof(Vertex), (void*)offsetof(Vertex, tex_ids));
	glVertexAttribIPointer(5, 4, GL_UNSIGNED_INT, sizeof(Vertex), (void*)offsetof(Vertex, flags));
	glVertexAttribPointer(6, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, extra));

	// samplers of different types must not share a unit, or every draw fails
	glUniform1i(glGetUniformLocation(prog, "u_MapTexture"), 0);
	glUniform1i(glGetUniformLocation(prog, "u_CursorTexture"), 1);
	glUniform1i(glGetUniformLocation(prog, "u_FontTexture"), 2);
	glUniform1i(glGetUniformLocation(prog, "u_MaskTexture"), 3);
	glUniform1i(glGetUniformLocation(prog, "u_IsGlide"), 0);
	glUniform1i(glGetUniformLocation(prog, "u_IsMasking"), 0);

	const Scenario scenarios[] = {
		{ "800x600 at 1:1", 800, 600, 800, 600, 0, 0, 800, 600 },
		{ "800x600 in 1920x1080 (x1.8, side bars)", 800, 600, 1920, 1080, 240, 0, 1440, 1080 },
		{ "1068x600 in 1920x1080 (x1.798)", 1068, 600, 1920, 1080, 0, 0, 1920, 1080 },
		{ "1024x768 in 1366x768 (x1, side bars)", 1024, 768, 1366, 768, 171, 0, 1024, 768 },
		{ "640x480 in 1600x1200 (x2.5)", 640, 480, 1600, 1200, 0, 0, 1600, 1200 },
		{ "1344x700 in 2560x1440 (x1.905, stretched)", 1344, 700, 2560, 1440, 0, 0, 2560, 1440 },
	};

	std::mt19937 rng(12345);
	int total_bad = 0, total = 0;
	for (auto& sc : scenarios) {
		GLuint fbo, rb;
		glGenFramebuffers(1, &fbo);
		glBindFramebuffer(GL_FRAMEBUFFER, fbo);
		glGenRenderbuffers(1, &rb);
		glBindRenderbuffer(GL_RENDERBUFFER, rb);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, sc.win_w, sc.win_h);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
		glViewport(sc.vp_x, sc.vp_y, sc.vp_w, sc.vp_h);

		// u_MVP = glm::ortho(0, game_w, game_h, 0), column-major
		const float mvp[16] = { 2.0f / sc.game_w, 0, 0, 0, 0, -2.0f / sc.game_h, 0, 0, 0, 0, -1, 0, -1, 1, 0, 1 };
		glUniformMatrix4fv(glGetUniformLocation(prog, "u_MVP"), 1, GL_FALSE, mvp);
		glUniform2f(glGetUniformLocation(prog, "u_Scale"), (float)sc.vp_w / sc.game_w, (float)sc.vp_h / sc.game_h);
		glUniform4f(glGetUniformLocation(prog, "u_Viewport"), (float)sc.vp_x, (float)sc.vp_y, (float)sc.vp_w, (float)sc.vp_h);

		std::uniform_real_distribution<float> fx(10.0f, sc.game_w - 200.0f), fy(10.0f, sc.game_h - 50.0f), fw(20.0f, 180.0f), fh(12.0f, 40.0f);
		int bad = 0, count = 0;
		int bad_side[4] = {};
		std::vector<uint8_t> px((size_t)sc.win_w * sc.win_h * 4);
		for (int i = 0; i < 1500; i++, count++) {
			// mostly random, every 4th box on half-pixel steps as in the game's labels
			float x = fx(rng), y = fy(rng), w = fw(rng), h = fh(rng);
			if (i % 4 == 0) {
				x = std::round(x * 2) / 2;
				y = std::round(y * 2) / 2;
				w = std::round(w * 2) / 2 + 0.4f; // label widths are fractional (text + padding)
			}
			const float x0 = half(x), y0 = half(y), x1 = half(x + w), y1 = half(y + h);
			Vertex v[4] = {};
			const float pos[4][2] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };
			const float tex[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } }; // Object::setTexCoord
			for (int k = 0; k < 4; k++) {
				memcpy(v[k].pos, pos[k], sizeof(v[k].pos));
				memcpy(v[k].tex, tex[k], sizeof(v[k].tex));
				const float bg[4] = { 1, 1, 0, 0 };    // abgr: blue box
				const float frame[4] = { 1, 0, 0, 1 }; // abgr: red frame
				memcpy(v[k].color1, bg, sizeof(bg));
				memcpy(v[k].color2, frame, sizeof(frame));
				v[k].flags[0] = 2;
				v[k].flags[1] = 4;
				v[k].extra[0] = half(w);
				v[k].extra[1] = half(h);
			}
			glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STREAM_DRAW);
			glClearColor(0, 0, 0, 0);
			glClear(GL_COLOR_BUFFER_BIT);
			glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
			// read the area around the box only (window y goes up)
			const float sx = (float)sc.vp_w / sc.game_w, sy = (float)sc.vp_h / sc.game_h;
			const int rx0 = std::max(0, (int)(sc.vp_x + x0 * sx) - 4), rx1 = std::min(sc.win_w - 1, (int)(sc.vp_x + x1 * sx) + 4);
			const int ry0 = std::max(0, (int)(sc.vp_y + sc.vp_h - y1 * sy) - 4), ry1 = std::min(sc.win_h - 1, (int)(sc.vp_y + sc.vp_h - y0 * sy) + 4);
			const int rw = rx1 - rx0 + 1;
			glReadPixels(rx0, ry0, rw, ry1 - ry0 + 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());

			// the box's pixels: 'R' frame, 'B' inside, '.' nothing
			auto at = [&](int cx, int cy) {
				const uint8_t* p = &px[((size_t)(cy - ry0) * rw + (cx - rx0)) * 4];
				return p[3] == 0 ? '.' : (p[0] > 128 && p[2] < 128 ? 'R' : (p[2] > 128 && p[0] < 128 ? 'B' : '?'));
			};
			int l = sc.win_w, r = -1, b = sc.win_h, t = -1;
			for (int cy = ry0; cy <= ry1; cy++)
				for (int cx = rx0; cx <= rx1; cx++)
					if (at(cx, cy) != '.') {
						l = std::min(l, cx), r = std::max(r, cx);
						b = std::min(b, cy), t = std::max(t, cy);
					}
			bool ok = r - l >= 3 && t - b >= 3;
			bool side_bad[4] = {}; // left right bottom top
			for (int cy = b; ok && cy <= t; cy++)
				for (int cx = l; cx <= r; cx++) {
					const bool edge_x = cx == l || cx == r, edge_y = cy == b || cy == t;
					const char want = edge_x || edge_y ? 'R' : 'B';
					if (at(cx, cy) != want) {
						if (cx <= l + 1) side_bad[0] = true;
						else if (cx >= r - 1) side_bad[1] = true;
						else if (cy <= b + 1) side_bad[2] = true;
						else if (cy >= t - 1) side_bad[3] = true;
						else side_bad[0] = side_bad[1] = side_bad[2] = side_bad[3] = true;
					}
				}
			bool any = !ok;
			for (int s = 0; s < 4; s++) {
				bad_side[s] += side_bad[s];
				any |= side_bad[s];
			}
			if (any && bad < 3)
				printf("    bad: box x %.3f..%.3f y %.3f..%.3f (game px)\n", x0, x1, y0, y1);
			bad += any;
		}
		printf("%-44s %4d of %d boxes wrong (left %d, right %d, bottom %d, top %d)\n", sc.name, bad, count, bad_side[0], bad_side[1], bad_side[2], bad_side[3]);
		total_bad += bad;
		total += count;
		glDeleteFramebuffers(1, &fbo);
		glDeleteRenderbuffers(1, &rb);
	}
	printf("%s: %d of %d boxes wrong\n", total_bad ? "FAILED" : "PASSED", total_bad, total);
	return total_bad ? 1 : 0;
}
