# Builds D2GL's glide3x.dll on Linux with clang and the mingw-w64 headers, libraries and linker.
# No Visual Studio needed. Needs: clang, g++-mingw-w64-i686 (13, win32 threads), cmake, ninja.
#
#   toolchain/fetch-deps.sh   fetches the third-party sources into deps/ (once)
#   make deps    builds them (once)
#   make         build/glide3x.dll
#   make clean   removes build/ except the third-party libraries (make distclean: all of build/)
#
# The Visual Studio solution links prebuilt MSVC libraries from d2gl/vendor/lib. Those can't be
# linked here, so their sources are built instead: Detours 4.0.1, GLEW 2.1.0, glslang 13.1.1 and
# SPIRV-Cross (vulkan-sdk-1.3.268.0), plus d2gl/vendor/src/glslang/glslang.cpp, which replaces
# the unpublished wrapper inside vendor/lib/Release/glslang.lib.

CXX   := clang++
CC    := clang
HOST  := i686-w64-mingw32
STRIP := $(HOST)-strip
RC    := $(HOST)-windres
BUILD := build
DEPS  := deps
DEPB  := $(BUILD)/deps

MAKEFLAGS += -j$(shell nproc) --no-print-directory

# The same commit gives the same bytes: strip takes the PE timestamp from here.
export SOURCE_DATE_EPOCH := $(shell git log -1 --format=%ct 2>/dev/null || echo 0)

# -fasm-blocks, -fdeclspec:  MSVC __asm blocks and __declspec(naked) in d2/stubs.cpp
# -fno-auto-import:          keep the naked stubs free of the loads clang adds for imported data
# -msse2 -mfpmath=sse:       the projects' /arch:SSE2
# -femulated-tls:            thread_local through TlsAlloc/TlsGetValue, as in the GCC-built
#                            libraries, instead of the PE's implicit TLS (crashed on a player's
#                            Windows on the first thread_local, in stb_image)
ARCH     := --target=$(HOST) -msse2 -mfpmath=sse -femulated-tls
# UNICODE: the projects' CharacterSet is Unicode.
DEFINES  := -DWIN32 -DGLEW_STATIC -DNDEBUG -DGLIDE3X_EXPORTS -D_WINDOWS -D_USRDLL -DUNICODE -D_UNICODE
CXXFLAGS := $(ARCH) -std=c++20 -O2 -fms-extensions -fasm-blocks -fdeclspec -fno-auto-import \
	-Wno-invalid-token-paste -Wno-microsoft-cast -Wno-unused-value -Wno-nonportable-include-path \
	$(DEFINES) -Id2gl/src -Id2gl/vendor/include -Iglide3x/src

D2GL_SRC := $(addprefix d2gl/src/, app.cpp d2gl.cpp d2/common.cpp d2/funcs.cpp d2/stubs.cpp \
	graphic/command_buffer.cpp graphic/context.cpp graphic/frame_buffer.cpp graphic/object.cpp \
	graphic/pipeline.cpp graphic/texture.cpp graphic/uniform_buffer.cpp graphic/upscaler.cpp \
	helpers.cpp log.cpp modules/hd_cursor.cpp modules/loot_filter.cpp modules/hd_text.cpp modules/hd_text/glyph_set.cpp \
	modules/hd_text/font.cpp modules/mini_map.cpp modules/motion_prediction.cpp option/ini.cpp \
	option/menu.cpp patch.cpp win32.cpp)
IMGUI_SRC := $(addprefix d2gl/vendor/include/imgui/, imgui.cpp imgui_draw.cpp imgui_impl_opengl3.cpp \
	imgui_impl_win32.cpp imgui_tables.cpp imgui_widgets.cpp)
GLIDE_SRC := glide3x/src/main.cpp glide3x/src/wrapper.cpp glide3x/src/glide/glide3x.cpp \
	glide3x/src/glide/texture_manager.cpp

OBJ := $(patsubst %.cpp,$(BUILD)/obj/%.o,$(D2GL_SRC) $(IMGUI_SRC) $(GLIDE_SRC))
PCH := $(BUILD)/pch.h.pch

# Third-party code, built once by `make deps`.
WRAPPER_OBJ := $(BUILD)/obj/vendor/glslang.o
DETOURS_OBJ := $(DEPB)/detours/detours.o $(DEPB)/detours/disasm.o $(DEPB)/detours/modules.o
GLEW_OBJ    := $(DEPB)/glew/glew.o
GLSLANG_LIBS := $(addprefix $(DEPB)/glslang/, glslang/libglslang.a glslang/libMachineIndependent.a \
	glslang/libGenericCodeGen.a glslang/OSDependent/Windows/libOSDependent.a SPIRV/libSPIRV.a \
	glslang/libglslang-default-resource-limits.a)
