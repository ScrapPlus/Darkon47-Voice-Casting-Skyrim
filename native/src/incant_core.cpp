#include "incant_core.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string_view>

namespace incant
{
	namespace
	{
		// ElementNames() and TechniqueNames() with their syllables, as in VC_Incant. 39 elements on 24
		// syllables: the 23 most common have their own, the rest share a kindred one.
		struct Tag
		{
			std::string_view name;
			std::string_view syllable;
		};
		constexpr Tag kElements[] = {
			{ "none", "ba" }, { "acid", "si" }, { "air", "fu" }, { "apparition", "zi" }, { "arcane", "ra" },
			{ "armor", "ka" }, { "blood", "bu" }, { "construct", "ka" }, { "creature", "ri" }, { "daedra", "da" },
			{ "disease", "di" }, { "earth", "du" }, { "eldritch", "ra" }, { "fire", "fa" }, { "flesh", "bu" },
			{ "force", "ru" }, { "frost", "fi" }, { "health", "li" }, { "holy", "li" }, { "human", "ri" },
			{ "life", "li" }, { "light", "la" }, { "magicka", "ra" }, { "metal", "ka" }, { "nature", "du" },
			{ "necrotic", "ku" }, { "poison", "bi" }, { "resistance", "ka" }, { "shadow", "za" }, { "shield", "ka" },
			{ "shock", "zu" }, { "soul", "lu" }, { "stamina", "du" }, { "sun", "sa" }, { "time", "zi" },
			{ "trap", "ku" }, { "undead", "ki" }, { "water", "su" }, { "weapon", "ka" },
		};
		constexpr Tag kTechniques[] = {
			{ "none", "ba" }, { "cloak", "ku" }, { "control", "ka" }, { "courage", "bu" }, { "curing", "li" },
			{ "curse", "ki" }, { "dispel", "di" }, { "fear", "fi" }, { "frenzy", "fu" }, { "infuse", "si" },
			{ "pacify", "la" }, { "sacrifice", "sa" }, { "sense", "su" }, { "siphon", "zi" }, { "strengthen", "ru" },
			{ "summoning", "za" }, { "telekinesis", "ri" }, { "teleport", "da" }, { "transform", "du" },
		};

		template <std::size_t N>
		std::string_view syllable_of(const Tag (&a_tags)[N], const std::string& a_name)
		{
			for (const auto& t : a_tags) {
				if (t.name == a_name) {
					return t.syllable;
				}
			}
			return a_tags[0].syllable;  // none
		}

		char school_consonant(const std::string& a_school)
		{
			if (a_school == "destruction") {
				return 'k';
			} else if (a_school == "restoration") {
				return 'l';
			} else if (a_school == "alteration") {
				return 'd';
			} else if (a_school == "conjuration") {
				return 'z';
			} else if (a_school == "illusion") {
				return 'r';  // not s: s and z fold together
			}
			return 0;
		}

		char tier_vowel(const std::string& a_tier)
		{
			if (a_tier == "novice" || a_tier == "apprentice") {
				return 'a';
			} else if (a_tier == "adept") {
				return 'i';
			} else if (a_tier == "expert" || a_tier == "master") {
				return 'u';
			}
			return 0;
		}

		constexpr int kSyllables = 24;  // b d f k l r s z x a i u

		int pow_int(int a_base, int a_n)
		{
			int p = 1;
			while (a_n-- > 0) {
				p *= a_base;
			}
			return p;
		}

		std::string hash_syllable(int a_digit)
		{
			return { "bdfklrsz"[a_digit / 3], "aiu"[a_digit % 3] };
		}

		std::string hash_word(int a_index, int a_n)
		{
			std::string out;
			for (int place = pow_int(kSyllables, a_n - 1); place > 0; place /= kSyllables) {
				out += hash_syllable(a_index / place);
				a_index %= place;
			}
			return out;
		}

