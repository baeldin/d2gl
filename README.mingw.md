# Building glide3x.dll on Linux (clang + mingw-w64)

This tree is upstream D2GL (github.com/bayaraa/d2gl, master `919df35` = 1.3.3) plus a Linux build
of the Glide wrapper. It needs no Visual Studio. The DDraw wrapper (`ddraw/`) isn't built: ESR
only ships `glide3x.dll`.

```sh
sudo apt install clang g++-mingw-w64-i686 cmake ninja-build   # once (wine for the tests)
toolchain/fetch-deps.sh     # third-party sources into deps/, pinned by commit/checksum
make deps                   # builds them into build/deps/ (about a minute)
make                        # build/glide3x.dll
```

The same commit gives the same bytes (`SOURCE_DATE_EPOCH` comes from the commit).

## Why not the vendored libraries

`d2gl/vendor/lib` holds MSVC builds of Detours, GLEW and glslang. mingw can't link them, so
`make deps` builds the same libraries from source:

| Library | Version | Note |
|---|---|---|
| Detours | 4.0.1 | only `detours.cpp` and `disasm.cpp`. `modules.cpp` uses SEH, which clang doesn't support for mingw/x86; `toolchain/detours_modules.cpp` replaces the one function D2GL needs from it (`DetourGetModuleSize`) |
| GLEW | 2.1.0 | its headers are byte-identical to the vendored ones |
| glslang | 13.1.1 | same API (`glslang_input_t` with callbacks) as the vendored lib |
| SPIRV-Cross | vulkan-sdk-1.3.268.0 | core + GLSL backend |

`vendor/lib/Release/glslang.lib` also contains a wrapper, `glslang::getGLSLCode`
(`vendor/include/glslang/glslang.h`), whose source was never published. It turns RetroArch slang
shaders into GLSL for the upscaler. `d2gl/vendor/src/glslang/glslang.cpp` is a rewrite from that
library's object code: the same calls, options, reflection and error texts. See the file's header.

## Source changes

Build fixes. MSVC still builds the same code:

- `vendor/include/glide3/3dfx.h`, `src/d2gl.cpp`: with mingw the exports come from
  `glide3x/glide3x.mingw.def`, under the names MSVC gives them (`_grDrawLine@8`, …), which is
  what `D2Glide.dll` imports.
- `src/d2/stubs.cpp`: five naked stubs had a function-local `static` and a C label between two
  `__asm` blocks, which clang rejects in naked functions. Each static is now at file scope and
  each label inside the asm block. All 35 naked functions assemble to the same instructions as in
  the released DLL.
- `vendor/include/detours/detours.h`: function-pointer overloads of `DetourAttach`/`DetourDetach`
  (MSVC converts function pointers to `PVOID` implicitly).
- `src/pch.h`: `<cstring>`. `src/modules/mini_map.cpp`: the only Windows-1252 byte (`ÿ` in a wide
  literal) is now `ÿ`.

