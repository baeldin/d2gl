#!/bin/sh
# Fetches the third-party sources the mingw build needs into deps/ (git-ignored through
# .git/info/exclude). Run from the repository root, then `make deps`.
set -eu
mkdir -p deps
cd deps

clone() { # dir url tag commit
	if [ ! -d "$1" ]; then
		git clone -q --depth 1 -b "$3" "$2" "$1"
	fi
	test "$(git -C "$1" rev-parse HEAD)" = "$4" || { echo "$1: not at $4" >&2; exit 1; }
}

clone detours     https://github.com/microsoft/Detours.git      v4.0.1                e4bfd6b03e50de46b47abfbd1e46b384f0c5f833
clone glslang     https://github.com/KhronosGroup/glslang.git    13.1.1                36d08c0d940cf307a23928299ef52c7970d8cee6
clone spirv-cross https://github.com/KhronosGroup/SPIRV-Cross.git vulkan-sdk-1.3.268.0 2de1265fca722929785d9acdec4ab728c47a0254

# GLEW 2.1.0: its glew.h/wglew.h are the ones vendored in d2gl/vendor/include/GL.
if [ ! -f glew/src/glew.c ]; then
	mkdir -p glew-dl glew
	curl -sSL -o glew-dl/glew-2.1.0.tgz https://github.com/nigels-com/glew/releases/download/glew-2.1.0/glew-2.1.0.tgz
	echo "04de91e7e6763039bc11940095cd9c7f880baba82196a7765f727ac05a993c95  glew-dl/glew-2.1.0.tgz" | sha256sum -c -
	tar -xzf glew-dl/glew-2.1.0.tgz -C glew --strip-components=1
fi
echo "deps ready"