SPVC_LIBS   := $(DEPB)/spirv-cross/libspirv-cross-glsl.a $(DEPB)/spirv-cross/libspirv-cross-core.a

LDFLAGS := $(ARCH) -shared -static -Wl,--dynamicbase -Wl,--nxcompat -Wl,--no-insert-timestamp \
	-Wl,--enable-stdcall-fixup
# dwmapi: imgui_impl_win32's alpha-compositing helper (unused, but the linker keeps it).
LIBS    := -lopengl32 -lversion -lwinmm -lgdi32 -luser32 -ladvapi32 -lshell32 -limm32 -ldwmapi

all: $(BUILD)/glide3x.dll

$(PCH): d2gl/src/pch.h
	@mkdir -p $(dir $@)
	@echo "  PCH   $<"
	@$(CXX) $(CXXFLAGS) -MMD -MP -MF $@.d -x c++-header $< -o $@

$(BUILD)/obj/%.o: %.cpp $(PCH)
	@mkdir -p $(dir $@)
	@echo "  CXX   $<"
	@$(CXX) $(CXXFLAGS) -MMD -MP -include-pch $(PCH) -c $< -o $@

# imgui doesn't use the precompiled header (NotUsing in d2gl.vcxitems): with GLEW included,
# its own GL loader would miss the GL 1.1 typedefs.
$(BUILD)/obj/d2gl/vendor/include/imgui/%.o: d2gl/vendor/include/imgui/%.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX   $<"
	@$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(WRAPPER_OBJ): d2gl/vendor/src/glslang/glslang.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX   $<"
	@$(CXX) $(ARCH) -std=c++20 -O2 -MMD -MP -Id2gl/vendor/include -I$(DEPS)/glslang \
		-I$(DEPB)/glslang/include -I$(DEPS)/spirv-cross -c $< -o $@

# The .rc file is UTF-16, which windres doesn't read.
$(BUILD)/glide3x.res.o: glide3x/glide3x.rc glide3x/resource.h
	@mkdir -p $(dir $@)
	@echo "  RC    $<"
	@iconv -f UTF-16 -t UTF-8 $< | sed '1s/^\xEF\xBB\xBF//' > $(BUILD)/glide3x.utf8.rc
	@$(RC) -c 65001 -Iglide3x -O coff $(BUILD)/glide3x.utf8.rc -o $@

$(BUILD)/glide3x.unstripped.dll: $(OBJ) $(WRAPPER_OBJ) $(BUILD)/glide3x.res.o glide3x/glide3x.mingw.def | deps-built
	@echo "  LINK  $@"
	@$(CXX) $(LDFLAGS) -o $@ glide3x/glide3x.mingw.def $(OBJ) $(WRAPPER_OBJ) $(BUILD)/glide3x.res.o \
		$(DETOURS_OBJ) $(GLEW_OBJ) -Wl,--start-group $(GLSLANG_LIBS) $(SPVC_LIBS) -Wl,--end-group \
		$(LIBS) 2> $@.log || { cat $@.log; exit 1; }

$(BUILD)/glide3x.dll: $(BUILD)/glide3x.unstripped.dll
	@$(STRIP) -o $@ $<
	@echo "  BUILT $@  $$(md5sum $@ | cut -c1-8)"

# --- third-party libraries ---------------------------------------------------------------------

DEP_CMAKE := -G Ninja -DCMAKE_TOOLCHAIN_FILE=$(CURDIR)/toolchain/mingw-i686.cmake -DCMAKE_BUILD_TYPE=Release

deps-built:
	@test -f $(DEPB)/spirv-cross/libspirv-cross-core.a -a -f $(DEPB)/glslang/SPIRV/libSPIRV.a \
		-a -f $(GLEW_OBJ) -a -f $(DEPB)/detours/modules.o || { echo "run 'make deps' first"; exit 1; }

