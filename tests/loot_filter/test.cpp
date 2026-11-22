// Test of d2gl/src/modules/loot_filter.cpp without the game: the D2Client packet and label tables
// and the chat are fakes, D2Common's ItemsTxt and ItemTypes come from the client's real .bin
// tables. Item packets are built field by field in the order D2ESRutils' D2ParseItem reads them
// (ESRutils/D2Hackit/Core/item.cpp), so the test also checks that both read the same bits.
//
//   make -C ../.. tests/loot_filter/test.exe        (or see the Makefile rule)
//   wine test.exe <client>/Data/global/excel        (in a folder it may write loot_filter\ to)
//   wine test.exe <client>/Data/global/excel <file> checks a filter file only
#include "pch.h"
#include "../../d2gl/src/modules/loot_filter.cpp"

using namespace d2gl;
using namespace d2gl::modules;

Version d2gl::test_version = Version::V_110;

static uint32_t packet_table[0xAE * 3];
static uint8_t label_table[32 * 0x120];
static std::vector<std::wstring> chat;
static std::vector<uint8_t> items_txt; // weapons + armor + misc records
static std::vector<uint8_t> item_types;
static uint8_t data_tables_struct[0x1000];
static uint8_t* data_tables_ptr = data_tables_struct;
static int game_starts = 0, item_packets = 0, sent_packets = 0;

static void __fastcall fakeGameStart(const uint8_t*) { game_starts++; }
static int __stdcall fakeSend(int, const uint8_t*, size_t size) { sent_packets++; return (int)size; }
static uintptr_t send_import = (uintptr_t)fakeSend; // D2Client's import slot
static void __fastcall fakeItemHandler(const uint8_t*) { item_packets++; }
static void __fastcall fakePrint(const wchar_t* text, int color) { chat.push_back(std::to_wstring(color) + L" " + text); }
static uint8_t* __stdcall fakeItemsTxt(int index)
{
	return index >= 0 && (size_t)(index + 1) * 424 <= items_txt.size() ? &items_txt[index * 424] : nullptr;
}

uintptr_t d2gl::helpers::getProcOffset(LPCSTR module, int offset)
{
	if (!strcmp(module, DLL_D2CLIENT)) {
		if (offset == v110::PACKET_TABLE) return (uintptr_t)packet_table;
		if (offset == v110::LABEL_TABLE) return (uintptr_t)label_table;
		if (offset == v110::PRINT_GAME_STRING) return (uintptr_t)fakePrint;
		if (offset == v110::NET_SEND_IMPORT) return (uintptr_t)&send_import;
	} else if (!strcmp(module, v110::D2NET)) {
		if (offset == v110::NET_SEND) return (uintptr_t)fakeSend;
	} else {
		if (offset == v110::GET_ITEMS_TXT) return (uintptr_t)fakeItemsTxt;
		if (offset == v110::DATA_TABLES) return (uintptr_t)&data_tables_ptr;
	}
	return 0;
}

static std::vector<uint8_t> readBin(const std::string& path, size_t record, int& count)
{
	std::ifstream f(path, std::ios::binary);
	std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), {});
	count = d.size() >= 4 ? *(int*)d.data() : 0;
	return d.size() >= 4 ? std::vector<uint8_t>(d.begin() + 4, d.begin() + 4 + count * record) : d;
}

// writes bits least significant first, as D2's bit streams
struct Writer {
	std::vector<uint8_t> b = std::vector<uint8_t>(64, 0);
	uint32_t pos = 0;
	void put(uint32_t v, int n)
	{
		for (int i = 0; i < n; i++, pos++)
			if (v >> i & 1)
				b[pos >> 3] |= 1 << (pos & 7);
	}
};

struct Spec {
	uint8_t action = 0;
	uint32_t id = 1;
	const char* code = "hax";
	bool eth = false, sock = false, ident = true, simple = false;
	int ilvl = 30, quality = 2;
	uint32_t gold = 0;
};

