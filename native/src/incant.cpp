#include "incant.h"

#include "api.h"
#include "incant_core.h"
#include "table.h"

#include <filesystem>
#include <map>

namespace incant
{
	namespace
	{
		namespace fs = std::filesystem;

		// which tag names a spell when Heart of Magic gives it several (VC_Incant's priorities)
		constexpr std::string_view kElementPriority[] = {
			"fire", "frost", "shock", "poison", "acid", "water", "earth", "air", "force", "necrotic", "holy", "shadow",
			"sun", "light", "blood", "soul", "disease", "daedra", "undead", "construct", "creature", "apparition",
			"arcane", "eldritch", "magicka", "health", "stamina", "life", "flesh", "human", "nature", "armor",
			"shield", "resistance", "metal", "weapon", "trap", "time"
		};
		constexpr std::string_view kTechniquePriority[] = {
			"summoning", "teleport", "transform", "control", "curing", "siphon", "cloak", "courage", "curse",
			"dispel", "fear", "frenzy", "infuse", "pacify", "sacrifice", "sense", "strengthen", "telekinesis"
		};

		// one Heart of Magic catalog entry (Data/SKSE/Plugins/SpellLearning/spell_catalog.json)
		struct CatalogEntry
		{
			std::string                                  school;
			std::string                                  tier;
			std::vector<std::string>                     elements;
			std::unordered_map<std::string, std::string> elementSources;
			std::vector<std::string>                     techniques;
		};

		struct PluginFile
		{
			std::string                        plugin;
			std::map<std::string, std::string> fixed;  // "0x012FCD" -> code
			std::map<std::string, std::string> added;
		};

		// recursive: a registration hook may call the API (Deregister, GetIncantation) mid-build
		std::recursive_mutex                                  g_lock;
		int                                                   g_mode = -1;
		std::unique_ptr<Generator>                            g_gen;
		std::map<std::string, PluginFile>                     g_files;  // lowercase plugin -> its file
		std::unordered_map<std::string, CatalogEntry>         g_catalog;  // lowercase spell key -> entry
		bool                                                  g_catalogRead = false;
		int                                                   g_filesRead = 0;
		std::unordered_set<RE::FormID>                        g_noCode;  // spells that cannot have a code (code_for asks once)

		fs::path folder(int a_mode)
		{
			return fs::path("Data/SKSE/Plugins/VoiceCasting/Incantations") / ("mode" + std::to_string(a_mode));
		}

		void read_catalog()
		{
			if (g_catalogRead) {
				return;
			}
			g_catalogRead = true;
			std::ifstream in("Data/SKSE/Plugins/SpellLearning/spell_catalog.json");
			if (!in) {
				logs::info("incantations: no Heart of Magic catalog; tags come from the spells' effects");
				return;
			}
			try {
				nlohmann::json doc;
				in >> doc;
				const auto spells = doc.find("spells");
				if (spells == doc.end() || !spells->is_object()) {
					return;
				}
				const auto strings = [](const nlohmann::json& a_entry, const char* a_name) {
					std::vector<std::string> out;
					if (const auto it = a_entry.find(a_name); it != a_entry.end() && it->is_array()) {
						for (const auto& v : *it) {
							if (v.is_string()) {
								out.push_back(lower(v.get<std::string>()));
							}
						}
					}
					return out;
				};
				for (const auto& [key, entry] : spells->items()) {
					if (!entry.is_object()) {
						continue;
					}
					CatalogEntry e;
					e.school = lower(entry.value("school", ""));
					e.tier = lower(entry.value("tier", ""));
					e.elements = strings(entry, "elements");
					e.techniques = strings(entry, "techniques");
					if (const auto src = entry.find("elementSources"); src != entry.end() && src->is_object()) {
						for (const auto& [tag, from] : src->items()) {
							if (from.is_string()) {
								e.elementSources.emplace(lower(tag), lower(from.get<std::string>()));
							}
						}
					}
					g_catalog.emplace(lower(key), std::move(e));
				}
				logs::info("incantations: Heart of Magic catalog, {} spells", g_catalog.size());
			} catch (const std::exception& e) {
				logs::warn("incantations: Heart of Magic catalog unreadable ({})", e.what());
			}
		}

