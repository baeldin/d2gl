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
#include "loot_filter.h"
#include "d2/common.h"
#include "d2/funcs.h"
#include "helpers.h"

namespace d2gl::modules {

// 1.10f addresses, relative to the DLL. All checked against ESR's DLLs.
namespace v110 {
// D2Client: the game-packet handler table, 12-byte entries { handler, size (-1: variable), ? },
// called as handler(ecx = packet) by the dispatcher at D2Client+0x150B0.
constexpr int PACKET_TABLE = 0xD6270;
constexpr int PACKET_ENTRY = 12;
// D2Client: the ground-label table filled by the Alt-labels builder (D2Client+0x69F60), up to 32
// entries: +0x10 the item unit, +0x14 its name (wchar_t[128]).
constexpr int LABEL_TABLE = 0x117028;
constexpr int LABEL_ENTRY = 0x120;
constexpr int LABEL_COUNT = 32;
constexpr int LABEL_UNIT = 0x10;
constexpr int LABEL_NAME = 0x14;
// D2Client: print a line into the chat, fastcall (text, color).
constexpr int PRINT_GAME_STRING = 0x7C600;
// D2Client: its import slot for D2Net #10005, through which D2Client sends every game packet,
// stdcall (connection, packet, size). D2Hackit patches the function's first bytes, after the
// slot, so a hook here sees a chat line before D2Hackit's '.' commands do.
constexpr int NET_SEND_IMPORT = 0xCDB08;
constexpr char D2NET[] = "d2net.dll";
constexpr int NET_SEND = -10005;
// D2Common #10600: ItemsTxt record by index (NULL past the end), stdcall. Records: code at 0x80
// (4 bytes, space-padded), normcode/ubercode/ultracode after it at 0x84/0x88/0x8C, ItemTypes ids
// type/type2 as WORDs at 0x11E/0x120.
constexpr int GET_ITEMS_TXT = -10600;
constexpr int ITEMS_CODE = 0x80;
constexpr int ITEMS_TYPE = 0x11E;
// D2Common: sgptDataTables; ItemTypes records at +0xBF8, count at +0xBFC. A record is 228 bytes:
// code at +0, Equiv1/Equiv2 as WORDs at +4/+6 (0 = none).
constexpr int DATA_TABLES = 0x96A20;
constexpr int ITEM_TYPES = 0xBF8;
constexpr int ITEM_TYPES_COUNT = 0xBFC;
constexpr int ITEM_TYPE_SIZE = 228;
constexpr int ITEM_TYPE_EQUIV = 4;
}

enum ItemAction : uint8_t {
	NewGround = 0x00, // dropped by a monster or the game
	Drop = 0x02,      // dropped by a player
	OldGround = 0x03, // already on the ground when it comes into view
};

// Profiles: loot_filter\<name>.txt in the game folder; the chosen one in loot_filter\profile.ini.
static constexpr char PROFILE_DIR[] = "loot_filter\\";
static constexpr char PROFILE_INI[] = "loot_filter\\profile.ini";
static constexpr char DEFAULT_PROFILE[] = "default";

typedef void(__fastcall* packetHandler_t)(const uint8_t* packet);
typedef void(__fastcall* printGameString_t)(const wchar_t* text, int color);
typedef uint8_t*(__stdcall* getItemsTxt_t)(int index);
typedef int(__stdcall* sendPacket_t)(int connection, const uint8_t* packet, size_t size);

static packetHandler_t game_start_handler = nullptr;
static packetHandler_t item_handler = nullptr;
static sendPacket_t send_packet = nullptr;
static printGameString_t printGameString = nullptr;
static getItemsTxt_t getItemsTxt = nullptr;
static uintptr_t data_tables = 0;

static void __fastcall gameStartHooked(const uint8_t* packet)
{
	LootFilter::Instance().onGameStart();
	game_start_handler(packet);
}

static void __fastcall itemHooked(const uint8_t* packet)
{
	if (LootFilter::Instance().onItemPacket(packet))
		item_handler(packet);
}

// a .filter command isn't sent: 0, as D2Net returns when nothing went out
static int __stdcall sendPacketHooked(int connection, const uint8_t* packet, size_t size)
{
	if (packet && size > 3 && packet[0] == 0x15 && !LootFilter::Instance().onChatPacket(packet, size))
		return 0;
	return send_packet(connection, packet, size);
}

// 4 characters, lower case, padded with spaces, as one little-endian word (the packet's layout)
static uint32_t packCode(const char* s, size_t len)
{
	uint32_t code = 0;
	for (size_t i = 0; i < 4; i++) {
		char c = i < len ? s[i] : ' ';
		if (c == 0)
			c = ' ';
		code |= (uint32_t)(uint8_t)tolower((uint8_t)c) << (i * 8);
	}
	return code;
}

static std::wstring widen(const std::string& s)
{
	return std::wstring(s.begin(), s.end());
}

static std::string lower(std::string s)
{
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)tolower(c); });
	return s;
}

