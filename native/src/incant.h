#pragma once

// The incantation table, built here from the game's data (0.8.0; it used to be VC_Incant.BuildAll
// in Papyrus, a slow job a save could hold up). Kept in one file per plugin, outside any save:
//
//   Data/SKSE/Plugins/VoiceCasting/Incantations/mode<N>/<Plugin>.json
//   { "plugin": "Skyrim.esm", "alphabet": 3, "mode": 3,
//     "fixed": { "0x012FCD": "ka dibi", ... },    shipped with the mod (or promoted): never changed
//     "added": { "0x0F5A21": "zuzaba kira", ... } assigned on this machine, kept from then on }
//
// N is the length mode (VC_TagSlots). Every file in the folder is read, also for plugins that are
// not loaded, so their codes stay reserved. Spells with no code yet (taught by a spell tome, or
// known by the player) get one that clashes with none of them, and their plugin's file is
// rewritten; MO2 puts those in its overwrite folder. Codes never change once given.
namespace incant
{
	struct Result
	{
		int total = 0;    // codes in the table
		int added = 0;    // given by this build
		int plugins = 0;  // files read
	};

	// Builds (or rebuilds) the table for a length mode and hands it to table:: (the description line,
	// the recogniser's lookups). a_reset drops this machine's "added" codes first (Rebuild).
	Result build(int a_mode, bool a_reset);

	// a spell's incantation, given now if it has none ("" when the spell has no school)
	std::string code_for(RE::SpellItem* a_spell);

	// for the MCM: codes, files, syllable counts
	std::string status();

	// VC_TagSlots, from VoiceCasting.esp (3 by cast time when unreadable)
	int length_mode();

	// hands table:: the codes again after a change to registration or overrides (api)
	void republish();

	// "" when a_code may be the spell's incantation (an API override), else why not: alphabet
	// syllables, 3 to 8 of them, starting with the spell's root, sounding like no other spell's
	std::string check_override(RE::SpellItem* a_spell, const std::string& a_code);

	// the lowercase key of the spell whose incantation a phrase sounds like (z counts as s, spaces
	// ignored), from every code in the table including reserved and overridden ones; "" for none
	std::string sound_owner(const std::string& a_phrase);

	// the alphabet and, for a spell, its place in it: "roots=klzdr;consonants=...;root=ka;..."
	std::string rules_text(RE::SpellItem* a_spell);
}