		// VC_Incant.PrimaryTag: the highest-priority tag; with a_preferMgef one taken from the spell's
		// own effect beats any inferred from elsewhere
		template <std::size_t N>
		std::string primary_tag(const std::vector<std::string>& a_tags, const std::string_view (&a_priority)[N], const std::unordered_map<std::string, std::string>* a_sources)
		{
			std::string best = "none";
			int         bestRank = 999999;
			for (const auto& tag : a_tags) {
				int rank = 1000;
				for (std::size_t i = 0; i < N; ++i) {
					if (a_priority[i] == tag) {
						rank = static_cast<int>(i);
						break;
					}
				}
				if (a_sources && !a_sources->empty()) {
					const auto it = a_sources->find(tag);
					if (it == a_sources->end() || it->second != "mgef") {
						rank += 10000;
					}
				}
				if (rank < bestRank) {
					bestRank = rank;
					best = tag;
				}
			}
			return best;
		}

		std::string school_of(RE::ActorValue a_skill)
		{
			switch (a_skill) {
			case RE::ActorValue::kDestruction: return "destruction";
			case RE::ActorValue::kRestoration: return "restoration";
			case RE::ActorValue::kAlteration: return "alteration";
			case RE::ActorValue::kConjuration: return "conjuration";
			case RE::ActorValue::kIllusion: return "illusion";
			default: return {};
			}
		}

		// VC_Incant.FallbackElement / FallbackTechnique, when the catalog has no entry
		std::string element_of(const RE::EffectSetting* a_effect)
		{
			switch (a_effect->data.resistVariable) {
			case RE::ActorValue::kResistFire: return "fire";
			case RE::ActorValue::kResistFrost: return "frost";
			case RE::ActorValue::kResistShock: return "shock";
			case RE::ActorValue::kPoisonResist: return "poison";
			case RE::ActorValue::kResistDisease: return "disease";
			default: return "none";
			}
		}

		std::string technique_of(const RE::EffectSetting* a_effect)
		{
			using A = RE::EffectSetting::Archetype;
			switch (a_effect->GetArchetype()) {
			case A::kSummonCreature:
			case A::kReanimate: return "summoning";
			case A::kCureDisease:
			case A::kCurePoison:
			case A::kCureParalysis: return "curing";
			case A::kDispel: return "dispel";
			case A::kFrenzy: return "frenzy";
			case A::kCalm: return "pacify";
			case A::kDemoralize:
			case A::kTurnUndead: return "fear";
			case A::kRally: return "courage";
			case A::kTelekinesis: return "telekinesis";
			case A::kCloak: return "cloak";
			case A::kAbsorb: return "siphon";
			case A::kParalysis:
			case A::kCommandSummoned: return "control";
			default: return "none";
			}
		}

		// the generator's view of a castable spell; false for one it cannot name
		bool info_of(RE::SpellItem* a_spell, SpellInfo& a_out)
		{
			if (!a_spell || a_spell->GetSpellType() != RE::MagicSystem::SpellType::kSpell) {
				return false;
			}
			const auto* file = a_spell->GetFile(0);
			auto*       item = a_spell->GetCostliestEffectItem();
			const auto* effect = item ? item->baseEffect : nullptr;
			if (!file || !effect) {
				return false;
			}
			a_out.plugin = std::string(file->GetFilename());
			a_out.local = a_spell->GetFormID() & (file->IsLight() ? 0xFFF : 0xFFFFFF);
			a_out.castTime = a_spell->data.chargeTime;
			const auto entry = g_catalog.find(lower(spell_key(a_out.plugin, a_out.local)));
			if (entry != g_catalog.end()) {
				a_out.school = entry->second.school;
				a_out.tier = entry->second.tier;
				a_out.element = primary_tag(entry->second.elements, kElementPriority, &entry->second.elementSources);
				a_out.technique = primary_tag(entry->second.techniques, kTechniquePriority, nullptr);
			} else {
				a_out.element = element_of(effect);
				a_out.technique = technique_of(effect);
			}
			if (meaning_word(a_out, 0).empty()) {  // the catalog's school or tier is not one of ours
				a_out.school = school_of(effect->GetMagickSkill());
			}
			const auto tier = a_out.tier;
			if (tier != "novice" && tier != "apprentice" && tier != "adept" && tier != "expert" && tier != "master") {
				a_out.tier = tier_from_level(effect->GetMinimumSkillLevel());
			}
			return !a_out.school.empty();
		}