static std::string trim(const std::string& s)
{
	const size_t start = s.find_first_not_of(" \t");
	return start == std::string::npos ? "" : s.substr(start, s.find_last_not_of(" \t") - start + 1);
}

// GetPrivateProfileString looks in the Windows folder for a relative path
static std::string fullPath(const char* path)
{
	char full[MAX_PATH];
	const DWORD n = GetFullPathNameA(path, MAX_PATH, full, nullptr);
	return n && n < MAX_PATH ? std::string(full) : std::string(path);
}

static std::vector<std::string> splitList(const std::string& s)
{
	std::vector<std::string> out;
	size_t start = 0;
	while (start <= s.size()) {
		size_t end = s.find(',', start);
		if (end == std::string::npos)
			end = s.size();
		if (end > start)
			out.push_back(s.substr(start, end - start));
		start = end + 1;
	}
	return out;
}

static bool parseInt(const std::string& s, int64_t& out)
{
	if (s.empty())
		return false;
	char* end = nullptr;
	out = strtoll(s.c_str(), &end, 10);
	return end && *end == 0;
}

// RRGGBB or RRGGBBAA (an optional # in front), or one of the game's text colors by name
static bool parseColor(std::string s, uint32_t& out)
{
	static const std::map<std::string, uint32_t> names = {
		{ "white", 0xFEFEFEFF }, { "red", 0xFE6950FF }, { "green", 0x25FE00FF }, { "blue", 0x7B7BFEFF },
		{ "gold", 0xDFB679FF }, { "gray", 0x7B7B7BFF }, { "grey", 0x7B7B7BFF }, { "black", 0x000000FF },
		{ "tan", 0xD9CD8EFF }, { "orange", 0xFFB200FF }, { "yellow", 0xEBEB75FF }, { "darkgreen", 0x008C00FF },
		{ "purple", 0xB700FFFF },
	};
	s = lower(s);
	if (auto it = names.find(s); it != names.end()) {
		out = it->second;
		return true;
	}
	if (!s.empty() && s[0] == '#')
		s.erase(0, 1);
	if ((s.size() != 6 && s.size() != 8) || s.find_first_not_of("0123456789abcdef") != std::string::npos)
		return false;
	out = (uint32_t)strtoul(s.c_str(), nullptr, 16);
	if (s.size() == 6)
		out = (out << 8) | 0xFF;
	return out != 0;
}