**The released 1.3.3 binary isn't the published source.** It was built about 14 hours after the
last commit, with changes that never reached GitHub (the `dev` branch doesn't have them either).
They were found by comparing imports, strings and export bodies of the released `glide3x.dll`
(md5 `06f10a36…`) with this build. Three of them matter, and this tree ports all three:

1. **Activation** (`src/app.cpp`, `dllAttach`). The release decides from
   `HKCU\Software\Blizzard Entertainment\Diablo II\VideoConfig\Render` (missing or 3 = Glide,
   0 = DirectDraw, 1 = Direct3D) and stays inactive when it isn't the selected wrapper. The source
   uses `-3dfx` on the command line or D2gfx's video mode instead, and would stay inactive under
   ESR's launcher, which loads `glide3x.dll` in every mode and writes `Render` before each start.
2. **Version detection** (`src/helpers.cpp`). The source reads the file version of `game.exe`.
   ESR's client folder has no `game.exe` (esr.exe loads the game itself), so it would stop with
   "Game version is not supported!". The release recognises the version from the entry points of
   the loaded D2 DLLs. Ported as a fallback for 1.10f only: `D2Client.dll` entry `0xC1C1D`.
3. **`guGammaCorrectionRGB`** (`glide3x/src/glide/glide3x.cpp`) is empty in the release. The
   source forwards it to `GlideWrapper`, which doesn't exist yet when the game first calls it
   (before `grSstWinOpen`): a NULL crash at startup.

**ESR's atlas fix** (`glide3x/src/glide/texture_manager.cpp`): ESR ships the 1.3.3 DLL with a
binary patch that gives stale texture-atlas slots back (blocky sprites after long sessions,
`d2gs/documentation/d2gl-texture-atlas.md`). The same logic is now in the source:
`getSubTextureInfo` wraps the original lookup (now `findSubTextureInfo`).

Not ported: the release also logs each D2 DLL's base and load address with `-log`. Differences
that leave no trace in imports, strings or export bodies can't be ruled out. Only playing will
show those.

## Loot filter (ESR, 1.10f)

`d2gl/src/modules/loot_filter.cpp` replaces D2ESRutils' `filter.d2h`. The rules are in
profiles: each `.txt` file in the game folder's `loot_filter\` is one, named after the file. The
active one is `[Profile] active=` in `loot_filter\profile.ini`, and `default` until a profile is
chosen. `loot_filter/default.txt` in this repository documents the format and does what ESR's
old default profile (`new_char`) did, plus a few highlights.

- **Chat commands:** `.filter listprofiles` lists the profiles (sorted, the active one marked),
  `.filter profile <name>` loads one (any case, spaces allowed, `.txt` optional; only names from
  the folder's listing, so no path gets through) and saves it in `profile.ini`, `.filter profile`
  shows the active one, `.filter` or anything else the commands. They are caught in D2Client's
  import slot for D2Net #10005 (`D2Client+0xCDB08`), through which D2Client sends every game
  packet: stdcall (connection, packet, size). A 0x15 chat packet whose text is `.filter` or
  starts with `.filter ` isn't sent (the hook returns 0, as D2Net does when nothing went out).
  D2Hackit catches its `.` commands by patching #10005's first bytes, which is after the slot,
  so the filter sees the line first and every other line goes on unchanged. No client binary
  refers to the slot (by address or offset), and init checks that it still holds D2Net's
  function, else it leaves it alone and logs that.
- **Changing the profile in a game:** the shown ground items (kept by ID for the game) get the new
  profile's styles at once. Hiding is decided only when the server sends an item, so an item the
  new profile hides stays visible, and one the old profile hid isn't in the client to show, until
  the item comes into view again (0x9C action 3, after a 0x0A removed it when it went out of
  view; per D2Hackit's packet notes, not yet seen in game). Two chat lines after the switch say
  so: leave the area and come back.

- **Hiding:** D2Client's game-packet table (`D2Client+0xD6270`, 12-byte entries, handler called
  with ecx = packet) gets two entries replaced. 0x01 (game flags, the start of every game) resets
  the per-game state and reads the active profile's file again if it changed. 0x9C (ground items, actions 0, 2, 3)
  is parsed and goes through the rules; a hidden item's packet doesn't reach the game, as with
  `filter.d2h`. Items a player drops (action 2) are never hidden.
- **Styles:** a shown item's style is kept by item ID. `HDText` applies it to the Alt labels
  (`drawRectangledText`: the unit comes from the name's place in D2Client's label table at
  `+0x117028`) and to the label of the item under the cursor (`drawFramedText`).
  `getFramedTextSize` scales the label size by the same factor, so the game spaces the labels for it.
  A frame draws a solid box with a 1-pixel outline instead of the box that fades out at the sides.
- **Box size** (`hd_text/label_box.h`): D2Client makes the label rectangle `top = y - h + 4`,
  `bottom = y` from the measured height h and moves a colliding label up to
  `bottom = other.top - 3`, so stacked labels are h - 1 apart. Upstream draws an 18-pixel box for
  h = 20, a 1-pixel gap, but kept it at least 18 for any font size, so labels smaller than 1
  overlapped (by 9 pixels at 0.5). The box is now h - 2 at every size, its padding scales with
  the size, and the text stays centred in the rectangle. Size 1 without a frame is upstream's box.
  `make test-label` (native) checks it against the game's placement: all sizes 0.5 to 3, mixed
  sizes, up/down/sideways moves, half-float positions, 11 output scales.
- **The outline** is `mod.glsl`'s border mode (flags y = 4, also used upstream for the chat input
  box). Upstream decides it in texture coordinates, 1/(scale × box size) from each edge. Box
  positions and sizes are half floats in `VertexMod`, so at 1:1 an edge often falls exactly on a
  pixel center and the last column or row misses that band by a rounding error: the right or
  left line disappears, depending on where the box is. Now the vertex shader puts such boxes'
  edges on pixel boundaries (`u_Viewport`), and the fragment shader takes the pixels less than
  one screen pixel from an edge (`fwidth`), which is exactly one on each side. Changed in both
  `mod.glsl` and the minified `mod.glsl.h` that is compiled in.
- **Item types:** `type=` resolves through the game's loaded tables (D2Common #10600 for
  ItemsTxt; `sgptDataTables` at `D2Common+0x96A20`, ItemTypes at `+0xBF8`/`+0xBFC`) and follows
  Equiv1/Equiv2, so `ring` covers ESR's class rings. The offsets were checked against the client's
  `.bin` tables (all 198 item types, 2,304 items).