		std::string local_hex(std::uint32_t a_local)
		{
			return std::format("0x{:06X}", a_local);
		}

		void read_files(int a_mode, bool a_reset)
		{
			g_files.clear();
			g_filesRead = 0;
			std::error_code ec;
			const auto      dir = folder(a_mode);
			if (fs::exists(dir, ec)) {
				for (const auto& item : fs::directory_iterator(dir, ec)) {
					if (item.path().extension() != ".json" || item.path().filename().string().starts_with("_")) {
						continue;
					}
					std::ifstream in(item.path());
					try {
						nlohmann::json doc;
						in >> doc;
						if (doc.value("alphabet", 0) != kAlphabet) {
							logs::warn("incantations: {} is for another alphabet; skipped", item.path().filename().string());
							continue;
						}
						PluginFile file;
						file.plugin = doc.value("plugin", item.path().stem().string());
						for (const char* part : { "fixed", "added" }) {
							if (a_reset && std::string_view(part) == "added") {
								continue;
							}
							const auto it = doc.find(part);
							if (it == doc.end() || !it->is_object()) {
								continue;
							}
							for (const auto& [local, code] : it->items()) {
								if (code.is_string()) {
									(std::string_view(part) == "fixed" ? file.fixed : file.added)[local] = code.get<std::string>();
								}
							}
						}
						g_files[lower(file.plugin)] = std::move(file);
						++g_filesRead;
					} catch (const std::exception& e) {
						logs::warn("incantations: {} unreadable ({})", item.path().filename().string(), e.what());
					}
				}
			}
			// a shipped code first, then this machine's; a clash keeps the first
			for (const bool fixed : { true, false }) {
				for (auto& [name, file] : g_files) {
					auto& codes = fixed ? file.fixed : file.added;
					for (auto it = codes.begin(); it != codes.end();) {
						const auto local = static_cast<std::uint32_t>(std::strtoul(it->first.c_str() + 2, nullptr, 16));
						if (g_gen->reserve(spell_key(file.plugin, local), it->second)) {
							++it;
						} else {
							logs::warn("incantations: {} {} \"{}\" clashes with another code; dropped", file.plugin, it->first, it->second);
							it = codes.erase(it);
						}
					}
				}
			}
			if (a_mode < 3) {
				std::ifstream meta(dir / "_meta.json");
				try {
					nlohmann::json doc;
					meta >> doc;
					g_gen->set_fixed_hash_len(doc.value("hashLen", 0));
				} catch (...) {
				}
			}
		}

		void write_file(int a_mode, const PluginFile& a_file)
		{
			std::error_code ec;
			fs::create_directories(folder(a_mode), ec);
			nlohmann::ordered_json doc;
			doc["plugin"] = a_file.plugin;
			doc["alphabet"] = kAlphabet;
			doc["mode"] = a_mode;
			doc["fixed"] = nlohmann::ordered_json::object();
			for (const auto& [local, code] : a_file.fixed) {
				doc["fixed"][local] = code;
			}
			doc["added"] = nlohmann::ordered_json::object();
			for (const auto& [local, code] : a_file.added) {
				doc["added"][local] = code;
			}
			std::ofstream out(folder(a_mode) / (a_file.plugin + ".json"), std::ios::trunc);
			out << doc.dump(1, '\t') << "\n";
		}