void LootFilter::init()
{
	if (isVerNot(V_110))
		return;

	m_labels = helpers::getProcOffset(DLL_D2CLIENT, v110::LABEL_TABLE);
	printGameString = (printGameString_t)helpers::getProcOffset(DLL_D2CLIENT, v110::PRINT_GAME_STRING);
	getItemsTxt = (getItemsTxt_t)helpers::getProcOffset(DLL_D2COMMON, v110::GET_ITEMS_TXT);
	data_tables = helpers::getProcOffset(DLL_D2COMMON, v110::DATA_TABLES);

	const auto table = (uint32_t*)helpers::getProcOffset(DLL_D2CLIENT, v110::PACKET_TABLE);
	if (!table || !m_labels || !printGameString || !getItemsTxt || !data_tables)
		return;

	// 0x01 (game flags) opens every game; 0x9C carries ground items. Their sizes: 8, variable.
	uint32_t* start_entry = table + 0x01 * v110::PACKET_ENTRY / 4;
	uint32_t* item_entry = table + 0x9C * v110::PACKET_ENTRY / 4;
	if (start_entry[1] != 8 || item_entry[1] != 0xFFFFFFFF || !start_entry[0] || !item_entry[0]) {
		error_log("Loot filter: D2Client's packet table looks different, filter not installed.");
		return;
	}

	DWORD protect;
	VirtualProtect(start_entry, (item_entry - start_entry + 1) * sizeof(uint32_t), PAGE_READWRITE, &protect);
	game_start_handler = (packetHandler_t)start_entry[0];
	item_handler = (packetHandler_t)item_entry[0];
	start_entry[0] = (uint32_t)gameStartHooked;
	item_entry[0] = (uint32_t)itemHooked;
	VirtualProtect(start_entry, (item_entry - start_entry + 1) * sizeof(uint32_t), protect, &protect);

	// the profile chosen last time; a name only, no path
	char name[MAX_PATH] = { 0 };
	GetPrivateProfileStringA("Profile", "active", "", name, sizeof(name), fullPath(PROFILE_INI).c_str());
	const std::string chosen = trim(name);
	m_chosen = !chosen.empty() && chosen.find_first_of("\\/:") == std::string::npos;
	setProfile(m_chosen ? chosen : DEFAULT_PROFILE);

	// the chat commands
	const auto slot = (uintptr_t*)helpers::getProcOffset(DLL_D2CLIENT, v110::NET_SEND_IMPORT);
	const uintptr_t send = helpers::getProcOffset(v110::D2NET, v110::NET_SEND);
	if (slot && send && *slot == send) {
		VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protect);
		send_packet = (sendPacket_t)*slot;
		*slot = (uintptr_t)sendPacketHooked;
		VirtualProtect(slot, sizeof(*slot), protect, &protect);
	} else
		error_log("Loot filter: D2Client's import of D2Net's send function looks different, no .filter commands.");

	trace_log("Loot filter installed (profile %s, %s).", m_profile.c_str(), m_file.c_str());
}

void LootFilter::onGameStart()
{
	m_styles.clear();
	m_items.clear();
	m_code_info.clear();
	m_types_resolved = false;
	load();
}

void LootFilter::setProfile(const std::string& name)
{
	m_profile = name;
	m_file = PROFILE_DIR + name + ".txt";
	m_file_stamp = 0; // read on the next load()
}

// The profiles: the .txt files in loot_filter\, without the extension, sorted
std::vector<std::string> LootFilter::listProfiles()
{
	std::vector<std::string> names;
	WIN32_FIND_DATAA data;
	const HANDLE find = FindFirstFileA((std::string(PROFILE_DIR) + "*.txt").c_str(), &data);
	if (find == INVALID_HANDLE_VALUE)
		return names;
	do {
		// "*.txt" also finds longer extensions through their 8.3 names
		const std::string file = data.cFileName;
		if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && file.size() > 4 && lower(file.substr(file.size() - 4)) == ".txt")
			names.push_back(file.substr(0, file.size() - 4));
	} while (FindNextFileA(find, &data));
	FindClose(find);
	std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
	return names;
}