// The fields in D2ParseItem's order. Its flags, from bit 64: equipped, 2 unknown, in socket,
// identified, unknown, switch in, switch out, broken, unknown, potion, socketed, unknown, store,
// not in socket, unknown, ear, starter, 3 unknown, simple, ethereal, any, personalized, gamble,
// runeword, then 15 bits (rest of the flags, version and 2 more), the location (3), x, y.
static std::vector<uint8_t> itemPacket(const Spec& s)
{
	Writer w;
	w.put(0x9C, 8);
	w.put(s.action, 8);
	w.put(0, 8); // size, filled in below
	w.put(4, 8); // type
	w.put(s.id, 32);
	w.put(0, 1);
	w.put(0, 2);
	w.put(0, 1);
	w.put(s.ident, 1);
	w.put(0, 1);
	w.put(0, 1);
	w.put(0, 1);
	w.put(0, 1);
	w.put(0, 1);
	w.put(0, 1);
	w.put(s.sock, 1);
	w.put(0, 1);
	w.put(0, 1);
	w.put(0, 1);
	w.put(0, 1);
	w.put(0, 1); // ear
	w.put(0, 1);
	w.put(0, 3);
	w.put(s.simple, 1);
	w.put(s.eth, 1);
	w.put(0, 1);
	w.put(0, 1);
	w.put(0, 1);
	w.put(0, 1);
	w.put(0x5A5A & 0x7FFF, 15); // rest of the flags, version: must not matter
	w.put(3, 3);                 // location
	w.put(5123, 16);             // x
	w.put(4321, 16);             // y
	for (int i = 0; i < 4; i++)
		w.put(i < (int)strlen(s.code) ? s.code[i] : ' ', 8);
	if (!strcmp(s.code, "gld")) {
		const bool big = s.gold >= 4096;
		w.put(big, 1);
		w.put(s.gold, big ? 32 : 12);
	} else if (!s.simple) {
		w.put(0, 3);
		w.put(s.ilvl, 7);
		w.put(s.quality, 4);
		w.put(0, 2); // graphic, class flags
	}
	w.put(0, 16); // some padding, as stats would follow
	w.b[2] = (uint8_t)((w.pos + 7) / 8);
	w.b.resize(w.b[2]);
	return w.b;
}

static int failures = 0;
static void check(bool ok, const char* what)
{
	printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		failures++;
}

static uint32_t next_id = 100;
// sends the item through the hooked table entry: true if the game got it
static bool send(Spec s, uint32_t* id_out = nullptr)
{
	s.id = next_id++;
	if (id_out)
		*id_out = s.id;
	const auto p = itemPacket(s);
	const int before = item_packets;
	((packetHandler_t)packet_table[0x9C * 3])(p.data());
	return item_packets == before + 1;
}

// types a chat line (0x15, type, 0, text, the target's name, 0): true if it went to the server
static bool say(const char* text)
{
	std::vector<uint8_t> p = { 0x15, 0x01, 0x00 };
	p.insert(p.end(), text, text + strlen(text) + 1);
	p.push_back(0);
	p.push_back(0);
	const int before = sent_packets;
	const int result = ((sendPacket_t)send_import)(1, p.data(), p.size());
	return sent_packets == before + 1 && result == (int)p.size();
}

static bool chatHas(const wchar_t* text)
{
	for (auto& line : chat)
		if (line.find(text) != std::wstring::npos)
			return true;
	return false;
}

static void showChat()
{
	for (auto& line : chat)
		wprintf(L"     chat: %ls\n", line.c_str());
}

static void startGame()
{
	const uint8_t p[8] = { 0x01 };
	((packetHandler_t)packet_table[0x01 * 3])(p);
}

