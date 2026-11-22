// Replaces deps/detours/src/modules.cpp for the mingw build. D2GL only attaches and detaches
// hooks, and of modules.cpp that path needs only DetourGetModuleSize. The original guards its
// header reads with SEH (__try/__except), which clang doesn't support for mingw on x86, so this
// version checks that the headers are readable with VirtualQuery instead.
#include <windows.h>

static bool readable(const void* p, SIZE_T n)
{
	MEMORY_BASIC_INFORMATION mbi;
	const BYTE* b = (const BYTE*)p;
	while (n) {
		if (!VirtualQuery(b, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
			return false;
		const SIZE_T left = (const BYTE*)mbi.BaseAddress + mbi.RegionSize - b;
		if (left >= n)
			return true;
		b += left;
		n -= left;
	}
	return true;
}

extern "C" ULONG WINAPI DetourGetModuleSize(HMODULE hModule)
{
	PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)(hModule ? hModule : GetModuleHandleW(NULL));
	if (!readable(dos, sizeof(*dos)) || dos->e_magic != IMAGE_DOS_SIGNATURE) {
		SetLastError(ERROR_BAD_EXE_FORMAT);
		return 0;
	}
	PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)((PBYTE)dos + dos->e_lfanew);
	if (!readable(nt, sizeof(*nt))) {
		SetLastError(ERROR_EXE_MARKED_INVALID);
		return 0;
	}
	if (nt->Signature != IMAGE_NT_SIGNATURE) {
		SetLastError(ERROR_INVALID_EXE_SIGNATURE);
		return 0;
	}
	if (nt->FileHeader.SizeOfOptionalHeader == 0) {
		SetLastError(ERROR_EXE_MARKED_INVALID);
		return 0;
	}
	SetLastError(NO_ERROR);
	return nt->OptionalHeader.SizeOfImage;
}
