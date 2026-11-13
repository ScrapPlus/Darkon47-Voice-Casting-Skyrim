#pragma once

// Incantation generation, the game-free part: the alphabet, a spell's meaning word (school + tier
// root, element, technique), the hash syllables and collision-free assignment. Plain C++ so the
// test tool (test/incanttest.cpp) can run it on made-up spells. DESIGN.md sections 7, 24, 26, 29.
//
//   code = [school+tier root][element][technique] [hash syllables]     e.g. "kafaza dibi"
//
// Alphabet (0.7.1, "v3"): roots k l z d r (destruction, restoration, conjuration, alteration,
// illusion) x tier vowel a (novice, apprentice) i (adept) u (expert, master); every other syllable
// b d f k l r s z x a i u. Two codes may not share a near-key (the letters with z folded to s).

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace incant
{
	inline constexpr int kAlphabet = 3;  // bumps when codes stop being comparable with older files

	// what the generator needs to know about one spell
	struct SpellInfo
	{
		std::string   plugin;     // the defining plugin's file name, "Skyrim.esm"
		std::uint32_t local = 0;  // its local form id (light plugins: 0xFFF)
		std::string   school;     // "destruction", ... ("" = no school: name only)
		std::string   tier;       // "novice" ... "master"
		std::string   element;    // ElementNames() entry, "none" when unknown
		std::string   technique;  // TechniqueNames() entry, "none" when unknown
		float         castTime = 0.0f;
	};

	// "Skyrim.esm|0x012FCD": the key VC_Incant and Heart of Magic's catalog use
	std::string spell_key(const std::string& a_plugin, std::uint32_t a_local);

	// "skyrim.esm|0x012fcd": the same, lowercase, as the table and the files' lookups use
	std::string lower(std::string a_text);

	// VC_TagSlots: 0-2 fixed shape with that many tag syllables, 3 by cast time
	struct Shape
	{
		int slots = 0;    // tag syllables after the root
		int minHash = 2;  // fewest hash syllables
	};
	Shape shape_of(const SpellInfo& a_spell, int a_mode);

	// "kafa": root + tags, or "" when the spell has no school
	std::string meaning_word(const SpellInfo& a_spell, int a_slots);

	// "kafa dibi" -> "kafadibi" with z folded to s: two codes with one near-key would be confused
	std::string near_key(const std::string& a_code);

	std::string tier_from_level(int a_minimumSkill);

	// The table being built: codes already given (from files) and the ones added now.
	class Generator
	{
	public:
		explicit Generator(int a_mode) :
			_mode(a_mode) {}

		// a code that must stay as it is (a shipped or earlier file); false if its near-key clashes
		bool reserve(const std::string& a_key, const std::string& a_code);

		// Codes for spells that have none, in a fixed order (plugin, then form id) so the result
		// does not depend on load order. Group sizes count what is reserved plus these, so a crowded
		// group's new spells get one more syllable (the extension); existing codes never change.
		// Returns key -> new code.
		std::unordered_map<std::string, std::string> assign(std::vector<SpellInfo> a_spells);

		const std::unordered_map<std::string, std::string>& codes() const { return _codes; }
		int fixed_hash_len() const { return _fixedHashLen; }
		void set_fixed_hash_len(int a_len) { _fixedHashLen = a_len; }

	private:
		std::string pick(const std::string& a_key, const std::string& a_meaning, int a_hashLen);

		int                                          _mode;
		int                                          _fixedHashLen = 0;  // fixed modes: one length for the table
		std::unordered_map<std::string, std::string> _codes;             // lowercase key -> code
		std::unordered_set<std::string>              _near;
		std::unordered_map<std::string, int>         _groups;  // meaning word -> spells in it
	};

	// fewest hash syllables (at least a_min) that keep a group of a_count at most half full, in
	// near-keys (21 per syllable)
	int group_len(int a_count, int a_min);

	// A passage as the recogniser's recitation chunks (the API, 0.9.1): plain lowercase words
	// (ASCII letters, digits, apostrophes), broken at punctuation once a chunk has 3 words and
	// always at 8, so a reader's pauses fall between chunks.
	std::vector<std::string> chunk_text(const std::string& a_text);
}