		// VC_Incant.Hash: polynomial on the uppercased key; the modulus keeps h * 31 under 2^31
		int key_hash(const std::string& a_key)
		{
			int h = 0;
			for (const unsigned char raw : a_key) {
				const int c = std::toupper(raw);
				h = (h * 31 + c) % 16777213;
			}
			return h;
		}

		std::string first_word(const std::string& a_code)
		{
			const auto space = a_code.find(' ');
			return space == std::string::npos ? a_code : a_code.substr(0, space);
		}
	}

	std::string lower(std::string a_text)
	{
		for (auto& c : a_text) {
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		}
		return a_text;
	}

	std::string spell_key(const std::string& a_plugin, std::uint32_t a_local)
	{
		char hex[16];
		std::snprintf(hex, sizeof(hex), "%06X", a_local & 0xFFFFFF);
		return a_plugin + "|0x" + hex;
	}

	std::string tier_from_level(int a_minimumSkill)
	{
		if (a_minimumSkill < 25) {
			return "novice";
		} else if (a_minimumSkill < 50) {
			return "apprentice";
		} else if (a_minimumSkill < 75) {
			return "adept";
		} else if (a_minimumSkill < 100) {
			return "expert";
		}
		return "master";
	}

	// VC_Incant.Shape: in the cast-time mode quick combat spells are short and slow ones long
	//   <= 0.5 s  root + 2 hash             ka dibi
	//   <= 1.0 s  root + element + 2        kafa dibi
	//   <= 2.0 s  root + element + technique + 2
	//   longer    root + element + technique + 3
	Shape shape_of(const SpellInfo& a_spell, int a_mode)
	{
		if (a_mode < 3) {
			return { a_mode, 1 };
		}
		if (a_spell.castTime <= 0.5f) {
			return { 0, 2 };
		} else if (a_spell.castTime <= 1.0f) {
			return { 1, 2 };
		} else if (a_spell.castTime <= 2.0f) {
			return { 2, 2 };
		}
		return { 2, 3 };
	}

	std::string meaning_word(const SpellInfo& a_spell, int a_slots)
	{
		const char root = school_consonant(a_spell.school);
		const char vowel = tier_vowel(a_spell.tier.empty() ? "novice" : a_spell.tier);
		if (!root || !vowel) {
			return {};
		}
		std::string word{ root, vowel };
		if (a_slots >= 1) {
			word += syllable_of(kElements, a_spell.element);
		}
		if (a_slots >= 2) {
			word += syllable_of(kTechniques, a_spell.technique);
		}
		return word;
	}

	std::string near_key(const std::string& a_code)
	{
		std::string out;
		for (const unsigned char raw : a_code) {
			if (std::isalpha(raw)) {
				const char c = static_cast<char>(std::tolower(raw));
				out += c == 'z' ? 's' : c;
			}
		}
		return out;
	}

	int group_len(int a_count, int a_min)
	{
		int n = a_min;
		for (long long space = pow_int(21, n); static_cast<long long>(a_count) * 2 > space; space *= 21) {
			++n;
		}
		return n;
	}

	bool Generator::reserve(const std::string& a_key, const std::string& a_code)
	{
		const auto folded = near_key(a_code);
		if (folded.empty() || !_near.insert(folded).second) {
			return false;
		}
		_codes[lower(a_key)] = lower(a_code);
		_groups[first_word(lower(a_code))] += 1;
		return true;
	}

	std::string Generator::pick(const std::string& a_key, const std::string& a_meaning, int a_hashLen)
	{
		const int space = pow_int(kSyllables, a_hashLen);
		int       index = key_hash(a_key) % space;
		for (int tries = 0; tries < space; ++tries) {
			auto code = a_meaning + " " + hash_word(index, a_hashLen);
			if (_near.insert(near_key(code)).second) {
				return code;
			}
			index = (index + 7919) % space;
		}
		return {};
	}