		// codes from the generator into the per-plugin files; returns the plugins that changed
		std::vector<std::string> file_added(const std::unordered_map<std::string, std::string>& a_added)
		{
			std::vector<std::string> changed;
			for (const auto& [key, code] : a_added) {
				const auto bar = key.find("|0x");
				const auto plugin = key.substr(0, bar);
				auto&      file = g_files[lower(plugin)];
				if (file.plugin.empty()) {
					file.plugin = plugin;
				}
				file.added[key.substr(bar + 1)] = code;
				if (std::ranges::find(changed, lower(plugin)) == changed.end()) {
					changed.push_back(lower(plugin));
				}
			}
			return changed;
		}

		// What the player sees and the recogniser looks up: the generated codes, with overrides (API)
		// laid over them, and deregistered spells left out. Their codes stay in the generator, so
		// they remain reserved: no other spell is given one that sounds like them.
		void publish()
		{
			auto codes = g_gen->codes();
			for (const auto& [key, code] : api::overrides()) {
				if (const auto it = codes.find(key); it != codes.end()) {
					it->second = code;
				}
			}
			// ... and so are spells whose generated incantation the player switched off (they keep
			// their name and bound phrases)
			std::erase_if(codes, [](const auto& a_entry) { return !api::is_registered(a_entry.first) || api::incantation_off(a_entry.first); });
			table::set(codes);
		}

		// letters and single spaces, lowercase
		std::string tidy(const std::string& a_code)
		{
			std::string out;
			for (const unsigned char c : a_code) {
				if (std::isalpha(c)) {
					out += static_cast<char>(std::tolower(c));
				} else if (c == ' ' && !out.empty() && out.back() != ' ') {
					out += ' ';
				}
			}
			while (!out.empty() && out.back() == ' ') {
				out.pop_back();
			}
			return out;
		}

		// "" when a_code may be this spell's incantation, else why not (g_lock held)
		std::string check_code(const SpellInfo& a_info, const std::string& a_key, const std::string& a_code)
		{
			const auto code = tidy(a_code);
			if (code != a_code) {
				return "only letters and single spaces";
			}
			constexpr std::string_view consonants = "bdfklrsz";
			constexpr std::string_view vowels = "aiu";
			std::vector<std::string> syllables;
			std::size_t start = 0;
			while (start < code.size()) {
				auto end = code.find(' ', start);
				end = end == std::string::npos ? code.size() : end;
				const auto word = code.substr(start, end - start);
				if (word.size() % 2 != 0) {
					return std::format("\"{}\" is not whole syllables (each is a consonant then a vowel)", word);
				}
				for (std::size_t i = 0; i < word.size(); i += 2) {
					if (consonants.find(word[i]) == std::string_view::npos || vowels.find(word[i + 1]) == std::string_view::npos) {
						return std::format("\"{}\" is not a syllable of the alphabet ({} then {})", word.substr(i, 2), consonants, vowels);
					}
					syllables.push_back(word.substr(i, 2));
				}
				start = end + 1;
			}
			if (syllables.size() < 3 || syllables.size() > 8) {
				return std::format("{} syllables; an incantation has 3 to 8", syllables.size());
			}
			const auto root = meaning_word(a_info, 0);
			if (syllables.front() != root) {
				return std::format("it must start with this spell's root \"{}\" (its school and tier)", root);
			}
			const auto sound = near_key(code);
			const auto overrides = api::overrides();
			for (const auto& [key, generated] : g_gen->codes()) {
				if (key == a_key) {
					continue;
				}
				// both another spell's own code and any override of it stay taken
				const auto it = overrides.find(key);
				const bool overridden = it != overrides.end() && near_key(it->second) == sound;
				if (overridden || near_key(generated) == sound) {
					return std::format("it sounds like {}'s \"{}\" (z counts as s)", key, overridden ? it->second : generated);
				}
			}
			return {};
		}

		// the registration hooks' pass over one spell with a code (g_lock held)
		void register_one(RE::SpellItem* a_spell, const SpellInfo& a_info)
		{
			const auto key = lower(spell_key(a_info.plugin, a_info.local));
			const auto it = g_gen->codes().find(key);
			if (it == g_gen->codes().end()) {
				return;
			}
			api::RegistrationInput in{ a_spell, key, it->second, &a_info, meaning_word(a_info, 0), meaning_word(a_info, shape_of(a_info, g_mode).slots), g_mode };
			api::run_registration_hooks(in, [&](const std::string& a_code) { return check_code(a_info, key, a_code); });
		}

