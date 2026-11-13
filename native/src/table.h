#pragma once

// The incantation table the Papyrus side builds (VC_Incant.BuildAll) and saves through PapyrusUtil's
// JsonUtil: {"int": {...meta...}, "string": {"k|plugin.esp|0xlocal": "ka dobi", ...}}. JsonUtil lowercases
// keys; codes come back in whatever case Papyrus's string cache had, so they are normalised here.
namespace table
{
	// Reads the file (a path relative to the game folder, as Papyrus passes it). False if it can't.
	bool load(const std::string& a_path);

	// Replaces the table: lowercase "plugin.esp|0x00080b" -> code (incant::build).
	void set(const std::unordered_map<std::string, std::string>& a_codes);

	// "Ka Dobi" for the spell, or "" when the table has no code for it.
	std::string display(const RE::SpellItem* a_spell);

	// The spell key ("plugin.esp|0x00080b", lowercase) whose incantation this is, spaces ignored
	// ("ka do bi" finds "Ka Dobi"), or "" when no spell has it.
	std::string key_for(const std::string& a_spoken);

	std::size_t size();

	// the table's key for a spell: lowercase "plugin.esp|0x012fcd", "" when it has no file
	std::string key_of_spell(const RE::SpellItem* a_spell);

	// How incantations are written where the player reads them (spell cards, the Grimoire):
	// 0 plain ("Ka Dibi"), 1 broad IPA ("/ka di.bi/"). Matching always uses the plain letters.
	void set_spelling(int a_spelling);

	// a plain code as the player reads it, in the current spelling
	std::string shown(const std::string& a_code);
}
