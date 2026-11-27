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

#include "pch.h"
#include "win32.h"
#include "d2/common.h"
#include "helpers.h"
#include "modules/hd_cursor.h"
#include "option/ini.h"
#include "option/menu.h"
#include "window_size.h"

#include <detours/detours.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

ShowCursor_t ShowCursor_Og = ShowCursor;
SetCursorPos_t SetCursorPos_Og = SetCursorPos;
SetWindowPos_t SetWindowPos_Og = SetWindowPos;
SendMessageA_t SendMessageA_Og = SendMessageA;
DrawTextA_t DrawTextA_Og = DrawTextA;
GetPixel_t GetPixel_Og = GetPixel;

namespace d2gl::win32 {

void initHooks()
{
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	DetourAttach(&(PVOID&)ShowCursor_Og, ShowCursor);
	DetourAttach(&(PVOID&)SetCursorPos_Og, SetCursorPos);
	DetourAttach(&(PVOID&)SetWindowPos_Og, SetWindowPos);
	DetourAttach(&(PVOID&)SendMessageA_Og, SendMessageA);
	DetourAttach(&(PVOID&)DrawTextA_Og, DrawTextA);
	DetourAttach(&(PVOID&)GetPixel_Og, GetPixel);
	DetourTransactionCommit();
}

void destroyHooks()
{
	DetourTransactionBegin();
	DetourUpdateThread(GetCurrentThread());
	DetourDetach(&(PVOID&)ShowCursor_Og, ShowCursor);
	DetourDetach(&(PVOID&)SetCursorPos_Og, SetCursorPos);
	DetourDetach(&(PVOID&)SetWindowPos_Og, SetWindowPos);
	DetourDetach(&(PVOID&)SendMessageA_Og, SendMessageA);
	DetourDetach(&(PVOID&)DrawTextA_Og, DrawTextA);
	DetourDetach(&(PVOID&)GetPixel_Og, GetPixel);
	DetourTransactionCommit();
}

int WINAPI ShowCursor(BOOL bShow)
{
	return bShow ? 1 : -1;
}

BOOL WINAPI SetCursorPos(int X, int Y)
{
	trace("locked: %d", App.cursor.locked);
	if (App.hwnd && App.cursor.locked) {
		POINT pt = { (LONG)((float)X * App.cursor.scale.x), (LONG)((float)Y * App.cursor.scale.y) };
		pt.x += App.viewport.offset.x;
		pt.y += App.viewport.offset.y;

		return BOOL(ClientToScreen(App.hwnd, &pt) && SetCursorPos_Og(pt.x, pt.y));
	}
	return true;
}

BOOL WINAPI SetWindowPos(HWND hWnd, HWND hWndInsertAfter, int X, int Y, int cx, int cy, UINT uFlags)
{
	UINT req_flags = SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER;
	if ((X == 0 && Y == 0 && cx == 0 && cy == 0) || (uFlags & req_flags) == req_flags)
		SetWindowPos_Og(hWnd, hWndInsertAfter, X, Y, cx, cy, uFlags);

	return false;
}

LRESULT WINAPI SendMessageA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam)
{
	if (App.hwnd == hWnd && Msg == WM_MOUSEMOVE) {
		int x = GET_X_LPARAM(lParam);
		int y = GET_Y_LPARAM(lParam);

		x = glm::max((int)glm::round((x + App.viewport.offset.x * App.cursor.unscale.x) * App.cursor.scale.x), 0);
		y = glm::max((int)glm::round((y + App.viewport.offset.y * App.cursor.unscale.y) * App.cursor.scale.y), 0);
		x = glm::min(x, (int)App.window.size.x);
		y = glm::min(y, (int)App.window.size.y);
		lParam = MAKELPARAM(x, y);
	}
	return SendMessageA_Og(hWnd, Msg, wParam, lParam);
}

int WINAPI DrawTextA(HDC hdc, LPCSTR lpchText, int cchText, LPRECT lprc, UINT format)
{
	return 0;
}

COLORREF WINAPI GetPixel(HDC hdc, int x, int y)
{
	return 0;
}