- **Tiers:** `tier=` uses the same ItemsTxt records: the tier is whichever of normcode, ubercode
  and ultracode (`+0x84`/`+0x88`/`+0x8C`) holds the item's own code. In ESR's tables that gives
  201/188/188 weapons and armor per tier; misc items, the two Khalim's Flails and the 4 magic
  arrow/bolt rows have none.
- **Messages** go to the chat on the next frame (`D2Client+0x7C600`): the profile, how many rules
  were read and which lines were skipped and why. At a game start they appear only when the file
  changed; a chosen profile whose file is missing is reported once (a missing `default` with no
  choice made, not at all).
- Only in Glide mode with HD text are labels styled; hiding works in Glide mode with HD text off
  too. In Direct3D/DirectDraw D2GL is inactive, so there's no filter.

`make test CLIENT=../client` runs `tests/loot_filter/test.cpp` under wine: the module with fake
D2Client tables and the client's real item tables, items built in the bit order of D2ESRutils'
parser. `test.exe <excel folder> <file>` only checks a filter file.

## Window size (ESR)

Windowed mode only; fullscreen is as upstream. The sizes are in `d2gl/src/window_size.h`, the
window handling in `win32.cpp`.

- **Game aspect** (`[Screen] window_game_aspect`, default on, Ctrl+O "Game Aspect Ratio"): the
  window keeps `window_height` and takes its width from the game resolution, so a 16:9 game
  (SGD2FreeRes 1068x600, 1280x720) gets a 16:9 window instead of black bars. It follows every
  change of the game resolution (`grSstWinOpen`, DDraw `setDisplayMode`): ESR's 800x600 menu is
  4:3, so the window changes shape when joining and leaving a game.
- **Viewport rounding:** upstream truncated the viewport, which left a 1-pixel black line in a
  window of the game's aspect; it is rounded now (fullscreen moves by at most a pixel).
