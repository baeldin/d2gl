// Calls glslang::getGLSLCode from the released glide3x.dll (MSVC, RVA 0xAA7F0) and from the
// rewrite (linked in), on the same inputs, and writes both results.
// usage: harness.exe d2vidtst <release glide3x.dll> <input dir> <output dir> <major> <minor> <file>...
// "d2vidtst" makes the release DLL's dllAttach return at once.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include <glslang/glslang.h>

struct MsvcString {
	union {
		char buf[16];
		char* ptr;
	};
	uint32_t size;
	uint32_t cap;
};
static_assert(sizeof(MsvcString) == 24, "MSVC std::string is 24 bytes on x86");

static MsvcString make(const std::string& v)
{
	MsvcString s;
	memset(&s, 0, sizeof(s));
	s.size = (uint32_t)v.size();
	if (v.size() < 16) {
		memcpy(s.buf, v.data(), v.size());
		s.cap = 15;
	} else {
		s.ptr = (char*)calloc(v.size() + 1, 1);
		memcpy(s.ptr, v.data(), v.size());
		s.cap = (uint32_t)v.size();
	}
	return s;
}

static std::string read(const MsvcString* s)
{
	return std::string(s->cap > 15 ? s->ptr : s->buf, s->size);
}

typedef void*(__cdecl* GetGLSLCode_t)(void* ret, uint32_t stage, uint32_t version, const MsvcString* src, const MsvcString* id);

static std::string dump(bool ok, const std::string& src, const std::string& err, std::vector<std::string> samplers, std::map<std::string, std::string> uniforms)
{
	std::ostringstream o;
	o << "result: " << ok << "\nerr: " << err << "\nsamplers:";
	for (auto& s : samplers)
		o << " " << s;
	o << "\nuniforms:";
	for (auto& u : uniforms)
		o << " " << u.first << "=" << u.second;
	o << "\n----\n" << src;
	return o.str();
}

int main(int argc, char** argv)
{
	if (argc < 8)
		return 2;
	HMODULE mod = LoadLibraryA(argv[2]);
	if (!mod) {
		printf("LoadLibrary failed %lu\n", GetLastError());
		return 1;
	}
	auto release = (GetGLSLCode_t)((uintptr_t)mod + 0xAA7F0);
	const std::string in = argv[3], out = argv[4];
	const uint8_t major = (uint8_t)atoi(argv[5]), minor = (uint8_t)atoi(argv[6]);

	for (int i = 7; i < argc; i++) {
		const std::string name = argv[i];
		std::ifstream f(in + "\\" + name, std::ios::binary);
		std::stringstream ss;
		ss << f.rdbuf();
		const std::string source = ss.str();
		const bool frag = name.size() > 5 && name.substr(name.size() - 5) == ".frag";

		// release
		alignas(8) static uint8_t res[0x100];
		memset(res, 0, sizeof(res));
		MsvcString src = make(source), id = make("");
		std::string rel_out;
		release(res, frag ? 1 : 0, major | (minor << 8), &src, &id);
		{
			bool ok = res[0] != 0;
			std::string s = read((MsvcString*)(res + 0x04)), e = read((MsvcString*)(res + 0x1c));
			std::vector<std::string> smp;
			auto b = *(MsvcString**)(res + 0x34), en = *(MsvcString**)(res + 0x38);
			for (auto p = b; p && p < en; p++)
				smp.push_back(read(p));
			std::map<std::string, std::string> uni;
			// unordered_map: float max_load_factor, then std::list {head, size}; node = {next, prev, key, value}
			uint8_t* head = *(uint8_t**)(res + 0x44);
			for (uint8_t* n = head ? *(uint8_t**)head : nullptr; n && n != head; n = *(uint8_t**)n)
				uni[read((MsvcString*)(n + 8))] = read((MsvcString*)(n + 0x20));
			rel_out = dump(ok, s, e, smp, uni);
		}

		// rewrite
		std::string new_out;
		try {
			auto r = glslang::getGLSLCode(frag ? glslang::ShaderStage::Fragment : glslang::ShaderStage::Vertex, { major, minor }, source);
			std::map<std::string, std::string> uni(r.uniforms.begin(), r.uniforms.end());
			new_out = dump(r.result, r.source, r.err_msg, r.samplers, uni);
		} catch (...) {
			new_out = "EXCEPTION\n";
		}

		std::ofstream(out + "\\" + name + ".release", std::ios::binary) << rel_out;
		std::ofstream(out + "\\" + name + ".rewrite", std::ios::binary) << new_out;
		printf("%s %s\n", name.c_str(), rel_out == new_out ? "same" : "DIFF");
		fflush(stdout);
	}
	return 0;
}
