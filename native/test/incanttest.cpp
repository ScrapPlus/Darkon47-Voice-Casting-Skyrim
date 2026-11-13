// incanttest [spells]: runs the incantation generator (src/incant_core.cpp) on made-up spells and
// checks what the game side relies on:
//   - every spell with a school gets a code, and no two codes share a near-key
//   - the codes do not depend on the order spells come in (load order)
//   - shipped ("fixed") codes stay exactly as they were when other plugins add spells
//   - how long codes get, overall and in the busiest groups
#include "incant_core.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <unordered_set>

namespace
{
	const char* kSchools[] = { "destruction", "restoration", "alteration", "conjuration", "illusion" };
	const char* kTiers[] = { "novice", "apprentice", "adept", "expert", "master" };
	const char* kElements[] = { "none", "fire", "frost", "shock", "poison", "holy", "shadow", "daedra", "undead", "water" };
	const char* kTechniques[] = { "none", "summoning", "curing", "cloak", "fear", "control", "teleport" };

	// roughly the real mix: conjuration and destruction heavy, most spells quick
	std::vector<incant::SpellInfo> make(int a_count, const std::vector<std::string>& a_plugins, unsigned a_seed)
	{
		std::mt19937                   rng(a_seed);
		std::discrete_distribution<>   school({ 30, 15, 12, 33, 10 });
		std::discrete_distribution<>   tier({ 25, 25, 20, 18, 12 });
		std::uniform_int_distribution<> element(0, 9), technique(0, 6), plugin(0, static_cast<int>(a_plugins.size()) - 1);
		std::uniform_real_distribution<float> cast(0.0f, 3.0f);
		std::vector<incant::SpellInfo> out;
		std::unordered_set<std::string> used;
		while (static_cast<int>(out.size()) < a_count) {
			incant::SpellInfo s;
			s.plugin = a_plugins[plugin(rng)];
			s.local = static_cast<std::uint32_t>(rng() & 0xFFFFFF);
			if (!used.insert(incant::spell_key(s.plugin, s.local)).second) {
				continue;
			}
			s.school = kSchools[school(rng)];
			s.tier = kTiers[tier(rng)];
			s.element = kElements[element(rng)];
			s.technique = kTechniques[technique(rng)];
			s.castTime = cast(rng) < 2.0f ? cast(rng) * 0.25f : cast(rng);  // mostly quick
			out.push_back(s);
		}
		return out;
	}

	int failures = 0;
	void check(bool a_ok, const char* a_what)
	{
		std::printf("  %-62s %s\n", a_what, a_ok ? "ok" : "FAILED");
		failures += a_ok ? 0 : 1;
	}

	void report(const char* a_title, const std::unordered_map<std::string, std::string>& a_codes)
	{
		std::map<std::size_t, int> lengths;
		std::map<std::string, int> groups;
		for (const auto& [key, code] : a_codes) {
			lengths[incant::near_key(code).size() / 2] += 1;
			groups[code.substr(0, code.find(' '))] += 1;
		}
		std::printf("%s: %zu codes;", a_title, a_codes.size());
		for (const auto& [n, count] : lengths) {
			std::printf(" %zu syllables: %d;", n, count);
		}
		const auto fullest = std::ranges::max_element(groups, {}, [](const auto& g) { return g.second; });
		std::printf(" fullest group \"%s\" %d\n", fullest->first.c_str(), fullest->second);
	}

	bool all_apart(const std::unordered_map<std::string, std::string>& a_codes)
	{
		std::unordered_set<std::string> seen;
		for (const auto& [key, code] : a_codes) {
			if (!seen.insert(incant::near_key(code)).second) {
				return false;
			}
		}
		return true;
	}
}

int main(int argc, char** argv)
{
	const int                      count = argc > 1 ? std::atoi(argv[1]) : 1668;
	const std::vector<std::string> base = { "Skyrim.esm", "Dawnguard.esm", "Dragonborn.esm", "Apocalypse - Magic of Skyrim.esp", "Triumvirate.esp", "Mysticism.esp" };

	for (const int mode : { 3, 0 }) {
		std::printf("mode %d, %d spells\n", mode, count);
		auto spells = make(count, base, 7);

		incant::Generator a(mode);
		const auto        codesA = a.assign(spells);
		report("  first build", a.codes());
		check(static_cast<int>(codesA.size()) == count, "every spell got a code");
		check(all_apart(a.codes()), "no two codes share a near-key");

		auto shuffled = spells;
		std::shuffle(shuffled.begin(), shuffled.end(), std::mt19937(99));
		incant::Generator b(mode);
		b.assign(shuffled);
		check(a.codes() == b.codes(), "same codes whatever order the spells come in");

		// ship the first build, then a player adds two more spell mods
		incant::Generator c(mode);
		c.set_fixed_hash_len(a.fixed_hash_len());
		for (const auto& [key, code] : a.codes()) {
			c.reserve(key, code);
		}
		const auto extra = make(count / 2, { "SomeNewSpells.esp", "Odin.esp" }, 13);
		const auto added = c.assign(extra);
		bool       kept = true;
		for (const auto& [key, code] : a.codes()) {
			kept = kept && c.codes().at(key) == code;
		}
		check(kept, "shipped codes unchanged after more plugins are added");
		check(static_cast<int>(added.size()) == count / 2, "the new plugins' spells all got codes");
		check(all_apart(c.codes()), "still no two codes share a near-key");
		report("  with the new plugins", c.codes());
	}

	std::printf(failures ? "%d check(s) FAILED\n" : "all checks passed\n", failures);
	return failures ? 1 : 0;
}