deps: $(DETOURS_OBJ) $(GLEW_OBJ)
	cmake -S $(DEPS)/glslang -B $(DEPB)/glslang $(DEP_CMAKE) -DBUILD_SHARED_LIBS=OFF -DENABLE_OPT=OFF \
		-DGLSLANG_TESTS=OFF -DENABLE_GLSLANG_BINARIES=OFF -DENABLE_SPVREMAPPER=OFF -DENABLE_CTEST=OFF \
		-DGLSLANG_ENABLE_INSTALL=OFF -DENABLE_PCH=OFF
	ninja -C $(DEPB)/glslang
	cmake -S $(DEPS)/spirv-cross -B $(DEPB)/spirv-cross $(DEP_CMAKE) -DSPIRV_CROSS_STATIC=ON \
		-DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_CLI=OFF -DSPIRV_CROSS_ENABLE_TESTS=OFF \
		-DSPIRV_CROSS_ENABLE_HLSL=OFF -DSPIRV_CROSS_ENABLE_MSL=OFF -DSPIRV_CROSS_ENABLE_CPP=OFF \
		-DSPIRV_CROSS_ENABLE_REFLECT=OFF -DSPIRV_CROSS_ENABLE_C_API=OFF -DSPIRV_CROSS_ENABLE_UTIL=OFF \
		-DSPIRV_CROSS_SKIP_INSTALL=ON
	ninja -C $(DEPB)/spirv-cross

# Detours: only the attach/detach path. modules.cpp is replaced (see toolchain/detours_modules.cpp).
# _MSC_VER selects its dbghelp.h branch; the mingw headers don't define it.
DETOURS_FLAGS := $(ARCH) -std=c++17 -O2 -fms-extensions -w -D_MSC_VER=1930 -DWIN32_LEAN_AND_MEAN \
	-D_WIN32_WINNT=0x0601

$(DEPB)/detours/%.o: $(DEPS)/detours/src/%.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX   $<"
	@$(CXX) $(DETOURS_FLAGS) -c $< -o $@

$(DEPB)/detours/modules.o: toolchain/detours_modules.cpp
	@mkdir -p $(dir $@)
	@echo "  CXX   $<"
	@$(CXX) $(ARCH) -O2 -c $< -o $@

$(GLEW_OBJ): $(DEPS)/glew/src/glew.c
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(ARCH) -O2 -DGLEW_STATIC -DWIN32_LEAN_AND_MEAN -I$(DEPS)/glew/include -c $< -o $@

# Loot filter test (tests/loot_filter/test.cpp): needs wine and the client's .bin tables.
#   make test CLIENT=../client
CLIENT ?= ../client
$(BUILD)/loot_filter_test.exe: tests/loot_filter/test.cpp d2gl/src/modules/loot_filter.cpp d2gl/src/modules/loot_filter.h
	@mkdir -p $(dir $@)
	@echo "  CXX   $<"
	@$(CXX) $(ARCH) -std=c++20 -O1 -static -Itests/loot_filter/stub -Id2gl/src/modules -o $@ $<

test: $(BUILD)/loot_filter_test.exe
	@mkdir -p $(BUILD)/test
	cd $(BUILD)/test && env -u DISPLAY -u WAYLAND_DISPLAY WINEDEBUG=-all wine ../loot_filter_test.exe "Z:$(subst /,\\,$(abspath $(CLIENT)))\\Data\\global\\excel"

# the 1-pixel border of mod.glsl, rendered natively and offscreen with Mesa (EGL surfaceless)
$(BUILD)/frame_test: tests/frame/frame-test.cpp d2gl/src/graphic/shaders/mod.glsl.h
	@mkdir -p $(BUILD)
	clang++ -std=c++20 -O2 -DSHADER_H='"$(abspath d2gl/src/graphic/shaders/mod.glsl.h)"' $< -lEGL -lOpenGL -o $@

test-frame: $(BUILD)/frame_test
	env -u DISPLAY -u WAYLAND_DISPLAY LIBGL_ALWAYS_SOFTWARE=1 $(BUILD)/frame_test

# the boxes of item labels on the ground against D2Client's label placement, natively
$(BUILD)/label_box_test: tests/label_box/label-box-test.cpp d2gl/src/modules/hd_text/label_box.h
	@mkdir -p $(BUILD)
	clang++ -std=c++20 -O2 -Id2gl/src/modules $< -o $@

test-label: $(BUILD)/label_box_test
	$(BUILD)/label_box_test

# window and viewport sizes when the window takes the game's aspect (window_game_aspect), natively
$(BUILD)/window_size_test: tests/window_size/window-size-test.cpp d2gl/src/window_size.h
	@mkdir -p $(BUILD)
	clang++ -std=c++20 -O2 -Id2gl/src -Id2gl/vendor/include $< -o $@

test-window: $(BUILD)/window_size_test
	$(BUILD)/window_size_test

clean:
	rm -rf $(BUILD)/obj $(BUILD)/*.dll $(BUILD)/*.log $(BUILD)/*.o $(PCH)

distclean:
	rm -rf $(BUILD)

.PHONY: all deps deps-built test test-frame test-label test-window clean distclean

-include $(OBJ:.o=.d) $(WRAPPER_OBJ:.o=.d) $(PCH).d