static bool userResizable();
static double resizeAspect(glm::uvec2 start);
static glm::ivec2 frameSize();
static SizeLimits resizeLimits(double aspect);
static void windowSized();
static void finishResize();

static bool s_size_move = false;             // in Windows' modal move/size loop
static glm::uvec2 s_resize_start = { 0, 0 }; // client size before the user's resize; 0 = none

LRESULT CALLBACK WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	if (App.ready && option::Menu::instance().isVisible())
		ImGui_ImplWin32_WndProcHandler(hWnd, uMsg, wParam, lParam);

	switch (uMsg) {
		// ESR: window_resizable, the user's resize keeps the aspect within these limits. Never
		// tighter than the size D2GL itself gives the window (setWindowRect), which also comes here.
		case WM_GETMINMAXINFO: {
			LRESULT result = DefWindowProc(hWnd, uMsg, wParam, lParam);
			if (userResizable()) {
				const glm::uvec2 size = App.window.size;
				SizeLimits lim = resizeLimits(resizeAspect(s_resize_start.x ? s_resize_start : size));
				lim.min = glm::min(lim.min, size);
				lim.max = glm::max(lim.max, size);

				const glm::ivec2 frame = frameSize();
				auto info = reinterpret_cast<MINMAXINFO*>(lParam);
				info->ptMinTrackSize = { (LONG)lim.min.x + frame.x, (LONG)lim.min.y + frame.y };
				info->ptMaxTrackSize = { (LONG)lim.max.x + frame.x, (LONG)lim.max.y + frame.y };
			}
			return result;
		}

		// ESR: Windows' sizing loop. The drag is held to the aspect while it happens; the game
		// doesn't run meanwhile, so the window is rebuilt once at the end.
		case WM_SIZING: {
			if (userResizable()) {
				const glm::uvec2 start = s_resize_start.x ? s_resize_start : App.window.size;
				const double aspect = resizeAspect(start);
				auto rect = reinterpret_cast<RECT*>(lParam);
				const Rect r = aspectSizingRect({ rect->left, rect->top, rect->right, rect->bottom }, (int)wParam, frameSize(), start, aspect, resizeLimits(aspect));
				*rect = { r.left, r.top, r.right, r.bottom };
				return TRUE;
			}
			return DefWindowProc(hWnd, uMsg, wParam, lParam);
		}

		case WM_ENTERSIZEMOVE: {
			s_size_move = true;
			if (userResizable() && !s_resize_start.x)
				s_resize_start = App.window.size;
			break;
		}

		case WM_EXITSIZEMOVE: {
			s_size_move = false;
			finishResize();
			break;
		}

		// ESR: any size change: the window's own (setWindowRect, ignored), Windows' sizing loop, or
		// the X window manager under wine. WM_SIZE isn't used: it only comes if the game's window
		// procedure passes this on to DefWindowProc.
		case WM_WINDOWPOSCHANGED: {
			if (!(reinterpret_cast<WINDOWPOS*>(lParam)->flags & SWP_NOSIZE))
				windowSized();
			break;
		}

		case WM_NCLBUTTONDOWN:
		case WM_NCLBUTTONUP:
		case WM_NCPAINT:
		case WM_CANCELMODE:
		case WM_DISPLAYCHANGE: {
			return DefWindowProc(hWnd, uMsg, wParam, lParam);
		}

		case WM_MOVING: {
			auto rect = reinterpret_cast<RECT*>(lParam);

			App.window.position.x = rect->left;
			App.window.position.y = rect->top;
			App.window.centered = false;

			if (option::Menu::instance().isVisible()) {
				auto option = option::Menu::instance().getOption();
				option->window.position.x = rect->left;
				option->window.position.y = rect->top;
				option->window.centered = false;
				option->pos_changed = true;
			}
			return DefWindowProc(hWnd, uMsg, wParam, lParam);
		}

		case WM_NCHITTEST: {
			LRESULT result = DefWindowProc(hWnd, uMsg, wParam, lParam);
			if (userResizable())
				return result;

			switch (result) {
				case HTBOTTOM:
				case HTBOTTOMLEFT:
				case HTBOTTOMRIGHT:
				case HTLEFT:
				case HTRIGHT:
				case HTTOP:
				case HTTOPLEFT:
				case HTTOPRIGHT:
					return HTBORDER;
			}
			return result;
		}

		case WM_SYSCOMMAND: {
			if (wParam == SC_MAXIMIZE)
				return 0;

			if (wParam == SC_CLOSE)
				exit(0);

			if (wParam == SC_KEYMENU)
				return 0;

			return DefWindowProc(hWnd, uMsg, wParam, lParam);
		}

		case WM_ACTIVATE:
		case WM_ACTIVATEAPP: {
			const bool fps_capped = !App.vsync && App.foreground_fps.active;

			if (wParam) {
				App.context->setFpsLimit(fps_capped, App.foreground_fps.range.value);
				CallWindowProcA(App.wndproc, hWnd, WM_SYSKEYUP, VK_MENU, 0);

				if (!option::Menu::instance().isVisible())
					setCursorLock();
			} else {
				App.context->setFpsLimit(App.background_fps.active || fps_capped, App.background_fps.active ? App.background_fps.range.value : App.foreground_fps.range.value);
				if (App.window.fullscreen && App.window.auto_minimize)
					PostMessage(hWnd, WM_SYSCOMMAND, SC_MINIMIZE, 0);

				auto cursor_pos = d2::getCursorPos();
				cursor_pos.x = glm::max((int)glm::round((cursor_pos.x + App.viewport.offset.x * App.cursor.unscale.x) * App.cursor.scale.x), 0);
				cursor_pos.y = glm::max((int)glm::round((cursor_pos.y + App.viewport.offset.y * App.cursor.unscale.y) * App.cursor.scale.y), 0);
				cursor_pos.x = glm::min(cursor_pos.x, (int)App.window.size.x);
				cursor_pos.y = glm::min(cursor_pos.y, (int)App.window.size.y);
				LPARAM xy = MAKELPARAM(cursor_pos.x, cursor_pos.y);
				SendMessage(hWnd, WM_LBUTTONUP, 0, xy);
				SendMessage(hWnd, WM_RBUTTONUP, 0, xy);

				setCursorUnlock();
			}
			return 0;
		}

		case WM_SYSKEYDOWN: {
			BOOL context_code = (lParam & (1 << 29)) != 0;
			BOOL key_state = (lParam & (1 << 30)) != 0;

			if (wParam == VK_RETURN && context_code && !key_state) {
				if (!option::Menu::instance().isVisible()) {
					App.window.fullscreen = !App.window.fullscreen;
					if (!App.window.fullscreen)
						App.window.size = App.window.size_save;

					setWindowRect();
					windowResize();
				}
				return 0;
			}
			break;
		}
		case WM_SYSKEYUP: {
			if (wParam == VK_TAB || wParam == VK_RETURN)
				return DefWindowProc(hWnd, uMsg, wParam, lParam);

			break;
		}
		case WM_KEYDOWN: {
			if (wParam == VK_CONTROL || wParam == VK_TAB) {
				if (GetAsyncKeyState(VK_CONTROL) & 0x8000 && GetAsyncKeyState(VK_TAB) & 0x8000) {
					setCursorUnlock();
					return 0;
				}
			} else if (wParam == VK_CONTROL || wParam == VK_MENU) {
				if ((GetAsyncKeyState(VK_RMENU) & 0x8000) && GetAsyncKeyState(VK_RCONTROL) & 0x8000) {
					setCursorUnlock();
					return 0;
				}
			} else {
				if (wParam == 0x4F && GetAsyncKeyState(VK_CONTROL) & 0x8000)
					return 0;

				if (option::Menu::instance().isVisible()) {
					if (wParam == VK_ESCAPE || (wParam >= 0x30 && wParam <= 0x39))
						return 0;
				}
			}
			break;
		}
		case WM_KEYUP: {
			if (wParam == 0x4F && GetAsyncKeyState(VK_CONTROL) & 0x8000) {
				option::Menu::instance().toggle();
				if (option::Menu::instance().isVisible())
					setCursorUnlock();
				else
					setCursorLock();

				return 0;
			}
			if (option::Menu::instance().isVisible()) {
				if (wParam == VK_ESCAPE) {
					option::Menu::instance().toggle();
					setCursorLock();
					return 0;
				}
				if (wParam >= 0x30 && wParam <= 0x39)
					return 0;
			}
			break;
		}

		case WM_LBUTTONUP:
		case WM_RBUTTONUP:
		case WM_MBUTTONUP: {
			if (option::Menu::instance().isVisible())
				return DefWindowProc(hWnd, uMsg, wParam, lParam);

			if (!App.cursor.locked) {
				setCursorLock();
				if (!App.cursor.unlock)
					return 0;
			}

			[[fallthrough]];
		}
		case WM_XBUTTONDBLCLK:
		case WM_XBUTTONDOWN:
		case WM_XBUTTONUP:
		case WM_MOUSEHOVER:
		case WM_LBUTTONDBLCLK:
		case WM_MBUTTONDBLCLK:
		case WM_RBUTTONDBLCLK:
		case WM_LBUTTONDOWN:
		case WM_RBUTTONDOWN:
		case WM_MBUTTONDOWN:
		case WM_MOUSEMOVE: {
			if (option::Menu::instance().isVisible())
				return DefWindowProc(hWnd, uMsg, wParam, lParam);

			if (!App.cursor.unlock && !App.cursor.locked)
				return 0;

			int x = GET_X_LPARAM(lParam);
			int y = GET_Y_LPARAM(lParam);

			x = (int)((float)glm::max(x - App.viewport.offset.x, 0) * App.cursor.unscale.x);
			y = (int)((float)glm::max(y - App.viewport.offset.y, 0) * App.cursor.unscale.y);
			x = glm::min(x, (int)App.game.size.x);
			y = glm::min(y, (int)App.game.size.y);

			lParam = MAKELPARAM(x, y);

			modules::HDCursor::Instance().mouseProc(uMsg);
			break;
		}
		case WM_MOUSEWHEEL: {
			if (option::Menu::instance().isVisible())
				return DefWindowProc(hWnd, uMsg, wParam, lParam);

			if (!App.cursor.locked)
				return 0;

			int x = *d2::mouse_x;
			int y = *d2::mouse_y;
			if (App.game.screen == GameScreen::Menu) {
				x = *d2::mouse_x_menu;
				y = *d2::mouse_y_menu;
			}

			lParam = MAKELPARAM(x, y);
			break;
		}
	}

	return CallWindowProcA(App.wndproc, hWnd, uMsg, wParam, lParam);
}