int main(int argc, char** argv)
{
	if (argc < 2) {
		printf("usage: test.exe <Data/global/excel folder>\n");
		return 2;
	}
	const std::string dir = argv[1];
	int n, total = 0;
	for (const char* f : { "weapons.bin", "armor.bin", "misc.bin" }) {
		auto r = readBin(dir + "\\" + f, 424, n);
		items_txt.insert(items_txt.end(), r.begin(), r.end());
		total += n;
	}
	item_types = readBin(dir + "\\itemtypes.bin", 228, n);
	*(uint8_t**)(data_tables_struct + v110::ITEM_TYPES) = item_types.data();
	*(int*)(data_tables_struct + v110::ITEM_TYPES_COUNT) = n;
	printf("%d items, %d item types\n", total, n);

	packet_table[0x01 * 3] = (uint32_t)fakeGameStart;
	packet_table[0x01 * 3 + 1] = 8;
	packet_table[0x9C * 3] = (uint32_t)fakeItemHandler;
	packet_table[0x9C * 3 + 1] = 0xFFFFFFFF;

	// the profiles folder, empty; the first tests use profile "first", chosen in profile.ini
	CreateDirectoryA("loot_filter", nullptr);
	for (const char* f : { "default.txt", "first.txt", "hell.txt", "Uber Run.txt", "notes.txt.bak", "profile.ini" })
		DeleteFileA((std::string("loot_filter\\") + f).c_str());
	RemoveDirectoryA("loot_filter\\old.txt");
	if (argc > 2)
		CopyFileA(argv[2], "loot_filter\\default.txt", FALSE);
	else
		std::ofstream("loot_filter\\profile.ini") << "[Profile]\nactive=first\n";

	auto& filter = LootFilter::Instance();
	filter.init();

	// test.exe <excel> <file>: only check a filter file (rules, lines skipped, unknown types)
	if (argc > 2) {
		startGame();
		send({ .code = "hax", .quality = 7 }); // resolves the item types
		filter.onGameFrame();
		for (auto& line : chat)
			wprintf(L"chat: %ls\n", line.c_str());
		return chat.size() == 1 && chat[0].rfind(L"4 ", 0) == 0 ? 0 : 1;
	}
	check(packet_table[0x9C * 3] != (uint32_t)fakeItemHandler && packet_table[0x01 * 3] != (uint32_t)fakeGameStart, "hooks installed in the packet table");
	check(send_import != (uintptr_t)fakeSend, "hook installed in the send import");

	// no file: everything passes; a chosen profile that's missing is reported
	startGame();
	check(game_starts == 1, "game start reaches the game");
	check(send({ .code = "hax" }), "no profile file: items pass");
	filter.onGameFrame();
	showChat();
	check(chat.size() == 1 && chatHas(L"profile 'first' not found"), "profile.ini's profile 'first' missing: reported");

	chat.clear();
	std::ofstream("loot_filter\\first.txt") <<
		"# test rules\n"
		"show code=r33 color=orange size=1.5 frame=FFD700 bg=00000080   # Zod\n"
		"hide type=weap quality=normal,superior,inferior !eth !sock\n"
		"show type=weap quality=unique color=gold frame=gold\n"
		"hide gold<500\n"
		"show type=ring,amul quality=rare frame=yellow\n"
		"hide code=hp1,mp1\n"
		"hide type=char quality=magic ilvl<30\n"
		"bogus line here\n"
		"hide qualty=normal\n"
		"show type=xyzw\n"
		"hide color=red\n";
	chat.clear();
	startGame();
	filter.onGameFrame();
	for (auto& line : chat)
		wprintf(L"     chat: %ls\n", line.c_str());
	check(chat.size() == 4 && chat[0].find(L"8 rules") != std::wstring::npos && chat[0].find(L"3 lines skipped") != std::wstring::npos, "8 rules loaded, 3 lines reported");

	uint32_t id;
	check(!send({ .code = "hax", .quality = 2 }), "normal hand axe hidden");
	check(!send({ .code = "hax", .quality = 3 }), "superior hand axe hidden");
	check(send({ .code = "hax", .eth = true, .quality = 2 }), "ethereal normal hand axe shown");
	check(send({ .code = "hax", .sock = true, .quality = 2 }), "socketed normal hand axe shown");
	check(send({ .code = "cap", .quality = 2 }), "normal cap (armor) shown");
	check(send({ .action = 2, .code = "hax", .quality = 2 }), "hand axe dropped by a player shown");
	check(send({ .code = "hax", .quality = 7 }, &id) && filter.getItemStyle(id) && filter.getItemStyle(id)->text_color == 0xDFB679FF && filter.getItemStyle(id)->frame_color == 0xDFB679FF, "unique hand axe: gold text, gold frame");
	check(send({ .code = "hax", .quality = 4 }, &id) && !filter.getItemStyle(id), "magic hand axe shown, no style");
	check(!send({ .code = "gld", .gold = 499 }), "499 gold hidden");
	check(send({ .code = "gld", .gold = 500 }), "500 gold shown");
	check(send({ .code = "gld", .gold = 100000 }), "100000 gold shown (32-bit amount)");
	check(send({ .code = "zrn", .quality = 6 }, &id) && filter.getItemStyle(id) && filter.getItemStyle(id)->frame_color == 0xEBEB75FF, "rare Amazon ring: yellow frame (type ring via zrin)");
	check(send({ .code = "rin", .quality = 4 }, &id) && !filter.getItemStyle(id), "magic ring shown, no style");
	{
		const auto ok = send({ .code = "r33", .simple = true }, &id);
		const auto s = filter.getItemStyle(id);
		check(ok && s && s->text_color == 0xFFB200FF && s->size == 1.5f && s->frame_color == 0xFFD700FF && s->bg_color == 0x00000080, "Zod rune: orange, size 1.5, frame, background");
	}
	check(!send({ .code = "hp1", .simple = true }), "minor healing potion hidden");
	check(!send({ .code = "cm1", .ilvl = 20, .quality = 4 }), "magic small charm ilvl 20 hidden");
	check(send({ .code = "cm1", .ilvl = 30, .quality = 4 }), "magic small charm ilvl 30 shown");
	check(send({ .code = "cm2", .ilvl = 10, .quality = 6 }), "rare large charm ilvl 10 shown");
	chat.clear();
	filter.onGameFrame();
	check(chat.size() == 1 && chat[0].find(L"xyzw") != std::wstring::npos, "unknown item type reported once");

	// labels: the style is found from the name's place in D2Client's label table
	{
		send({ .code = "r33", .simple = true }, &id);
		d2::UnitAny unit = { 4, 0, id };
		uint8_t* entry = label_table + 3 * 0x120;
		*(d2::UnitAny**)(entry + v110::LABEL_UNIT) = &unit;
		const auto s = filter.getLabelStyle((const wchar_t*)(entry + v110::LABEL_NAME));
		check(s && s->size == 1.5f, "label table entry 3: style found");
		check(!filter.getLabelStyle((const wchar_t*)(entry + v110::LABEL_NAME + 2)), "not a label name: no style");
		check(!filter.getLabelStyle(L"some other text"), "text outside the table: no style");
	}

	// a new game forgets the styles; an unchanged file isn't reported again
	chat.clear();
	startGame();
	filter.onGameFrame();
	check(!filter.getItemStyle(id), "new game: styles cleared");
	check(chat.empty(), "unchanged file: no chat message");
	check(!send({ .code = "hax", .quality = 1 }), "still filtering in the next game");

	// tiers, from the column of normcode/ubercode/ultracode that holds the item's code
	std::ofstream("loot_filter\\first.txt") <<
		"hide tier=normal quality=magic\n"
		"show tier=elite frame=gold\n"
		"hide tier=exc type=armo\n"
		"hide tier=uber\n";
	filter.onGameFrame(); // messages still queued from the game before
	chat.clear();
	startGame();
	filter.onGameFrame();
	for (auto& line : chat)
		wprintf(L"     chat: %ls\n", line.c_str());
	check(chat.size() == 2 && chat[0].find(L"3 rules") != std::wstring::npos && chat[0].find(L"1 line skipped") != std::wstring::npos && chat[1].find(L"unknown tier 'uber'") != std::wstring::npos, "tier rules: 3 loaded, unknown tier reported");
	check(!send({ .code = "hax", .quality = 4 }), "magic hand axe (normal tier) hidden");
	check(send({ .code = "hax", .quality = 6 }, &id) && !filter.getItemStyle(id), "rare hand axe shown, no style");
	check(send({ .code = "0ha", .quality = 4 }, &id) && filter.getItemStyle(id) && filter.getItemStyle(id)->frame_color == 0xDFB679FF, "magic elite hand axe: gold frame");
	check(send({ .code = "9ha", .quality = 2 }, &id) && !filter.getItemStyle(id), "exceptional hand axe (weapon) shown");
	check(!send({ .code = "xap", .quality = 2 }), "exceptional cap (armor) hidden");
	check(send({ .code = "yap", .quality = 2 }, &id) && filter.getItemStyle(id), "elite cap: frame");
	check(send({ .code = "cm1", .ilvl = 30, .quality = 4 }), "magic small charm (no tier) shown");
	check(send({ .code = "qf1", .quality = 4 }), "magic Khalim's Flail (no tier) shown");

	// item level ranges: two ilvl conditions in one rule, or a plain show rule above
	std::ofstream("loot_filter\\first.txt") <<
		"show code=cm1 quality=unique ilvl>=35 ilvl<70 frame=gold\n"
		"show code=cm3 quality=unique ilvl<35\n"
		"show code=cm3 quality=unique ilvl<70 frame=green\n";
	startGame();
	filter.onGameFrame();
	check(send({ .code = "cm1", .ilvl = 34, .quality = 7 }, &id) && !filter.getItemStyle(id), "range: small charm ilvl 34 not styled");
	check(send({ .code = "cm1", .ilvl = 35, .quality = 7 }, &id) && filter.getItemStyle(id), "range: small charm ilvl 35 styled");
	check(send({ .code = "cm1", .ilvl = 69, .quality = 7 }, &id) && filter.getItemStyle(id), "range: small charm ilvl 69 styled");
	check(send({ .code = "cm1", .ilvl = 70, .quality = 7 }, &id) && !filter.getItemStyle(id), "range: small charm ilvl 70 not styled");
	check(send({ .code = "cm3", .ilvl = 34, .quality = 7 }, &id) && !filter.getItemStyle(id), "order: grand charm ilvl 34 not styled");
	check(send({ .code = "cm3", .ilvl = 35, .quality = 7 }, &id) && filter.getItemStyle(id), "order: grand charm ilvl 35 styled");
	check(send({ .code = "cm3", .ilvl = 70, .quality = 7 }, &id) && !filter.getItemStyle(id), "order: grand charm ilvl 70 not styled");

	// profiles: the .txt files in loot_filter\, switched with chat commands
	std::ofstream("loot_filter\\default.txt") << "hide code=hax\n";
	std::ofstream("loot_filter\\hell.txt") << "show type=weap quality=unique frame=gold\nhide type=weap quality=normal\n";
	std::ofstream("loot_filter\\Uber Run.txt") << "show code=9ha frame=red\n";
	std::ofstream("loot_filter\\notes.txt.bak") << "not a profile\n";
	CreateDirectoryA("loot_filter\\old.txt", nullptr);
	check(say("hello"), "chat line sent");
	check(say(".filterx"), "'.filterx' sent");
	check(say("..filter profile hell"), "'..filter' sent (D2Hackit's escape)");
	check(say(".load gamble"), "other dot commands sent");
	filter.onGameFrame();
	chat.clear();

	check(!say(".filter listprofiles"), "'.filter listprofiles' not sent");
	filter.onGameFrame();
	showChat();
	check(chat.size() == 2 && chat[1] == L"0   default, first (active), hell, Uber Run", "profiles listed: sorted, active marked, no .bak, no folder");

	uint32_t axe;
	check(send({ .code = "9ha", .quality = 7 }, &axe) && !filter.getItemStyle(axe), "unique exceptional hand axe on the ground, no style");
	chat.clear();
	check(!say(".FILTER profile HELL"), "'.FILTER profile HELL' not sent");
	filter.onGameFrame();
	showChat();
	check(chat.size() == 3 && chatHas(L"profile 'hell', 2 rules.") && chat[1].find(L"Colors and styles apply now.") != std::wstring::npos && chat[2].find(L"leave the area and come back") != std::wstring::npos, "hell loaded, named as its file; the note on hiding");
	check(filter.getItemStyle(axe) && filter.getItemStyle(axe)->frame_color == 0xDFB679FF, "the axe on the ground restyled by hell: gold frame");
	check(send({ .code = "hax", .quality = 7 }, &id) && filter.getItemStyle(id), "hell: unique hand axe shown, gold frame");
	check(!send({ .code = "hax", .quality = 2 }), "hell: normal hand axe hidden");
	{
		char saved[64] = { 0 };
		GetPrivateProfileStringA("Profile", "active", "", saved, sizeof(saved), fullPath(PROFILE_INI).c_str());
		check(!strcmp(saved, "hell"), "profile.ini: active=hell");
	}

	chat.clear();
	check(!say(".filter profile  uber run.txt "), "'.filter profile uber run.txt' not sent");
	filter.onGameFrame();
	showChat();
	check(chat.size() == 3 && chatHas(L"profile 'Uber Run', 1 rule."), "a name with a space and .txt");
	check(filter.getItemStyle(axe) && filter.getItemStyle(axe)->frame_color == 0xFE6950FF, "the axe restyled by Uber Run: red frame");
	check(!filter.getItemStyle(id), "the unique hand axe: Uber Run has no style for it");

	chat.clear();
	say(".filter profile default");
	check(!filter.getItemStyle(axe), "default: no styles");
	check(!send({ .code = "hax", .quality = 7 }), "default: unique hand axe hidden");
	say(".filter profile nope");
	say(".filter profile ..\\loot_filter\\hell");
	say(".filter profile");
	filter.onGameFrame();
	showChat();
	check(chat.size() == 6 && chatHas(L"no profile 'nope'") && chatHas(L"no profile '..\\loot_filter\\hell'") && chat[5].find(L"profile 'default', 1 rule.") != std::wstring::npos, "unknown names refused (no note), a path too; the active profile shown (no note)");

	chat.clear();
	check(!say(".filter"), "'.filter' alone not sent");
	filter.onGameFrame();
	check(chat.size() == 4 && chatHas(L"Loot filter commands:"), "'.filter': the commands");
	chat.clear();
	say(".filter bogus");
	filter.onGameFrame();
	check(chat.size() == 5 && chatHas(L"unknown command 'bogus'"), "'.filter bogus': unknown, then the commands");

	// the choice lasts into the next game; a profile file that goes away is reported once
	say(".filter profile hell");
	filter.onGameFrame();
	chat.clear();
	startGame();
	filter.onGameFrame();
	check(chat.empty(), "next game, file unchanged: no message");
	check(!send({ .code = "hax", .quality = 2 }), "next game: still hell");
	DeleteFileA("loot_filter\\hell.txt");
	startGame();
	filter.onGameFrame();
	showChat();
	check(chat.size() == 1 && chatHas(L"profile 'hell' not found"), "hell.txt deleted: reported");
	check(send({ .code = "hax", .quality = 2 }), "filter off: items pass");
	chat.clear();
	startGame();
	filter.onGameFrame();
	check(chat.empty(), "still missing: not reported again");

	printf("%s: %d failures\n", failures ? "FAILED" : "PASSED", failures);
	return failures ? 1 : 0;
}