	std::unordered_map<std::string, std::string> Generator::assign(std::vector<SpellInfo> a_spells)
	{
		std::sort(a_spells.begin(), a_spells.end(), [](const SpellInfo& a, const SpellInfo& b) {
			const auto pa = lower(a.plugin), pb = lower(b.plugin);
			return pa != pb ? pa < pb : a.local < b.local;
		});

		struct Pending
		{
			std::string key;
			std::string meaning;
			int         minHash;
		};
		std::vector<Pending> pending;
		for (const auto& s : a_spells) {
			const auto key = spell_key(s.plugin, s.local);
			if (_codes.contains(lower(key))) {
				continue;
			}
			const auto shape = shape_of(s, _mode);
			auto       meaning = meaning_word(s, shape.slots);
			if (meaning.empty()) {
				continue;
			}
			if (std::ranges::any_of(pending, [&](const Pending& p) { return p.key == key; })) {
				continue;
			}
			_groups[meaning] += 1;
			pending.push_back({ key, std::move(meaning), shape.minHash });
		}

		// fixed modes: one hash length for the table, set by its fullest group the first time
		if (_mode < 3 && _fixedHashLen <= 0) {
			int fullest = 0;
			for (const auto& [meaning, count] : _groups) {
				fullest = (std::max)(fullest, count);
			}
			_fixedHashLen = group_len(fullest, 1);
		}

		std::unordered_map<std::string, std::string> added;
		for (const auto& p : pending) {
			int n = _mode < 3 ? (std::max)(_fixedHashLen, group_len(_groups[p.meaning], 1)) : (std::max)(p.minHash, group_len(_groups[p.meaning], 2));
			auto code = pick(p.key, p.meaning, n);
			if (code.empty()) {
				code = pick(p.key, p.meaning, n + 1);  // group full at this length: one syllable more
			}
			if (!code.empty()) {
				_codes[lower(p.key)] = code;
				added.emplace(p.key, code);
			}
		}
		return added;
	}

	// a passage as the recogniser's chunks: plain lowercase words (ASCII letters, digits and
	// apostrophes), broken at punctuation once a chunk has 3 words and always at 8, so a reader's
	// pauses fall between chunks
	std::vector<std::string> chunk_text(const std::string& a_text)
	{
		std::vector<std::string> chunks;
		std::string              chunk, word;
		int                      count = 0;
		const auto               end_word = [&] {
                if (!word.empty()) {
                    chunk += (chunk.empty() ? "" : " ") + word;
                    word.clear();
                    ++count;
                }
		};
		const auto end_chunk = [&] {
			end_word();
			if (!chunk.empty()) {
				chunks.push_back(chunk);
			}
			chunk.clear();
			count = 0;
		};
		for (std::size_t i = 0; i < a_text.size(); ++i) {
			const unsigned char c = a_text[i];
			if (std::isalnum(c)) {
				word += static_cast<char>(std::tolower(c));
			} else if (c == '\'' && !word.empty()) {
				word += '\'';
			} else if (c == 0xE2 && i + 2 < a_text.size() && static_cast<unsigned char>(a_text[i + 1]) == 0x80 && static_cast<unsigned char>(a_text[i + 2]) == 0x99) {
				if (!word.empty()) {
					word += '\'';  // a curly apostrophe
				}
				i += 2;
			} else {
				end_word();
				// punctuation (ASCII, or any UTF-8 mark such as a dash) can end a chunk
				const bool mark = std::ispunct(c) || c >= 0x80;
				if ((mark && count >= 3) || count >= 8) {
					end_chunk();
				}
				if (c >= 0xC0) {  // skip the rest of a UTF-8 character
					while (i + 1 < a_text.size() && (static_cast<unsigned char>(a_text[i + 1]) & 0xC0) == 0x80) {
						++i;
					}
				}
			}
			if (count >= 8 && word.empty()) {
				end_chunk();
			}
		}
		end_chunk();
		// a last chunk of one or two words joins the one before it
		if (chunks.size() > 1 && std::ranges::count(chunks.back(), ' ') < 2) {
			chunks[chunks.size() - 2] += " " + chunks.back();
			chunks.pop_back();
		}
		for (auto& c : chunks) {
			while (!c.empty() && c.back() == '\'') {
				c.pop_back();
			}
		}
		return chunks;
	}
}