void setWindow(HWND hwnd)
{
	App.hwnd = hwnd;
	App.hdc = GetDC(App.hwnd);
	win32::toggleDarkmode();

	App.window.style = GetWindowLong(App.hwnd, GWL_STYLE);
	App.window.style &= ~(WS_POPUP | WS_GROUP | WS_DLGFRAME | WS_CLIPSIBLINGS | WS_TABSTOP);
	App.window.style |= WS_OVERLAPPEDWINDOW & ~(WS_SIZEBOX | WS_MAXIMIZEBOX);
	updateWindowStyle();
}

// ESR: window_resizable gives the windowed window a sizing border (no maximize button: maximize
// would ignore the aspect). Takes effect with the next setWindowRect.
void updateWindowStyle()
{
	if (App.window.resizable)
		App.window.style |= WS_SIZEBOX;
	else
		App.window.style &= ~WS_SIZEBOX;
}

static MONITORINFO monitorInfo()
{
	HMONITOR monitor = MonitorFromWindow(App.hwnd, MONITOR_DEFAULTTONEAREST);
	MONITORINFO monitor_info;
	monitor_info.cbSize = sizeof(MONITORINFO);

	GetMonitorInfo(monitor, &monitor_info);
	return monitor_info;
}

static RECT monitorRect()
{
	return monitorInfo().rcMonitor;
}

