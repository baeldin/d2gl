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

// Loot filter (ESR, 1.10f only). Rules come from a profile: a .txt file in the game folder's
// loot_filter\ folder, named after the profile. The active one is kept in loot_filter\profile.ini
// (default: "default") and is read again at the start of a game when it changed. The chat
// commands ".filter listprofiles" and ".filter profile <name>" list and switch the profiles; they
// are taken from the outgoing chat packet before anything else sees it (D2Hackit included).
// Each item the server puts on the ground (packet 0x9C) goes through the rules once: the first
// rule that matches decides. "hide" drops the packet, so the item never exists in the client, as
// with D2ESRutils' filter. "show" can give the item's ground label a style (text color and size,
// background and frame color), which HDText applies when it draws the label. The file format is
// described in the loot_filter\default.txt that ships with ESR.

#pragma once

namespace d2gl::modules {

struct LabelStyle {
	uint32_t text_color = 0;  // RGBA; 0 = the game's color
	float size = 1.0f;        // factor on the label font
	uint32_t bg_color = 0;    // RGBA; 0 = D2GL's background
	uint32_t frame_color = 0; // RGBA; 0 = no frame
};

class LootFilter {
	struct Range {
		bool set = false;
		int64_t min = INT64_MIN, max = INT64_MAX;
	};

	struct Rule {
		int line = 0;
		bool hide = false;
		std::vector<uint32_t> codes;           // as in the packet: 4 bytes, space-padded
		std::vector<std::string> type_codes;   // ItemTypes codes
		std::vector<int> type_ids;             // resolved per game
		uint16_t qualities = 0;                // bit n = quality n (1 inferior .. 8 crafted)
		uint8_t tiers = 0;                     // bit n = tier n (1 normal, 2 exceptional, 3 elite)
		int8_t ethereal = -1, socketed = -1, identified = -1; // -1 any, 0 no, 1 yes
		Range ilvl, gold;
		bool styled = false;
		LabelStyle style;
	};

	struct Item {
		uint32_t id = 0;
		uint32_t code = 0;
		bool ethereal = false, socketed = false, identified = false;
		int quality = 2; // simple items carry none: they are normal
		int ilvl = 0;    // 0: not in the packet
		bool gold = false;
		uint32_t gold_amount = 0;
	};

	std::vector<Rule> m_rules;
	std::unordered_map<uint32_t, LabelStyle> m_styles; // item id -> style, for this game
	std::unordered_map<uint32_t, Item> m_items;        // the items shown in this game, restyled when the profile changes
	std::vector<std::pair<std::wstring, int>> m_messages;
	std::string m_profile;     // the active profile's name
	std::string m_file;        // and its file
	bool m_chosen = false;     // the profile was chosen (profile.ini or a command), not the default
	bool m_missing = false;    // its file wasn't found, and that was said
	uint64_t m_file_stamp = 0; // 0: not read
	bool m_active = false;
	bool m_types_resolved = false;
	struct ItemInfo {
		int16_t type = 0, type2 = 0; // ItemTypes ids
		int tier = 0;                // 1 normal, 2 exceptional, 3 elite, 0 none (not a weapon or armor)
	};
	std::unordered_map<uint32_t, ItemInfo> m_code_info; // code -> its ItemsTxt data, for this game

	uintptr_t m_labels = 0; // D2Client's ground-label table

	LootFilter() = default;
	~LootFilter() = default;

	void load();
	void setProfile(const std::string& name);
	std::vector<std::string> listProfiles();
	void command(const std::string& args);
	void restyle();
	void applyStyle(const Item& item, const Rule* rule);
	bool parseRule(const std::string& line, int line_no, Rule& rule, std::string& error);
	bool parseItem(const uint8_t* packet, Item& item);
	const Rule* match(const Item& item);
	bool isType(int type, int target, int depth = 0);
	void resolveTypes();
	void message(const std::wstring& text, int color);

public:
	static LootFilter& Instance()
	{
		static LootFilter instance;
		return instance;
	}

	void init();
	void onGameStart();
	bool onItemPacket(const uint8_t* packet);              // false: drop the packet
	bool onChatPacket(const uint8_t* packet, size_t size); // false: a .filter command, not sent
	void onGameFrame();

	const LabelStyle* getItemStyle(uint32_t item_id);
	const LabelStyle* getLabelStyle(const wchar_t* label); // label: a name in D2Client's label table
};

}