		// every spell a spell tome teaches, and the player's own (a_spells: each one's form)
		std::vector<SpellInfo> pool(std::vector<RE::SpellItem*>* a_spells = nullptr)
		{
			std::vector<SpellInfo> out;
			std::unordered_set<RE::FormID> seen;
			const auto add = [&](RE::SpellItem* a_spell) {
				SpellInfo info;
				if (a_spell && seen.insert(a_spell->GetFormID()).second && info_of(a_spell, info)) {
					out.push_back(std::move(info));
					if (a_spells) {
						a_spells->push_back(a_spell);
					}
				}
			};
			if (auto* data = RE::TESDataHandler::GetSingleton()) {
				for (auto* book : data->GetFormArray<RE::TESObjectBOOK>()) {
					if (book && book->TeachesSpell()) {
						add(book->GetSpell());
					}
				}
			}
			if (auto* player = RE::PlayerCharacter::GetSingleton()) {
				for (auto* spell : player->GetActorRuntimeData().addedSpells) {
					add(spell);
				}
				if (auto* npc = player->GetActorBase(); npc && npc->actorEffects) {
					for (std::uint32_t i = 0; i < npc->actorEffects->numSpells; ++i) {
						add(npc->actorEffects->spells[i]);
					}
				}
				if (auto* race = player->GetRace(); race && race->actorEffects) {
					for (std::uint32_t i = 0; i < race->actorEffects->numSpells; ++i) {
						add(race->actorEffects->spells[i]);
					}
				}
			}
			return out;
		}
	}

	int length_mode()
	{
		auto* data = RE::TESDataHandler::GetSingleton();
		auto* global = data ? data->LookupForm<RE::TESGlobal>(0x80C, "VoiceCasting.esp") : nullptr;
		return global ? std::clamp(static_cast<int>(global->value), 0, 3) : 3;
	}

	Result build(int a_mode, bool a_reset)
	{
		std::scoped_lock lock(g_lock);
		const auto       start = std::chrono::steady_clock::now();
		read_catalog();
		g_mode = std::clamp(a_mode, 0, 3);
		g_gen = std::make_unique<Generator>(g_mode);
		g_noCode.clear();
		read_files(g_mode, a_reset);
		const bool hadHashLen = g_gen->fixed_hash_len() > 0;

		std::vector<RE::SpellItem*> spells;
		auto                        infos = pool(&spells);
		const auto                  added = g_gen->assign(infos);
		auto                        changed = file_added(added);
		if (a_reset) {  // every file loses its old "added" codes
			changed.clear();
			for (const auto& [name, file] : g_files) {
				changed.push_back(name);
			}
		}
		for (const auto& name : changed) {
			write_file(g_mode, g_files[name]);
		}
		if (g_mode < 3 && !hadHashLen && g_gen->fixed_hash_len() > 0) {
			std::ofstream meta(folder(g_mode) / "_meta.json", std::ios::trunc);
			meta << nlohmann::json{ { "hashLen", g_gen->fixed_hash_len() } }.dump() << "\n";
		}
		// registration hooks (SKSE plugins) see every spell and decide again: override its
		// incantation, or deregister it
		api::begin_registration();
		for (std::size_t i = 0; i < infos.size(); ++i) {
			register_one(spells[i], infos[i]);
		}
		api::bump_epoch();
		publish();

		Result r;
		r.total = static_cast<int>(g_gen->codes().size());
		r.added = static_cast<int>(added.size());
		r.plugins = g_filesRead;
		const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
		logs::info("incantations: mode {}, {} codes ({} new) from {} files, {} plugin files written, {:.0f} ms", g_mode, r.total, r.added, r.plugins, changed.size(), ms);
		return r;
	}