static bool s_own_resize = false; // setWindowRect is sizing the window, not the user

void setWindowRect()
{
	s_own_resize = true;
	RECT wr = monitorRect();
	LONG screen_w = wr.right - wr.left;
	LONG screen_h = wr.bottom - wr.top;

	if (!App.window.fullscreen) {
		if (App.window.game_aspect)
			App.window.size = gameAspectWindowSize(App.window.size_save, App.game.size, glm::uvec2(screen_w, screen_h));

		if (App.window.size.x > (DWORD)screen_w)
			App.window.size.x = screen_w;

		if (App.window.size.y > (DWORD)screen_h)
			App.window.size.y = screen_h;

		int x = App.window.centered ? wr.left + (screen_w / 2) - (App.window.size.x / 2) : App.window.position.x;
		int y = App.window.centered ? wr.top + (screen_h / 2) - (App.window.size.y / 2) : App.window.position.y;
		x = (x > wr.left + screen_w - 50) ? wr.left + screen_w - 50 : x;
		y = (y > wr.top + screen_h - 50) ? wr.top + screen_h - 50 : y;
		wr = { x, y, (LONG)App.window.size.x + x, (LONG)App.window.size.y + y };

		SetWindowLong(App.hwnd, GWL_STYLE, App.window.style);

		RECT wr_test = { 0 };
		AdjustWindowRect(&wr_test, App.window.style, FALSE);

		wr.left -= wr_test.left;
		wr.right -= wr_test.left;
		wr.top -= wr_test.top;
		wr.bottom -= wr_test.top;

		AdjustWindowRect(&wr, App.window.style, FALSE);
		SetWindowPos_Og(App.hwnd, HWND_NOTOPMOST, wr.left, wr.top, (wr.right - wr.left), (wr.bottom - wr.top), SWP_SHOWWINDOW | SWP_FRAMECHANGED);
		trace_log("Switched to windowed mode: %d x %d", App.window.size.x, App.window.size.y);
	} else {
		SetWindowLong(App.hwnd, GWL_STYLE, App.window.style & ~WS_OVERLAPPEDWINDOW);
		App.window.size = { screen_w, screen_h };

		SetWindowPos_Og(App.hwnd, HWND_NOTOPMOST, wr.left, wr.top, (wr.right - wr.left), (wr.bottom - wr.top), 0);
		SetWindowPos_Og(App.hwnd, HWND_NOTOPMOST, wr.left, wr.top, (wr.right - wr.left), (wr.bottom - wr.top), SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
		trace_log("Switched to fullscreen mode: %d x %d", App.window.size.x, App.window.size.y);
	}
	s_own_resize = false;
}

// ESR: the game resolution changed. A windowed window_game_aspect window takes the new aspect
// (the caller then updates the metrics); the window is only touched when its size changes.
void followGameAspect()
{
	if (App.window.fullscreen || !App.window.game_aspect || !App.hwnd)
		return;

	RECT mr = monitorRect();
	const glm::uvec2 screen(mr.right - mr.left, mr.bottom - mr.top);
	if (gameAspectWindowSize(App.window.size_save, App.game.size, screen) != App.window.size)
		setWindowRect();
}

// ESR: resizing by the user (window_resizable). Windows holds the drag to the aspect (WM_SIZING)
// and ends it with WM_EXITSIZEMOVE. Under wine the X window manager resizes the window freely and
// the game keeps running: every size is drawn as it comes, and once the size has stayed the same
// for RESIZE_SETTLE_MS the window is put back to the aspect.
constexpr DWORD RESIZE_SETTLE_MS = 300;
static DWORD s_resize_tick = 0;                // when the size last changed outside the sizing loop
static glm::uvec2 s_resize_refused = { 0, 0 }; // a size the window manager forced back once

static bool userResizable()
{
	return App.window.resizable && !App.window.fullscreen && App.hwnd;
}

// The aspect a resize keeps: the game's with window_game_aspect, else the window's own.
static double resizeAspect(glm::uvec2 start)
{
	if (App.window.game_aspect && App.game.size.x && App.game.size.y)
		return (double)App.game.size.x / App.game.size.y;
	return start.x && start.y ? (double)start.x / start.y : 4.0 / 3.0;
}

static glm::ivec2 frameSize()
{
	RECT r = { 0, 0, 0, 0 };
	AdjustWindowRect(&r, App.window.style, FALSE);
	return { r.right - r.left, r.bottom - r.top };
}

static SizeLimits resizeLimits(double aspect)
{
	const RECT work = monitorInfo().rcWork;
	const glm::ivec2 frame = frameSize();
	const glm::ivec2 area = { work.right - work.left - frame.x, work.bottom - work.top - frame.y };
	return aspectLimits(aspect, glm::uvec2(glm::max(area, glm::ivec2(1))));
}

static void windowSized()
{
	if (!userResizable() || s_own_resize || !App.ready || IsIconic(App.hwnd) || IsZoomed(App.hwnd))
		return;

	RECT cr;
	GetClientRect(App.hwnd, &cr);
	const glm::uvec2 size = { (uint32_t)cr.right, (uint32_t)cr.bottom };
	if (!size.x || !size.y || size == App.window.size)
		return;

	if (!s_resize_start.x)
		s_resize_start = App.window.size;
	s_resize_tick = GetTickCount();

	App.window.size = size;
	windowResize();
}

// The user's resize is over: back to the aspect if it isn't there (once: a window manager that
// forces its size back gets it, with black bars), and kept as window_width/window_height, like a
// size set in Ctrl+O. Like moving it, resizing ends "centered window" until the next start.
static void finishResize()
{
	const glm::uvec2 start = s_resize_start;
	s_resize_start = { 0, 0 };
	if (!start.x || !userResizable() || App.window.size == start)
		return;

	const glm::uvec2 dragged = App.window.size;
	const double aspect = resizeAspect(start);
	glm::uvec2 size = snapToAspect(dragged, start, aspect, resizeLimits(aspect));
	if (dragged == s_resize_refused)
		size = dragged;
	s_resize_refused = size != dragged ? dragged : glm::uvec2(0, 0);

	RECT wr;
	GetWindowRect(App.hwnd, &wr);
	App.window.position = { wr.left, wr.top };
	App.window.centered = false;
	App.window.size_save = size;

	App.resolutions.selected = 0;
	for (size_t i = 1; i < App.resolutions.items.size(); i++) {
		if (App.resolutions.items[i].value == size) {
			App.resolutions.selected = (int)i;
			break;
		}
	}

	if (option::Menu::instance().isVisible()) {
		auto option = option::Menu::instance().getOption();
		option->window.size_save = size;
		option->window.position = App.window.position;
		option->window.centered = false;
		option->pos_changed = true;
	}

	option::saveInt("Screen", "window_width", size.x);
	option::saveInt("Screen", "window_height", size.y);
	trace_log("Window resized: %d x %d (dragged to %d x %d)", size.x, size.y, dragged.x, dragged.y);

	if (size != dragged) {
		App.window.size = size;
		setWindowRect();
		windowResize();
	}
}

// Once per frame (Context::presentFrame): ends a resize that happened outside Windows' sizing loop.
void checkResize()
{
	if (s_resize_start.x && !s_size_move && GetTickCount() - s_resize_tick >= RESIZE_SETTLE_MS)
		finishResize();
}

void setWindowMetrics()
{
	const Viewport vp = fitViewport(App.window.size, App.game.size);
	App.viewport.size = vp.size;
	App.viewport.offset = vp.offset;
	App.viewport.scale = { (float)App.viewport.size.x / App.game.size.x, (float)App.viewport.size.y / App.game.size.y };

	// clang-format off
	App.game.tex_size.x = App.game.size.x <= 1024 ? 1024 : App.game.size.x <= 2048 ? 2048 : App.game.size.x <= 4096 ? 4096 : App.game.size.x;
	App.game.tex_size.y = App.game.size.y <=  512 ?  512 : App.game.size.y <= 1024 ? 1024 : App.game.size.y <= 2048 ? 2048 : App.game.size.y <= 4096 ? 4096 : App.game.size.y;
	App.game.tex_scale = glm::vec2((float)App.game.size.x / App.game.tex_size.x, (float)App.game.size.y / App.game.tex_size.y);
	// clang-format off

	App.cursor.scale = { (float)App.viewport.size.x / App.game.size.x, (float)App.viewport.size.y / App.game.size.y };
	App.cursor.unscale = { (float)App.game.size.x / App.viewport.size.x, (float)App.game.size.y / App.viewport.size.y };
}

void setCursorLock()
{
	if (!App.cursor.locked) {
		if (!App.cursor.unlock) {
			RECT rc = { App.viewport.offset.x, App.viewport.offset.y, (int)App.viewport.size.x + App.viewport.offset.x, (int)App.viewport.size.y + App.viewport.offset.y };
			MapWindowPoints(App.hwnd, NULL, (LPPOINT)&rc, 2);
			ClipCursor(&rc);
		}

		while(ShowCursor_Og(false) >= 0);
		App.cursor.locked = true;
	}
}

void setCursorUnlock()
{
	if (App.cursor.locked) {
		if (!App.cursor.unlock)
			ClipCursor(NULL);
		
		while(ShowCursor_Og(true) <= 0);
		App.cursor.locked = false;
	}
}

void windowResize()
{
	bool cursor_lock = App.cursor.locked;
	setCursorUnlock();

	setWindowMetrics();
	App.window.resized = true;
	App.context->getCommandBuffer()->resize();

	if (cursor_lock)
		setCursorLock();
}

void toggleDarkmode()
{
	typedef BOOL(WINAPI* SetWindowCompositionAttribute_t)(HWND hWnd, WINDCOMPATTRDATA*);
	SetWindowCompositionAttribute_t SetWindowCompositionAttribute = (SetWindowCompositionAttribute_t)helpers::getProcOffset(DLL_USER32, "SetWindowCompositionAttribute");

	if (SetWindowCompositionAttribute) {
		BOOL dark = (BOOL)App.window.dark_mode;
		WINDCOMPATTRDATA data = { WINDCOMPATTR::WCA_USEDARKMODECOLORS, &dark, sizeof(dark) };
		SetWindowCompositionAttribute(App.hwnd, &data);
		trace_log("Window style switched to dark mode.");
	} else {
		if (App.window.dark_mode)
			trace_log("Dark mode is not available!");
	}
}

void setDPIAwareness()
{
	auto info = getOSVersion();
	trace_log("Windows version %d.%d (build: %d) detected.", info.dwMajorVersion, info.dwMinorVersion, info.dwBuildNumber);

	if (info.dwMajorVersion >= HIBYTE(_WIN32_WINNT_WIN10)) { // Win10+
		typedef BOOL(WINAPI* SetProcessDpiAwareness_t)(DPI_AWARENESS_CONTEXT);
		SetProcessDpiAwareness_t SetProcessDpiAwareness = (SetProcessDpiAwareness_t)helpers::getProcOffset(DLL_USER32, "SetProcessDpiAwarenessContext");
		if (SetProcessDpiAwareness)
			SetProcessDpiAwareness(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	} else if (info.dwMajorVersion == HIBYTE(_WIN32_WINNT_WINBLUE) && info.dwMinorVersion == LOBYTE(_WIN32_WINNT_WINBLUE)) { // Win8.1
		typedef HRESULT(WINAPI* SetProcessDpiAwareness_t)(PROCESS_DPI_AWARENESS);
		SetProcessDpiAwareness_t SetProcessDpiAwareness = (SetProcessDpiAwareness_t)helpers::getProcOffset(DLL_SHCORE, "SetProcessDpiAwareness");
		if (SetProcessDpiAwareness)
			SetProcessDpiAwareness(PROCESS_DPI_AWARENESS::PROCESS_PER_MONITOR_DPI_AWARE);
	} else
		SetProcessDPIAware();
}

RTL_OSVERSIONINFOW getOSVersion()
{
	typedef LONG NTSTATUS, *PNTSTATUS;
	typedef NTSTATUS (WINAPI* RtlGetVersion_t)(PRTL_OSVERSIONINFOW);
	static RtlGetVersion_t RtlGetVersion = (RtlGetVersion_t)helpers::getProcOffset(DLL_NTDLL, "RtlGetVersion");

	RTL_OSVERSIONINFOW info = { 0 };
	info.dwOSVersionInfoSize = sizeof(info);
	if (RtlGetVersion)
		RtlGetVersion(&info);

	return info;
}

}