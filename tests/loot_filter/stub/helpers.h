// Stand-in for d2gl/src/helpers.h: the version is 1.10f, module offsets come from the test.
#pragma once
#define DLL_D2CLIENT "d2client.dll"
#define DLL_D2COMMON "d2common.dll"
namespace d2gl {
enum class Version { V_109d, V_110, V_114d };
extern Version test_version;
namespace helpers {
uintptr_t getProcOffset(LPCSTR module, int offset);
}
}
#define isVerNot(ver) (d2gl::test_version != d2gl::Version::ver)