	std::string code_for(RE::SpellItem* a_spell)
	{
		if (!a_spell || !api::is_registered(a_spell) || api::incantation_off(a_spell)) {
			return {};  // a deregistered spell, or one whose incantation is off, shows none anywhere
		}
		if (auto code = table::display(a_spell); !code.empty()) {
			return code;
		}
		SpellInfo info;
		std::scoped_lock lock(g_lock);
		if (!g_gen || g_noCode.contains(a_spell->GetFormID())) {
			return {};
		}
		if (!info_of(a_spell, info)) {
			g_noCode.insert(a_spell->GetFormID());  // no school, or not a castable spell: not asked again
			return {};
		}
		const auto added = g_gen->assign({ info });
		if (added.empty()) {
			g_noCode.insert(a_spell->GetFormID());
			return {};
		}
		for (const auto& name : file_added(added)) {
			write_file(g_mode, g_files[name]);
		}
		register_one(a_spell, info);
		api::bump_epoch();
		publish();
		logs::info("incantations: {} \"{}\" given on sight", added.begin()->first, added.begin()->second);
		auto code = table::display(a_spell);  // "" if a registration hook deregistered it just now
		if (!code.empty()) {
			api::send_event("VoiceCasting_Registration", std::format("registered|{}|{}", api::display_key(a_spell), lower(code)), 0.0f, a_spell);
		}
		return code;
	}

	void republish()
	{
		std::scoped_lock lock(g_lock);
		if (g_gen) {
			publish();
		}
	}

	std::string check_override(RE::SpellItem* a_spell, const std::string& a_code)
	{
		std::scoped_lock lock(g_lock);
		SpellInfo        info;
		if (!g_gen || !info_of(a_spell, info)) {
			return "this spell can't have an incantation (no school, or not a castable spell)";
		}
		const auto key = lower(spell_key(info.plugin, info.local));
		if (!g_gen->codes().contains(key)) {
			return "this spell has no incantation yet; it gets one when the player learns it or it is shown";
		}
		return check_code(info, key, a_code);
	}

	std::string sound_owner(const std::string& a_phrase)
	{
		std::scoped_lock lock(g_lock);
		const auto       sound = near_key(tidy(a_phrase));
		if (!g_gen || sound.empty()) {
			return {};
		}
		// every code the generator holds counts: known or not, deregistered (still reserved),
		// loaded or not; and every override, which the player hears instead
		for (const auto& [key, code] : api::overrides()) {
			if (near_key(code) == sound) {
				return key;
			}
		}
		for (const auto& [key, code] : g_gen->codes()) {
			if (near_key(code) == sound) {
				return key;
			}
		}
		return {};
	}

	std::string rules_text(RE::SpellItem* a_spell)
	{
		std::scoped_lock lock(g_lock);
		auto             text = std::format("roots=klzdr;consonants=bdfklrsz;vowels=aiu;mode={};min=3;max=8", g_mode < 0 ? length_mode() : g_mode);
		SpellInfo        info;
		if (a_spell && info_of(a_spell, info)) {
			text += std::format(";school={};tier={};element={};technique={};root={};meaning={}", info.school, info.tier, info.element, info.technique, meaning_word(info, 0),
				meaning_word(info, shape_of(info, g_mode < 0 ? length_mode() : g_mode).slots));
		}
		return text;
	}

	std::string status()
	{
		std::scoped_lock lock(g_lock);
		if (!g_gen) {
			return "The incantation table is not built yet.";
		}
		std::map<int, int> lengths;
		int                fixed = 0;
		for (const auto& [name, file] : g_files) {
			fixed += static_cast<int>(file.fixed.size());
		}
		for (const auto& [key, code] : g_gen->codes()) {
			lengths[static_cast<int>(near_key(code).size() / 2)] += 1;
		}
		std::string text = std::format("Incantations: {} ({} shipped)\nPlugin files: {}\n", g_gen->codes().size(), fixed, g_files.size());
		for (const auto& [syllables, count] : lengths) {
			text += std::format("{} syllables: {}\n", syllables, count);
		}
		text += std::format("Tags from: {}\nFolder: {}", g_catalog.empty() ? "spell effects (Heart of Magic catalog not found)" : "Heart of Magic catalog", folder(g_mode).string());
		return text;
	}
}