- **Resizing** (`window_resizable`, default on, Ctrl+O "Resizable Window"): the window gets a
  sizing border (no maximize button: maximize ignores the aspect) and keeps its aspect (the
  game's with game aspect on, else its own), between 800x600 and the work area. The new size
  is saved as `window_width`/`window_height`; like moving, resizing ends "centered" until the next
  start. The rendering needs nothing new: `windowResize()` rebuilds the size-dependent buffers
  as for Alt+Enter, and every size is scaled like fullscreen.
  - Windows: `WM_SIZING` holds the drag to the aspect (the dragged edge follows the mouse, the
    other side moves at the bottom or on the right). The game is paused during the drag, as when
    moving the window, and is redrawn at the new size when it ends.
  - wine: the X window manager resizes the window itself, without `WM_SIZING`, and the game keeps
    running. Each size is drawn as it comes (with black bars while off the aspect); 300 ms after
    the last change the window is put back to the aspect by the side that changed more. If the
    window manager forces its size back, it keeps it.
  - Size changes are taken from `WM_WINDOWPOSCHANGED` with `GetClientRect`, not `WM_SIZE`, which
    only comes if the game's window procedure passes the message on to `DefWindowProc`.
  - No limits in `WM_GETMINMAXINFO`: wine doesn't give them to the window manager, which then made
    the window smaller than the minimum while the Win32 window stayed at it, so the game was drawn
    bigger than the window and cut off on the right or at the bottom (and never snapped back,
    since the Win32 size already was valid). The drag (`WM_SIZING`) and the snap keep the limits.

`make test-window` (native) checks the sizes: 187,320 game-aspect windows (12 game sizes, 10
screens, heights 600-2160) keep the height when it fits, stay on the screen and show no black
bars (upstream's viewport: 52,498 with a line); 2M random viewports fit, keep the aspect and are
centred; the resize limits for 480 game/screen/frame combinations; 2M random `WM_SIZING` drags on
all 8 edges keep the aspect and the limits, keep the opposite edges in place, follow the mouse,
are stable when Windows sends them back, and aren't changed again when the drag ends; and a
resize seen afterwards keeps the side that changed.

Played by the user on wine 9.0 (2026-11-27): the window changes shape on joining and leaving a
game, and resizing works in every direction, also below the minimum (fixed in `941bebf`). Not
tested on Windows yet, so the `WM_SIZING` path is checked only by `make test-window`.

## Differences from the release that are expected

- 7.6 MB instead of 2.8 MB: libstdc++ and glslang are linked statically, at -O2.
- Imports `msvcrt.dll` instead of the VC++ 2015-2022 runtime, so that redistributable is no longer
  needed for D2GL. `dwmapi.dll` is imported for an unused imgui helper (on Vista and later and in
  wine).
- imgui's default IME position functions are compiled out for GCC-style compilers (imgui's own
  `#if`). They only position the IME window for CJK input in the Ctrl+O menu.

## Tests (2026-11-21, wine 9.0, headless)

- Exports: the same 52 names as the release, each pointing at the function of that name.
- Naked stubs: all 35 match the release instruction for instruction (addresses masked).
- Wrapper: `tests/glslang-compare` calls the release DLL's own `getGLSLCode` (RVA `0xAA7F0`) and
  the rewrite on all 187 shaders of `d2gl.mpq` (374 stage sources). At GL 4.6, all 374 results are
  identical: GLSL text, samplers, uniform map, errors. At GL 3.3, 373 are identical and in one
  (`fsr-pass0.frag`, textureGather needs GLSL 400) both throw.
- Atlas: `tests/atlas/atlas-test.cpp` compiles `texture_manager.cpp` natively and runs the
  scenario of `d2gl-texture-atlas-test.c`. The upstream code gives exactly the release DLL's
  numbers from that document (e.g. 153,819 of 450,000 wrong from frame 1,215). The fixed code gets
  all 14.45 million draws of the four runs right, as the binary patch did.
- Frame: `make test-frame` (native, offscreen with Mesa's llvmpipe, no display) renders 9,000
  framed boxes at random and half-pixel positions in six game/window sizes (1:1, side bars,
  stretched, ×1.8 to ×2.5) and checks every pixel of the outline. Upstream's shader gets 2,058
  wrong (687 of 1,500 at 1:1); the changed one none. It also compiles the shader as the context's
  GLSL version (4.6).
- Start: `esr.exe -3dfx -log` and `-d3d -log` in a copy of the client. `d2gl.log` and `esr.log`
  are identical to the release's, up to where headless runs fail (window creation).

Played briefly by the user on 2026-11-21 (the build without the atlas fix): entered a game,
everything normal. Not tested yet: a long session (for the atlas fix), the Ctrl+O menu and the
upscaling shaders in detail.

### Rerunning the wrapper comparison

```sh
smpq -x client/d2gl.mpq data/shaders/*           # in an empty folder
python3 tests/glslang-compare/prep.py data/shaders in/
# build harness.cpp like the Makefile's wrapper object, linked with build/obj/vendor/glslang.o and
# the libraries in build/deps (see the Makefile's link line), then, headless:
wine harness.exe d2vidtst <release glide3x.dll> <in> <out> 4 6 <files...>
```

The harness can't catch C++ exceptions thrown inside the MSVC DLL: run one file per process
when testing GL versions where some shaders fail.