void LootFilter::load()
{
	WIN32_FILE_ATTRIBUTE_DATA attr;
	if (!GetFileAttributesExA(m_file.c_str(), GetFileExInfoStandard, &attr) || (attr.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
		// said once; not at all when the default profile is missing and nothing was chosen
		if (!m_missing && (m_active || m_chosen))
			message(L"Loot filter: profile '" + widen(m_profile) + L"' not found (" + widen(m_file) + L"), filter off.", 1);
		m_missing = true;
		m_rules.clear();
		m_active = false;
		m_file_stamp = 0;
		return;
	}
	m_missing = false;

	// read again only when the file changed; report only then
	const uint64_t stamp = ((uint64_t)attr.ftLastWriteTime.dwHighDateTime << 32 | attr.ftLastWriteTime.dwLowDateTime) ^ ((uint64_t)attr.nFileSizeLow << 1);
	if (stamp == m_file_stamp)
		return;
	m_file_stamp = stamp;

	std::ifstream file(m_file, std::ios::binary);
	std::vector<Rule> rules;
	std::vector<std::string> errors;
	std::string line;
	int line_no = 0;
	while (std::getline(file, line)) {
		line_no++;
		Rule rule;
		std::string error;
		if (!parseRule(line, line_no, rule, error)) {
			errors.push_back("line " + std::to_string(line_no) + ": " + error);
			continue;
		}
		if (rule.line)
			rules.push_back(std::move(rule));
	}

	m_rules = std::move(rules);
	m_active = !m_rules.empty();
	m_types_resolved = false; // the new rules' type ids

	auto count = [](size_t n, const wchar_t* one, const wchar_t* more) { return std::to_wstring(n) + L" " + (n == 1 ? one : more); };
	message(L"Loot filter: profile '" + widen(m_profile) + L"', " + count(m_rules.size(), L"rule", L"rules") + (errors.empty() ? L"." : L", " + count(errors.size(), L"line", L"lines") + L" skipped:"), errors.empty() ? 4 : 1);
	for (size_t i = 0; i < errors.size() && i < 5; i++)
		message(L"  " + widen(errors[i]), 1);
	if (errors.size() > 5)
		message(L"  (and " + std::to_wstring(errors.size() - 5) + L" more)", 1);
	trace_log("Loot filter: %d rules, %d errors.", (int)m_rules.size(), (int)errors.size());
}

// One rule: show|hide, then conditions and (for show) style options, separated by spaces.
// A line without a rule (empty, comment) gives rule.line = 0.
bool LootFilter::parseRule(const std::string& text, int line_no, Rule& rule, std::string& error)
{
	std::vector<std::string> tokens;
	std::istringstream in(text);
	for (std::string token; in >> token;) {
		if (token[0] == '#' || token[0] == ';')
			break;
		tokens.push_back(token);
	}
	if (tokens.empty())
		return true;

	const std::string action = lower(tokens[0]);
	if (action != "show" && action != "hide") {
		error = "starts with '" + tokens[0] + "', not show or hide";
		return false;
	}
	rule.line = line_no;
	rule.hide = action == "hide";

	for (size_t i = 1; i < tokens.size(); i++) {
		const std::string& token = tokens[i];

		// flags: eth, sock, ident, each with ! for "not"
		const bool negated = token[0] == '!';
		const std::string flag = lower(token.substr(negated ? 1 : 0));
		int8_t* target = flag == "eth" ? &rule.ethereal : (flag == "sock" ? &rule.socketed : (flag == "ident" ? &rule.identified : nullptr));
		if (target) {
			*target = negated ? 0 : 1;
			continue;
		}

		const size_t op_pos = token.find_first_of("=<>");
		if (op_pos == std::string::npos || op_pos == 0) {
			error = "unknown option '" + token + "'";
			return false;
		}
		const std::string key = lower(token.substr(0, op_pos));
		std::string op = token.substr(op_pos, 1);
		size_t value_pos = op_pos + 1;
		if ((op == "<" || op == ">") && value_pos < token.size() && token[value_pos] == '=') {
			op += "=";
			value_pos++;
		}
		const std::string value = token.substr(value_pos);
		if (value.empty()) {
			error = "'" + token + "' has no value";
			return false;
		}

		if (key == "ilvl" || key == "gold") {
			int64_t n;
			if (!parseInt(value, n)) {
				error = "'" + value + "' in '" + token + "' isn't a number";
				return false;
			}
			Range& range = key == "ilvl" ? rule.ilvl : rule.gold;
			range.set = true;
			if (op == "=") range.min = range.max = n;
			else if (op == ">=") range.min = n;
			else if (op == ">") range.min = n + 1;
			else if (op == "<=") range.max = n;
			else range.max = n - 1;
			continue;
		}
		if (op != "=") {
			error = "'" + token + "': only ilvl and gold can be compared with < and >";
			return false;
		}

		if (key == "code") {
			for (auto& code : splitList(value)) {
				if (code.size() > 4) {
					error = "item code '" + code + "' is longer than 4 characters";
					return false;
				}
				rule.codes.push_back(packCode(code.c_str(), code.size()));
			}
		} else if (key == "type") {
			for (auto& type : splitList(value)) {
				if (type.size() > 4) {
					error = "item type '" + type + "' is longer than 4 characters";
					return false;
				}
				rule.type_codes.push_back(lower(type));
			}
		} else if (key == "quality") {
			static const std::map<std::string, int> qualities = {
				{ "inferior", 1 }, { "low", 1 }, { "normal", 2 }, { "superior", 3 }, { "magic", 4 },
				{ "set", 5 }, { "rare", 6 }, { "unique", 7 }, { "crafted", 8 }, { "craft", 8 },
			};
			for (auto& q : splitList(lower(value))) {
				auto it = qualities.find(q);
				if (it == qualities.end()) {
					error = "unknown quality '" + q + "'";
					return false;
				}
				rule.qualities |= 1 << it->second;
			}
		} else if (key == "tier") {
			static const std::map<std::string, int> tiers = {
				{ "normal", 1 }, { "norm", 1 }, { "exceptional", 2 }, { "exc", 2 }, { "elite", 3 },
			};
			for (auto& t : splitList(lower(value))) {
				auto it = tiers.find(t);
				if (it == tiers.end()) {
					error = "unknown tier '" + t + "' (normal, exceptional, elite)";
					return false;
				}
				rule.tiers |= 1 << it->second;
			}
		} else if (key == "color" || key == "bg" || key == "background" || key == "frame") {
			uint32_t& color = key == "color" ? rule.style.text_color : (key == "frame" ? rule.style.frame_color : rule.style.bg_color);
			if (!parseColor(value, color)) {
				error = "'" + value + "' isn't a color (RRGGBB, RRGGBBAA or a name)";
				return false;
			}
			rule.styled = true;
		} else if (key == "size") {
			char* end = nullptr;
			const float size = strtof(value.c_str(), &end);
			if (!end || *end || size < 0.5f || size > 3.0f) {
				error = "size '" + value + "' isn't a number from 0.5 to 3";
				return false;
			}
			rule.style.size = size;
			rule.styled = true;
		} else {
			error = "unknown option '" + key + "'";
			return false;
		}
	}

	if (rule.hide && rule.styled) {
		error = "color, size, bg and frame only work with show";
		return false;
	}
	return true;
}

// The parts of a 0x9C packet the rules use. Bit fields, least significant bit first.
bool LootFilter::parseItem(const uint8_t* packet, Item& item)
{
	const uint32_t size = packet[2];
	uint32_t pos = 0;
	bool ok = true;
	auto bits = [&](int n) {
		uint32_t value = 0;
		for (int i = 0; i < n; i++, pos++) {
			if (pos >= size * 8) {
				ok = false;
				return 0u;
			}
			value |= (uint32_t)((packet[pos >> 3] >> (pos & 7)) & 1) << i;
		}
		return value;
	};

	if (size < 18)
		return false;
	item.id = *(const uint32_t*)(packet + 4);
	const uint32_t flags = *(const uint32_t*)(packet + 8);
	item.identified = flags & 0x00000010;
	item.socketed = flags & 0x00000800;
	const bool ear = flags & 0x00010000;
	const bool simple = flags & 0x00200000;
	item.ethereal = flags & 0x00400000;
	const bool gamble = flags & 0x02000000;
	if (ear)
		return false;

	pos = 64 + 32 + 10 + 3 + 32; // flags, version and 2 bits, location, x and y
	char code[4];
	for (int i = 0; i < 4; i++)
		code[i] = (char)bits(8);
	item.code = packCode(code, 4);
	if (!ok)
		return false;

	if (item.code == packCode("gld", 3)) {
		item.gold = true;
		item.gold_amount = bits(1) ? bits(32) : bits(12);
		return ok;
	}
	if (simple || gamble || item.code == packCode("tbk", 3) || item.code == packCode("ibk", 3) || item.code == packCode("box", 3))
		return true;

	bits(3); // socketed items
	const int ilvl = (int)bits(7);
	const int quality = (int)bits(4);
	if (ok) {
		item.ilvl = ilvl;
		item.quality = quality;
	}
	return true;
}

// code -> ItemTypes ids and tier from the loaded ItemsTxt, and the rules' type codes -> ids; per
// game, since ESR reloads the tables on each join
void LootFilter::resolveTypes()
{
	m_types_resolved = true;
	m_code_info.clear();
	for (int i = 0;; i++) {
		const uint8_t* record = getItemsTxt(i);
		if (!record)
			break;
		ItemInfo info;
		const auto types = (const int16_t*)(record + v110::ITEMS_TYPE);
		info.type = types[0];
		info.type2 = types[1];
		// the tier is the column (normcode, ubercode, ultracode) that holds the item's own code;
		// misc items and quest weapons have none
		const auto codes = (const uint32_t*)(record + v110::ITEMS_CODE);
		for (int t = 1; t <= 3 && !info.tier; t++)
			if (codes[t] == codes[0])
				info.tier = t;
		m_code_info.insert({ packCode((const char*)record + v110::ITEMS_CODE, 4), info });
	}

	const uint8_t* tables = *(uint8_t**)data_tables;
	const uint8_t* types = tables ? *(uint8_t**)(tables + v110::ITEM_TYPES) : nullptr;
	const int count = tables ? *(int*)(tables + v110::ITEM_TYPES_COUNT) : 0;
	std::unordered_map<uint32_t, int> type_ids;
	for (int i = 1; types && i < count; i++)
		type_ids.insert({ packCode((const char*)types + i * v110::ITEM_TYPE_SIZE, 4), i });

	for (auto& rule : m_rules) {
		rule.type_ids.clear();
		for (auto& code : rule.type_codes) {
			auto it = type_ids.find(packCode(code.c_str(), code.size()));
			if (it != type_ids.end())
				rule.type_ids.push_back(it->second);
			else {
				rule.type_ids.push_back(-1);
				message(L"Loot filter: line " + std::to_wstring(rule.line) + L": unknown item type '" + widen(code) + L"'", 1);
			}
		}
	}
}

// type is target, or one of its Equiv1/Equiv2 ancestors is
bool LootFilter::isType(int type, int target, int depth)
{
	if (type <= 0 || depth > 16)
		return false;
	if (type == target)
		return true;

	const uint8_t* tables = *(uint8_t**)data_tables;
	if (!tables || type >= *(int*)(tables + v110::ITEM_TYPES_COUNT))
		return false;
	const auto equiv = (const uint16_t*)(*(uint8_t**)(tables + v110::ITEM_TYPES) + type * v110::ITEM_TYPE_SIZE + v110::ITEM_TYPE_EQUIV);
	return isType(equiv[0], target, depth + 1) || isType(equiv[1], target, depth + 1);
}

const LootFilter::Rule* LootFilter::match(const Item& item)
{
	for (auto& rule : m_rules) {
		if (!rule.codes.empty() && std::find(rule.codes.begin(), rule.codes.end(), item.code) == rule.codes.end())
			continue;
		if (rule.qualities && !(rule.qualities & (1 << item.quality)))
			continue;
		if (rule.ethereal >= 0 && rule.ethereal != (int8_t)item.ethereal)
			continue;
		if (rule.socketed >= 0 && rule.socketed != (int8_t)item.socketed)
			continue;
		if (rule.identified >= 0 && rule.identified != (int8_t)item.identified)
			continue;
		if (rule.ilvl.set && (!item.ilvl || item.ilvl < rule.ilvl.min || item.ilvl > rule.ilvl.max))
			continue;
		if (rule.gold.set && (!item.gold || item.gold_amount < rule.gold.min || item.gold_amount > rule.gold.max))
			continue;
		if (!rule.type_codes.empty() || rule.tiers) {
			if (!m_types_resolved)
				resolveTypes();
			auto it = m_code_info.find(item.code);
			if (it == m_code_info.end())
				continue;
			const ItemInfo& info = it->second;
			if (rule.tiers && !(rule.tiers & (1 << info.tier)))
				continue;
			bool found = rule.type_codes.empty();
			for (int target : rule.type_ids)
				if (target > 0 && (isType(info.type, target) || isType(info.type2, target)))
					found = true;
			if (!found)
				continue;
		}
		return &rule;
	}
	return nullptr;
}

bool LootFilter::onItemPacket(const uint8_t* packet)
{
	const uint8_t action = packet[1];
	if (action != NewGround && action != Drop && action != OldGround)
		return true;

	Item item;
	if (!parseItem(packet, item))
		return true;

	const Rule* rule = m_active ? match(item) : nullptr;
	if (rule && rule->hide && action != Drop) { // never hide what a player drops
		m_styles.erase(item.id);
		m_items.erase(item.id);
		return false;
	}
	m_items[item.id] = item; // kept even with the filter off, for a profile loaded later
	applyStyle(item, rule);
	return true;
}

void LootFilter::applyStyle(const Item& item, const Rule* rule)
{
	if (rule && rule->styled)
		m_styles[item.id] = rule->style;
	else
		m_styles.erase(item.id);
}

// After a profile change: the items on the ground get the new profile's styles. Whether an item
// is hidden is decided only when the server sends it, so one the new profile hides stays until
// it goes out of view, and one the old profile hid shows when it comes into view again.
void LootFilter::restyle()
{
	m_styles.clear();
	for (auto& [id, item] : m_items)
		applyStyle(item, m_active ? match(item) : nullptr);
}

// Packet 0x15: 0x15, type, 0, the text (NUL-terminated), the target's name. The text of a
// command is ".filter" and its arguments.
bool LootFilter::onChatPacket(const uint8_t* packet, size_t size)
{
	const char* text = (const char*)packet + 3;
	const size_t length = strnlen(text, size - 3);
	if (length == size - 3) // no NUL: not a chat line
		return true;

	static constexpr char COMMAND[] = ".filter";
	const size_t command_length = sizeof(COMMAND) - 1;
	if (length < command_length || _strnicmp(text, COMMAND, command_length) || (text[command_length] != ' ' && text[command_length] != 0))
		return true;

	command(std::string(text + command_length, length - command_length));
	return false;
}

void LootFilter::command(const std::string& args)
{
	std::istringstream in(args);
	std::string sub, rest;
	in >> sub;
	std::getline(in, rest);
	sub = lower(sub);
	rest = trim(rest); // a profile name may contain spaces

	if (sub == "listprofiles") {
		const auto names = listProfiles();
		if (names.empty()) {
			message(L"Loot filter: no profiles in " + widen(PROFILE_DIR) + L" (each .txt file there is one).", 1);
			return;
		}
		message(L"Loot filter profiles (.filter profile <name> loads one):", 4);
		std::wstring line;
		for (auto& name : names) {
			const std::wstring entry = widen(name) + (lower(name) == lower(m_profile) ? L" (active)" : L"");
			if (line.empty())
				line = entry;
			else if (line.size() + 2 + entry.size() > 60) {
				message(L"  " + line + L",", 0);
				line = entry;
			} else
				line += L", " + entry;
		}
		message(L"  " + line, 0);
		return;
	}

	if (sub == "profile") {
		if (rest.empty()) {
			message(L"Loot filter: profile '" + widen(m_profile) + L"'" + (m_missing ? L" (not found, filter off)." : L", " + std::to_wstring(m_rules.size()) + (m_rules.size() == 1 ? L" rule." : L" rules.")), 4);
			return;
		}
		if (rest.size() > 4 && lower(rest.substr(rest.size() - 4)) == ".txt")
			rest.erase(rest.size() - 4);
		// only names from the folder's listing, so no path gets through
		const auto names = listProfiles();
		const auto it = std::find_if(names.begin(), names.end(), [&](const std::string& name) { return lower(name) == lower(rest); });
		if (it == names.end()) {
			message(L"Loot filter: no profile '" + widen(rest) + L"'. .filter listprofiles shows them.", 1);
			return;
		}
		setProfile(*it);
		m_chosen = true;
		if (!WritePrivateProfileStringA("Profile", "active", it->c_str(), fullPath(PROFILE_INI).c_str()))
			message(L"Loot filter: couldn't write " + widen(PROFILE_INI) + L", the next start uses the old profile.", 1);
		load();
		restyle();
		// An item is hidden or shown when the server sends it: as it comes into view (0x9C action
		// 3, after a 0x0A removed it when it went out of view) or drops.
		if (!m_missing) {
			message(L"  Colors and styles apply now. Hidden or shown changes only when", 0);
			message(L"  items come into view again: leave the area and come back.", 0);
		}
		return;
	}

	if (!sub.empty() && sub != "help")
		message(L"Loot filter: unknown command '" + widen(sub) + L"'.", 1);
	message(L"Loot filter commands:", 4);
	message(L"  .filter listprofiles  -  the profiles in " + widen(PROFILE_DIR), 0);
	message(L"  .filter profile <name>  -  loads a profile", 0);
	message(L"  .filter profile  -  shows the active profile", 0);
}

void LootFilter::message(const std::wstring& text, int color)
{
	m_messages.push_back({ text, color });
}

void LootFilter::onGameFrame()
{
	if (m_messages.empty() || !printGameString)
		return;
	for (auto& m : m_messages)
		printGameString(m.first.c_str(), m.second);
	m_messages.clear();
}

const LabelStyle* LootFilter::getItemStyle(uint32_t item_id)
{
	if (m_styles.empty())
		return nullptr;
	auto it = m_styles.find(item_id);
	return it != m_styles.end() ? &it->second : nullptr;
}

const LabelStyle* LootFilter::getLabelStyle(const wchar_t* label)
{
	if (!m_labels || m_styles.empty())
		return nullptr;
	const uintptr_t entry = (uintptr_t)label - v110::LABEL_NAME;
	if (entry < m_labels || entry >= m_labels + v110::LABEL_COUNT * v110::LABEL_ENTRY || (entry - m_labels) % v110::LABEL_ENTRY)
		return nullptr;
	const auto unit = *(d2::UnitAny**)(entry + v110::LABEL_UNIT);
	return unit ? getItemStyle(d2::getUnitID(unit)) : nullptr;
}

}
