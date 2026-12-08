#include "api.h"

#include "incant.h"
#include "listen.h"
#include "runes.h"
#include "table.h"

#include <cmath>
#include <cstring>
#include <set>

namespace api
{
	namespace
	{
		namespace fs = std::filesystem;
		using namespace VoiceCastingAPI;

		constexpr auto kPlayer = "player";
		constexpr auto kHookOwner = "registration hook";

		std::recursive_mutex g_lock;  // the state below (hooks run outside it)

		constexpr const char* kEvents[] = { Event::kHeard, Event::kCommand, Event::kPreCast, Event::kPostCast, Event::kRegistration, Event::kRecitation, Event::kBurstTick,
			Event::kBurstEnd, Event::kListening, Event::kModifiers, Event::kMishap, Event::kMishapMeasure };

		struct Hooked
		{
			Hook         hook;
			void*        user;
			std::int32_t priority;
			std::uint64_t order;
		};
		std::map<std::string, std::vector<Hooked>, std::less<>> g_hooks;  // event -> its hooks, first to run first
		std::uint64_t                                           g_hookOrder = 0;

		// held casts (Papyrus's pre-cast)
		struct Parked
		{
			std::shared_ptr<Context>              context;
			std::chrono::steady_clock::time_point until;
		};
		std::set<std::string>          g_holders;
		std::map<std::int32_t, Parked> g_parked;
		std::int32_t                   g_nextCast = 1;
		float                          g_holdSeconds = 1.0f;
		std::shared_ptr<Context>       g_lastCast;

		std::map<std::string, std::string> g_commands;  // id -> words

		// add-ons' settings pages (the MCM's Add-ons page)
		struct MenuPage
		{
			std::string owner, title;
			Hook        hook;
			void*       user;
		};
		std::vector<MenuPage>       g_menuPages;
		std::vector<MenuOptionData> g_menuOptions;          // the page being built, then as last built
		Context*                    g_menuBuilding = nullptr;
		std::int32_t                g_menuBuilt = -1;        // which page g_menuOptions is
		std::atomic<std::uint32_t>  g_subtitle = 0;          // the latest Show subtitle, so an older one's timer leaves it

		// lowercase key -> who holds its deregistration
		std::unordered_map<std::string, std::set<std::string>> g_deregistered;
		std::set<std::string>                                  g_incantationOff;   // lowercase keys: no generated incantation
		std::set<std::string>                                  g_nameOff;          // lowercase keys: not cast by saying its name (0.11.1)
		std::set<std::string>                                  g_chosen;           // lowercase shout and power keys the player chose (0.12.0)
		bool                                                   g_chosenPowers = false;  // only chosen powers answer (0.12.0)
		bool                                                   g_chosenShouts = false;  // only chosen shouts answer (0.12.0)
		std::map<std::string, float>                           g_modifierHold;     // owner -> seconds (SetModifierHold)
		std::unordered_map<std::string, std::string>           g_scriptOverrides;  // SetIncantation
		std::unordered_map<std::string, std::string>           g_hookOverrides;    // registration hooks
		std::unordered_map<RE::FormID, RE::FormID>             g_swaps;
		std::unordered_map<RE::FormID, float>                  g_cost;
		std::unordered_map<RE::FormID, float>                  g_experience;
		std::atomic<std::int32_t>                              g_epoch = 1;

		struct Modifier
		{
			std::string    words;
			ModifierEffect effect;
		};
		std::map<std::string, Modifier> g_modifiers;  // id -> words and Papyrus's multipliers
		std::vector<std::pair<std::string, std::string>> g_blockers;  // 0.14.0: owner -> reason, newest last

		using Clock = std::chrono::steady_clock;
		// A recitation does nothing with an unfinished reading by itself: its mod decides. What
		// Voice Casting offers is the quiet event (after quietSeconds with nothing read), an opt-in
		// fade at that moment, pausing, and whether casts carry and spend the charge.
		struct Recitation
		{
			std::vector<std::string> chunks;
			RE::FormID               spell = 0;  // 0: any spell
			float                    quietSeconds = 30.0f;  // 0: no quiet event
			bool                     forgetWhenQuiet = false;
			bool                     chargeCasts = true;  // casts carry the charge (and spend it)
			bool                     paused = false;      // not listened for; progress kept
			ModifierEffect           atFull;
			std::set<int>            heard;
			Clock::time_point        last{};
			bool                     quietSent = false;  // for this stretch of silence
		};
		std::map<std::string, Recitation> g_recitations;

		// owners that asked casts to wait for the phrase's end (SetWaitForPhraseEnd)
		std::set<std::string> g_waiters;

		// how recently a chunk must have been heard for a recitation to count as being read now
		constexpr auto kReading = 8s;

		// kept for the old call sites: forgetting is only ever the mod's choice now (poll_quiet)
		void expire(Recitation&) {}

		float fraction(const Recitation& a_rec)
		{
			return a_rec.chunks.empty() ? 0.0f : static_cast<float>(a_rec.heard.size()) / static_cast<float>(a_rec.chunks.size());
		}

		fs::path player_file()
		{
			return fs::path("Data/SKSE/Plugins/VoiceCasting") / "deregistered.json";
		}

		void save_player_deregistrations()
		{
			nlohmann::ordered_json doc;
			doc["about"] = "Spells taken out of voice casting from the Grimoire (all characters). Voice Casting keeps this file.";
			auto& spells = doc["spells"] = nlohmann::ordered_json::array();
			std::vector<std::string> keys;
			for (const auto& [key, owners] : g_deregistered) {
				if (owners.contains(kPlayer)) {
					keys.push_back(key);
				}
			}
			std::ranges::sort(keys);
			for (const auto& key : keys) {
				spells.push_back(key);
			}
			// spells that keep their name and bound phrases but whose generated incantation is off
			auto& quiet = doc["noIncantation"] = nlohmann::ordered_json::array();
			for (const auto& key : g_incantationOff) {
				quiet.push_back(key);
			}
			// spells whose name the player took off (0.11.1)
			auto& nameless = doc["noName"] = nlohmann::ordered_json::array();
			for (const auto& key : g_nameOff) {
				nameless.push_back(key);
			}
			// shouts and powers the player chose, and whether only those answer (0.12.0)
			auto& chosen = doc["chosen"] = nlohmann::ordered_json::array();
			for (const auto& key : g_chosen) {
				chosen.push_back(key);
			}
			doc["onlyChosenPowers"] = g_chosenPowers;
			doc["onlyChosenShouts"] = g_chosenShouts;
			std::error_code ec;
			fs::create_directories(player_file().parent_path(), ec);
			std::ofstream out(player_file(), std::ios::trunc);
			out << doc.dump(1, '\t') << "\n";
		}

		bool known_event(const char* a_event)
		{
			return a_event && std::ranges::any_of(kEvents, [&](const char* e) { return std::strcmp(e, a_event) == 0; });
		}

		bool i_add_hook(const char* a_event, Hook a_hook, void* a_user, std::int32_t a_priority)
		{
			if (!a_hook || !known_event(a_event)) {
				return false;
			}
			std::scoped_lock lock(g_lock);
			auto&            list = g_hooks[a_event];
			if (std::ranges::any_of(list, [&](const Hooked& h) { return h.hook == a_hook && h.user == a_user; })) {
				return false;
			}
			list.push_back({ a_hook, a_user, a_priority, g_hookOrder++ });
			std::ranges::stable_sort(list, [](const Hooked& a, const Hooked& b) { return a.priority != b.priority ? a.priority > b.priority : a.order < b.order; });
			return true;
		}

		bool i_remove_hook(const char* a_event, Hook a_hook, void* a_user)
		{
			if (!a_event) {
				return false;
			}
			std::scoped_lock lock(g_lock);
			const auto       it = g_hooks.find(std::string_view(a_event));
			return it != g_hooks.end() && std::erase_if(it->second, [&](const Hooked& h) { return h.hook == a_hook && h.user == a_user; }) > 0;
		}

		// a value a hook may write: one the event marked writable, or a custom "x." one (created)
		Context::Entry* writable(Context* a_context, const char* a_name, Context::Type a_type)
		{
			if (!a_context || !a_name) {
				return nullptr;
			}
			const auto it = a_context->values.find(std::string_view(a_name));
			if (it != a_context->values.end()) {
				return it->second.writable ? &it->second : nullptr;
			}
			if (std::strncmp(a_name, "x.", 2) != 0 || a_context->event == Event::kPostCast) {
				return nullptr;  // a finished cast takes no new values
			}
			auto& entry = a_context->values[a_name];
			entry.type = a_type;
			entry.writable = true;
			return &entry;
		}

		// one to any number of plain words, lowercase with single spaces; "" or why they won't do
		std::string clean_words(const std::string& a_words, std::string& a_phrase)
		{
			std::vector<std::string> words;
			std::string              word;
			for (const unsigned char c : a_words + " ") {
				if (std::isalpha(c) || c == '\'') {
					word += static_cast<char>(std::tolower(c));
				} else if (c == ' ') {
					if (!word.empty()) {
						words.push_back(word);
					}
					word.clear();
				} else {
					return "only letters, apostrophes and spaces";
				}
			}
			if (words.empty()) {
				return "no words";
			}
			constexpr std::string_view consonants = "bdfklrsz";
			constexpr std::string_view vowels = "aiu";
			a_phrase.clear();
			for (const auto& w : words) {
				// a bare incantation syllable would be heard as part of a spell's incantation
				if (w.size() == 2 && consonants.find(w[0]) != std::string_view::npos && vowels.find(w[1]) != std::string_view::npos) {
					return std::format("\"{}\" is an incantation syllable", w);
				}
				if (w == "stop" || w == "cease" || w == "enough" || w == "release") {
					return std::format("\"{}\" is a stop word", w);
				}
				a_phrase += (a_phrase.empty() ? "" : " ") + w;
			}
			return {};
		}

		std::size_t copy_out(const std::string& a_text, char* a_buffer, std::size_t a_size)
		{
			if (a_buffer && a_size > 0) {
				const auto n = (std::min)(a_text.size(), a_size - 1);
				std::memcpy(a_buffer, a_text.data(), n);
				a_buffer[n] = '\0';
			}
			return a_text.size();
		}

		std::string key_of(const RE::SpellItem* a_spell)
		{
			return a_spell ? table::key_of_spell(a_spell) : std::string{};
		}

		// the hooks' owner names, so a plugin's log lines can be told apart
		std::string owner_or_default(const char* a_owner)
		{
			return a_owner && *a_owner ? std::string(a_owner) : std::string("unnamed mod");
		}

		// a Papyrus event about registration: "deregistered|key|", "registered|key|ka dibi",
		// "changed|key|ka dibi"
		void announce(const char* a_what, RE::SpellItem* a_spell)
		{
			const auto code = a_spell ? table::display(a_spell) : std::string{};
			send_event("VoiceCasting_Registration", std::format("{}|{}|{}", a_what, display_key(a_spell), incant::lower(code)), 0.0f, a_spell);
		}

		// ---- the C++ interface ----
		// the "why not" text a function returns: good until this thread's next such call
		const char* why_text(std::string a_why)
		{
			thread_local std::string why;
			why = std::move(a_why);
			return why.c_str();
		}

		std::string text_or_empty(const char* a_text)
		{
			return a_text ? a_text : "";
		}

		std::size_t i_get_string(Context* a_context, const char* a_name, char* a_buffer, std::size_t a_size)
		{
			std::string out;
			if (!get_string(a_context, a_name, out)) {
				if (a_buffer && a_size > 0) {
					a_buffer[0] = '\0';
				}
				return 0;
			}
			return copy_out(out, a_buffer, a_size);
		}

		bool i_deregister(RE::SpellItem* a_spell, const char* a_owner) { return deregister(a_spell, owner_or_default(a_owner)); }
		bool i_reregister(RE::SpellItem* a_spell, const char* a_owner) { return reregister(a_spell, owner_or_default(a_owner)); }
		bool i_is_registered(RE::SpellItem* a_spell) { return is_registered(a_spell); }
		std::size_t i_get_incantation(RE::SpellItem* a_spell, char* a_buffer, std::size_t a_size) { return copy_out(incant::lower(table::display(a_spell)), a_buffer, a_size); }
		const char* i_set_incantation(RE::SpellItem* a_spell, const char* a_incantation) { return why_text(set_incantation(a_spell, text_or_empty(a_incantation))); }

		const char* i_register_modifier(const char* a_id, const char* a_words) { return why_text(register_modifier(text_or_empty(a_id), text_or_empty(a_words))); }
		bool i_unregister_modifier(const char* a_id) { return unregister_modifier(text_or_empty(a_id)); }
		const char* i_register_command(const char* a_id, const char* a_words) { return why_text(register_command(text_or_empty(a_id), text_or_empty(a_words))); }
		bool i_unregister_command(const char* a_id) { return unregister_command(text_or_empty(a_id)); }
		bool i_set_wait(const char* a_owner, bool a_wait) { return set_wait(owner_or_default(a_owner), a_wait); }

		const char* i_register_recitation(const char* a_id, const char* a_text, RE::SpellItem* a_spell, float a_quietSeconds, std::uint32_t a_flags)
		{
			const RecitationRules rules{ a_quietSeconds, (a_flags & kForgetWhenQuiet) != 0, (a_flags & kDontChargeCasts) == 0 };
			return why_text(register_recitation(text_or_empty(a_id), text_or_empty(a_text), a_spell, rules));
		}
		bool i_unregister_recitation(const char* a_id) { return unregister_recitation(text_or_empty(a_id)); }
		bool i_reset_recitation(const char* a_id) { return reset_recitation(text_or_empty(a_id)); }
		float i_recitation_progress(const char* a_id) { return recitation_progress(text_or_empty(a_id)); }
		bool i_set_recitation_progress(const char* a_id, float a_fraction) { return set_recitation_progress(text_or_empty(a_id), a_fraction); }
		bool i_pause_recitation(const char* a_id) { return pause_recitation(text_or_empty(a_id), true); }
		bool i_resume_recitation(const char* a_id) { return pause_recitation(text_or_empty(a_id), false); }
		float i_recitation_idle(const char* a_id) { return recitation_idle(text_or_empty(a_id)); }

		bool i_cast(RE::SpellItem* a_spell, const char* a_said)
		{
			const auto key = display_key(a_spell);
			if (key.empty()) {
				return false;
			}
			const auto said = text_or_empty(a_said);
			hearing::cast_key(key, said.empty() ? text_or_empty(a_spell->GetName()) : said);
			return true;
		}

		bool i_stop_burst()
		{
			if (!hearing::is_channeling()) {
				return false;
			}
			hearing::stop_channel();
			return true;
		}

		bool i_is_listening() { return hearing::is_listening(); }

		std::size_t i_query(const char* a_what, const char* a_argument, char* a_buffer, std::size_t a_size)
		{
			return copy_out(query(text_or_empty(a_what), text_or_empty(a_argument)), a_buffer, a_size);
		}

		// a recitation's progress or silence, to the "recitation" hooks and as a Papyrus event
		void tell_recitation(const std::string& a_id, RE::FormID a_spell, float a_progress, std::uint32_t a_heard, std::uint32_t a_total, bool a_quiet, bool a_forgotten)
		{
			auto*   spell = a_spell ? RE::TESForm::LookupByID<RE::SpellItem>(a_spell) : nullptr;
			Context context;
			context.event = Event::kRecitation;
			context.put_text("id", a_id);
			context.put_form("spell", spell);
			context.put_float("progress", a_progress);
			context.put_int("heard", a_heard);
			context.put_int("total", a_total);
			context.put_int("quiet", a_quiet);
			context.put_int("forgotten", a_forgotten);
			run_hooks(Event::kRecitation, context);
			// Papyrus: "id|heard|total" (quiet: "id|heard|total|forgotten" with forgotten 0 or 1),
			// numArg the fraction read, sender the recitation's spell (or none)
			if (a_quiet) {
				send_event("VoiceCasting_RecitationQuiet", std::format("{}|{}|{}|{}", a_id, a_heard, a_total, a_forgotten ? 1 : 0), a_progress, spell);
			} else {
				send_event("VoiceCasting_Recitation", std::format("{}|{}|{}", a_id, a_heard, a_total), a_progress, spell);
			}
		}

		bool i_add_menu_page(const char* a_owner, const char* a_title, Hook a_hook, void* a_user) { return add_menu_page(owner_or_default(a_owner), text_or_empty(a_title), a_hook, a_user); }
		bool i_remove_menu_page(const char* a_owner, const char* a_title) { return remove_menu_page(owner_or_default(a_owner), text_or_empty(a_title)); }
		bool i_menu_option(Context* a_page, const char* a_type, const char* a_id, const char* a_label, const char* a_value, const char* a_extra, const char* a_help)
		{
			return menu_option(a_page, { text_or_empty(a_type), text_or_empty(a_id), text_or_empty(a_label), text_or_empty(a_value), text_or_empty(a_extra), text_or_empty(a_help) });
		}
		bool i_show(const char* a_text, const char* a_where, float a_seconds) { return show(text_or_empty(a_text), text_or_empty(a_where), a_seconds); }
		bool i_set_modifier_hold(const char* a_owner, float a_seconds) { return set_modifier_hold(owner_or_default(a_owner), a_seconds); }
		const char* i_register_mishap(const char* a_id, const char* a_name, float a_weight, Hook a_hook, void* a_user)
		{
			if (!a_hook) {
				return "no hook";
			}
			static std::string why;  // the last refusal (a static string, as the header promises)
			why = runes::register_mishap(text_or_empty(a_id), text_or_empty(a_name), a_weight, a_hook, a_user);
			return why.empty() ? "" : why.c_str();
		}
		bool i_unregister_mishap(const char* a_id) { return runes::unregister_mishap(text_or_empty(a_id)); }
		bool i_set_mishap_severity(const char* a_id, float a_min, float a_max) { return runes::set_mishap_severity(text_or_empty(a_id), a_min, a_max); }
		bool i_block_casting(const char* a_owner, bool a_block, const char* a_reason) { return block_casting(owner_or_default(a_owner), a_block, text_or_empty(a_reason)); }
		bool i_set_mishap_description(const char* a_id, const char* a_text) { return runes::set_mishap_description(text_or_empty(a_id), text_or_empty(a_text)); }

		// Append only: a function's place in this table never changes (include/VoiceCastingAPI.h).
		IVoiceCasting g_interface{
			sizeof(IVoiceCasting),
			kVersion,
			i_add_hook,
			i_remove_hook,
			get_float,
			set_float,
			get_int,
			set_int,
			i_get_string,
			set_string,
			get_form,
			set_form,
			i_deregister,
			i_reregister,
			i_is_registered,
			i_get_incantation,
			i_set_incantation,
			i_register_modifier,
			i_unregister_modifier,
			i_register_command,
			i_unregister_command,
			i_set_wait,
			i_register_recitation,
			i_unregister_recitation,
			i_reset_recitation,
			i_recitation_progress,
			i_set_recitation_progress,
			i_pause_recitation,
			i_resume_recitation,
			i_recitation_idle,
			i_cast,
			i_stop_burst,
			i_is_listening,
			i_query,
			// 0.9.6
			i_add_menu_page,
			i_remove_menu_page,
			i_menu_option,
			i_show,
			// 0.10.0
			i_set_modifier_hold,
			// 0.13.0
			i_register_mishap,
			i_unregister_mishap,
			// 0.14.0
			i_set_mishap_severity,
			i_block_casting,
			// 0.15.0
			i_set_mishap_description,
		};
	}

	// ---- main.cpp ----

	void load_player_deregistrations()
	{
		std::ifstream in(player_file());
		if (!in) {
			return;
		}
		try {
			nlohmann::json doc;
			in >> doc;
			std::scoped_lock lock(g_lock);
			if (const auto spells = doc.find("spells"); spells != doc.end() && spells->is_array()) {
				for (const auto& key : *spells) {
					if (key.is_string()) {
						g_deregistered[incant::lower(key.get<std::string>())].insert(kPlayer);
					}
				}
			}
			if (const auto quiet = doc.find("noIncantation"); quiet != doc.end() && quiet->is_array()) {
				for (const auto& key : *quiet) {
					if (key.is_string()) {
						g_incantationOff.insert(incant::lower(key.get<std::string>()));
					}
				}
			}
			if (const auto nameless = doc.find("noName"); nameless != doc.end() && nameless->is_array()) {
				for (const auto& key : *nameless) {
					if (key.is_string()) {
						g_nameOff.insert(incant::lower(key.get<std::string>()));
					}
				}
			}
			if (const auto chosen = doc.find("chosen"); chosen != doc.end() && chosen->is_array()) {
				for (const auto& key : *chosen) {
					if (key.is_string()) {
						g_chosen.insert(incant::lower(key.get<std::string>()));
					}
				}
			}
			g_chosenPowers = doc.value("onlyChosenPowers", false);
			g_chosenShouts = doc.value("onlyChosenShouts", false);
			logs::info("api: {} spells you took out of voice casting, {} without their incantation, {} without their name", g_deregistered.size(), g_incantationOff.size(), g_nameOff.size());
			logs::info("api: {} chosen shouts and powers; only chosen powers {}, only chosen shouts {}", g_chosen.size(), g_chosenPowers, g_chosenShouts);
		} catch (const std::exception& e) {
			logs::warn("api: {} unreadable ({})", player_file().string(), e.what());
		}
	}

	void send_interface()
	{
		if (auto* messaging = SKSE::GetMessagingInterface()) {
			messaging->Dispatch(kMessageInterface, &g_interface, sizeof(IVoiceCasting), nullptr);
		}
	}

	IVoiceCasting* interface_for(std::uint32_t a_version)
	{
		return a_version <= kVersion ? &g_interface : nullptr;
	}

	// ---- registration state ----

	bool is_registered(const std::string& a_key)
	{
		std::scoped_lock lock(g_lock);
		const auto       it = g_deregistered.find(a_key);
		return it == g_deregistered.end() || it->second.empty();
	}

	bool is_registered(const RE::SpellItem* a_spell)
	{
		return a_spell && is_registered(key_of(a_spell));
	}

	std::string deregistered_by(const RE::SpellItem* a_spell)
	{
		std::scoped_lock lock(g_lock);
		const auto       it = g_deregistered.find(key_of(a_spell));
		std::string      out;
		if (it != g_deregistered.end()) {
			for (const auto& owner : it->second) {
				out += (out.empty() ? "" : ", ") + owner;
			}
		}
		return out;
	}

	bool deregister(RE::SpellItem* a_spell, const std::string& a_owner)
	{
		const auto key = key_of(a_spell);
		if (key.empty()) {
			return false;
		}
		bool wasRegistered;
		{
			std::scoped_lock lock(g_lock);
			auto&            owners = g_deregistered[key];
			wasRegistered = owners.empty();
			if (!owners.insert(a_owner).second) {
				return true;  // this owner already holds it
			}
			if (a_owner == kPlayer) {
				save_player_deregistrations();
			}
		}
		bump_epoch();
		logs::info("api: {} taken out of voice casting by {}", display_key(a_spell), a_owner);
		if (wasRegistered) {
			incant::republish();
			hearing::refresh_phrases();
			announce("deregistered", a_spell);
		}
		return true;
	}

	bool reregister(RE::SpellItem* a_spell, const std::string& a_owner)
	{
		const auto key = key_of(a_spell);
		bool       nowRegistered;
		{
			std::scoped_lock lock(g_lock);
			const auto       it = g_deregistered.find(key);
			if (it == g_deregistered.end() || !it->second.erase(a_owner)) {
				return false;  // this owner held nothing
			}
			nowRegistered = it->second.empty();
			if (nowRegistered) {
				g_deregistered.erase(it);
			}
			if (a_owner == kPlayer) {
				save_player_deregistrations();
			}
		}
		bump_epoch();
		logs::info("api: {} released by {}{}", display_key(a_spell), a_owner, nowRegistered ? "; voice-cast again" : "");
		if (nowRegistered) {
			incant::republish();
			hearing::refresh_phrases();
			announce("registered", a_spell);
		}
		return true;
	}

	bool player_off(const std::string& a_key)
	{
		std::scoped_lock lock(g_lock);
		const auto       it = g_deregistered.find(a_key);
		return it != g_deregistered.end() && it->second.contains(kPlayer);
	}

	bool set_player_off(const std::string& a_key, bool a_off)
	{
		const auto key = incant::lower(a_key);
		if (key.empty()) {
			return false;
		}
		{
			std::scoped_lock lock(g_lock);
			if (a_off) {
				if (!g_deregistered[key].insert(kPlayer).second) {
					return true;  // already off
				}
			} else {
				const auto it = g_deregistered.find(key);
				if (it == g_deregistered.end() || !it->second.erase(kPlayer)) {
					return true;  // already on
				}
				if (it->second.empty()) {
					g_deregistered.erase(it);
				}
			}
			save_player_deregistrations();
		}
		bump_epoch();
		logs::info("api: {} {} by the player", key, a_off ? "switched off" : "switched on again");
		hearing::refresh_phrases();
		return true;
	}

	namespace
	{
		// "shout:skyrim.esm|0x013e07#2" -> "shout:skyrim.esm|0x013e07"
		std::string chosen_key(const std::string& a_key)
		{
			auto key = incant::lower(a_key);
			if (key.starts_with("shout:")) {
				if (const auto hash = key.rfind('#'); hash != std::string::npos) {
					key.resize(hash);
				}
			}
			return key;
		}
	}

	bool chosen(const std::string& a_key)
	{
		const auto       key = chosen_key(a_key);
		std::scoped_lock lock(g_lock);
		return g_chosen.contains(key);
	}

	bool set_chosen(const std::string& a_key, bool a_chosen)
	{
		const auto key = chosen_key(a_key);
		if (!key.starts_with("power:") && !key.starts_with("shout:")) {
			return false;
		}
		{
			std::scoped_lock lock(g_lock);
			if (a_chosen ? !g_chosen.insert(key).second : !g_chosen.erase(key)) {
				return true;  // already so
			}
			save_player_deregistrations();
		}
		logs::info("api: {} {}", key, a_chosen ? "chosen" : "no longer chosen");
		hearing::refresh_phrases();
		return true;
	}

	bool chosen_only(const std::string& a_group)
	{
		const auto       group = incant::lower(a_group);
		std::scoped_lock lock(g_lock);
		return group == "powers" ? g_chosenPowers : group == "shouts" ? g_chosenShouts : false;
	}

	bool set_chosen_only(const std::string& a_group, bool a_on)
	{
		const auto group = incant::lower(a_group);
		{
			std::scoped_lock lock(g_lock);
			bool*            flag = group == "powers" ? &g_chosenPowers : group == "shouts" ? &g_chosenShouts : nullptr;
			if (!flag) {
				return false;
			}
			if (*flag == a_on) {
				return true;
			}
			*flag = a_on;
			save_player_deregistrations();
		}
		logs::info("api: only chosen {} {}", group, a_on ? "on" : "off");
		hearing::refresh_phrases();
		return true;
	}

	bool held_back(const std::string& a_key)
	{
		const auto key = chosen_key(a_key);
		const bool power = key.starts_with("power:");
		if (!power && !key.starts_with("shout:")) {
			return false;
		}
		std::scoped_lock lock(g_lock);
		return (power ? g_chosenPowers : g_chosenShouts) && !g_chosen.contains(key);
	}

	bool incantation_off(const std::string& a_key)
	{
		std::scoped_lock lock(g_lock);
		return g_incantationOff.contains(a_key);
	}

	bool incantation_off(const RE::SpellItem* a_spell)
	{
		return a_spell && incantation_off(key_of(a_spell));
	}

	bool set_incantation_off(RE::SpellItem* a_spell, bool a_off)
	{
		const auto key = key_of(a_spell);
		if (key.empty()) {
			return false;
		}
		{
			std::scoped_lock lock(g_lock);
			if (a_off ? !g_incantationOff.insert(key).second : !g_incantationOff.erase(key)) {
				return true;  // already so
			}
			save_player_deregistrations();
		}
		bump_epoch();
		logs::info("api: {} {} its generated incantation", display_key(a_spell), a_off ? "loses" : "gets back");
		incant::republish();
		hearing::refresh_phrases();
		announce(a_off ? "incantation off" : "incantation on", a_spell);
		return true;
	}

	bool name_off(const std::string& a_key)
	{
		std::scoped_lock lock(g_lock);
		return g_nameOff.contains(a_key);
	}

	bool name_off(const RE::SpellItem* a_spell)
	{
		return a_spell && name_off(key_of(a_spell));
	}

	bool set_name_off(RE::SpellItem* a_spell, bool a_off)
	{
		const auto key = key_of(a_spell);
		if (key.empty()) {
			return false;
		}
		{
			std::scoped_lock lock(g_lock);
			if (a_off ? !g_nameOff.insert(key).second : !g_nameOff.erase(key)) {
				return true;  // already so
			}
			save_player_deregistrations();
		}
		bump_epoch();
		logs::info("api: {} {} its name", display_key(a_spell), a_off ? "is no longer cast by" : "is cast by");
		hearing::refresh_phrases();
		return true;
	}

	bool set_modifier_hold(const std::string& a_owner, float a_seconds)
	{
		{
			std::scoped_lock lock(g_lock);
			if (std::isfinite(a_seconds) && a_seconds > 0.0f) {
				g_modifierHold[a_owner] = (std::min)(a_seconds, 120.0f);
			} else {
				g_modifierHold.erase(a_owner);
			}
		}
		hearing::refresh_options();
		return true;
	}

	float modifier_hold()
	{
		std::scoped_lock lock(g_lock);
		float            longest = 0.0f;
		for (const auto& [owner, seconds] : g_modifierHold) {
			longest = (std::max)(longest, seconds);
		}
		return longest;
	}

	std::int32_t epoch()
	{
		return g_epoch;
	}

	void bump_epoch()
	{
		++g_epoch;
	}

	// ---- incantation overrides ----

	std::unordered_map<std::string, std::string> overrides()
	{
		std::scoped_lock lock(g_lock);
		auto             out = g_scriptOverrides;
		for (const auto& [key, code] : g_hookOverrides) {
			out[key] = code;  // a hook decides last
		}
		return out;
	}

	void begin_registration()
	{
		std::scoped_lock lock(g_lock);
		g_hookOverrides.clear();
		for (auto it = g_deregistered.begin(); it != g_deregistered.end();) {
			it->second.erase(kHookOwner);
			it = it->second.empty() ? g_deregistered.erase(it) : std::next(it);
		}
	}

	std::string run_registration_hooks(const RegistrationInput& a_in, const std::function<std::string(const std::string&)>& a_check)
	{
		if (!has_hooks(Event::kRegistration) || !a_in.info) {
			return {};
		}
		const auto display = display_key(a_in.spell);
		const bool was = is_registered(a_in.key);
		Context    reg;
		reg.event = Event::kRegistration;
		reg.put_form("spell", a_in.spell);
		reg.put_text("key", display);
		reg.put_text("incantation", a_in.code, true);  // set it to give the spell yours
		reg.put_int("registered", was, true);           // set 0 to take the spell out of voice casting
		reg.put_text("proposed", a_in.code);
		reg.put_text("school", a_in.info->school);
		reg.put_text("tier", a_in.info->tier);
		reg.put_text("element", a_in.info->element);
		reg.put_text("technique", a_in.info->technique);
		reg.put_text("root", a_in.root);
		reg.put_text("meaning", a_in.meaning);
		reg.put_int("lengthMode", a_in.mode);
		reg.put_int("minSyllables", 3);
		reg.put_int("maxSyllables", 8);
		reg.put_text("rootConsonants", "klzdr");
		reg.put_text("consonants", "bdfklrsz");
		reg.put_text("vowels", "aiu");
		run_hooks(Event::kRegistration, reg);

		std::string chosen;
		if (const auto wanted = incant::lower(reg.text("incantation")); !wanted.empty() && wanted != incant::lower(a_in.code)) {
			if (const auto why = a_check(wanted); why.empty()) {
				chosen = wanted;
			} else {
				logs::warn("api: a registration hook's incantation \"{}\" for {} refused: {}", wanted, display, why);
			}
		}
		std::scoped_lock lock(g_lock);
		if (was && !reg.flag("registered")) {
			g_deregistered[a_in.key].insert(kHookOwner);
		}
		if (!chosen.empty()) {
			g_hookOverrides[a_in.key] = chosen;
		}
		return chosen;
	}

	std::string set_incantation(RE::SpellItem* a_spell, const std::string& a_code)
	{
		const auto key = key_of(a_spell);
		if (key.empty()) {
			return "no such spell";
		}
		const auto wanted = incant::lower(a_code);
		if (wanted.empty()) {
			{
				std::scoped_lock lock(g_lock);
				if (!g_scriptOverrides.erase(key)) {
					return {};
				}
			}
		} else {
			if (auto why = incant::check_override(a_spell, wanted); !why.empty()) {
				return why;
			}
			std::scoped_lock lock(g_lock);
			g_scriptOverrides[key] = wanted;
		}
		bump_epoch();
		incant::republish();
		logs::info("api: {} incantation set to \"{}\" by a script", display_key(a_spell), wanted.empty() ? "(its own)" : wanted);
		announce("changed", a_spell);
		return {};
	}

	// ---- casting ----

	// ---- modifier words ----

	std::string register_modifier(const std::string& a_id, const std::string& a_words, ModifierEffect a_effect)
	{
		const auto id = incant::lower(a_id);
		if (id.empty() || id.find_first_of(",|") != std::string::npos) {
			return "the id must be a name without commas or bars";
		}
		std::string phrase;
		if (auto why = clean_words(a_words, phrase); !why.empty()) {
			return why;
		}
		{
			std::scoped_lock lock(g_lock);
			for (const auto& [other, mod] : g_modifiers) {
				if (other != id && mod.words == phrase) {
					return std::format("\"{}\" is already the modifier \"{}\"", phrase, other);
				}
			}
			for (const auto& [other, words] : g_commands) {
				if (words == phrase) {
					return std::format("\"{}\" is already the command \"{}\"", phrase, other);
				}
			}
			g_modifiers[id] = { phrase, a_effect };
		}
		logs::info("api: modifier \"{}\" is \"{}\"", id, phrase);
		hearing::refresh_options();
		return {};
	}

	bool unregister_modifier(const std::string& a_id)
	{
		{
			std::scoped_lock lock(g_lock);
			if (!g_modifiers.erase(incant::lower(a_id))) {
				return false;
			}
		}
		logs::info("api: modifier \"{}\" removed", incant::lower(a_id));
		hearing::refresh_options();
		return true;
	}

	std::vector<std::pair<std::string, std::string>> modifiers()
	{
		std::scoped_lock                                 lock(g_lock);
		std::vector<std::pair<std::string, std::string>> out;
		for (const auto& [id, mod] : g_modifiers) {
			out.emplace_back(id, mod.words);
		}
		return out;
	}

	float modifier_cost(const std::string& a_id)
	{
		std::scoped_lock lock(g_lock);
		const auto       it = g_modifiers.find(incant::lower(a_id));
		return it == g_modifiers.end() ? 1.0f : it->second.effect.cost;
	}

	// ---- recitations ----

	std::string register_recitation(const std::string& a_id, const std::string& a_text, RE::SpellItem* a_spell, const RecitationRules& a_rules, ModifierEffect a_atFull)
	{
		const auto id = incant::lower(a_id);
		if (id.empty() || id.find_first_of(",|=") != std::string::npos) {
			return "the id must be a name without commas, bars or equals signs";
		}
		auto chunks = incant::chunk_text(a_text);
		if (chunks.empty()) {
			return "the text has no words";
		}
		{
			std::scoped_lock lock(g_lock);
			auto&            rec = g_recitations[id];
			rec = {};
			rec.chunks = std::move(chunks);
			rec.spell = a_spell ? a_spell->GetFormID() : 0;
			rec.quietSeconds = std::isfinite(a_rules.quietSeconds) && a_rules.quietSeconds > 0.0f ? a_rules.quietSeconds : 0.0f;
			rec.forgetWhenQuiet = a_rules.forgetWhenQuiet;
			rec.chargeCasts = a_rules.chargeCasts;
			rec.atFull = a_atFull;
			logs::info("api: recitation \"{}\": {} chunks, for {}; quiet after {:.0f} s{}{}", id, rec.chunks.size(), a_spell ? display_key(a_spell) : "any spell", rec.quietSeconds,
				rec.forgetWhenQuiet ? ", then forgotten" : "", rec.chargeCasts ? "" : "; casts don't carry it");
		}
		hearing::refresh_options();
		return {};
	}

	bool pause_recitation(const std::string& a_id, bool a_paused)
	{
		{
			std::scoped_lock lock(g_lock);
			const auto       it = g_recitations.find(incant::lower(a_id));
			if (it == g_recitations.end()) {
				return false;
			}
			if (it->second.paused == a_paused) {
				return true;
			}
			it->second.paused = a_paused;
			it->second.quietSent = false;
			if (!a_paused) {
				it->second.last = Clock::now();  // the silence starts over from the resume
			}
		}
		hearing::refresh_options();  // a paused passage leaves the grammar
		return true;
	}

	float recitation_idle(const std::string& a_id)
	{
		std::scoped_lock lock(g_lock);
		const auto       it = g_recitations.find(incant::lower(a_id));
		if (it == g_recitations.end() || it->second.heard.empty()) {
			return -1.0f;
		}
		return std::chrono::duration<float>(Clock::now() - it->second.last).count();
	}

	bool reading_now()
	{
		std::scoped_lock lock(g_lock);
		const auto       now = Clock::now();
		return std::ranges::any_of(g_recitations, [&](const auto& a_entry) {
			const auto& rec = a_entry.second;
			return !rec.paused && !rec.heard.empty() && now - rec.last < kReading;
		});
	}

	bool set_wait(const std::string& a_owner, bool a_wait)
	{
		std::scoped_lock lock(g_lock);
		return a_wait ? g_waiters.insert(a_owner).second : g_waiters.erase(a_owner) > 0;
	}

	bool wait_requested()
	{
		std::scoped_lock lock(g_lock);
		return !g_waiters.empty();
	}

	std::vector<QuietRecitation> poll_quiet()
	{
		std::vector<QuietRecitation> out;
		std::scoped_lock             lock(g_lock);
		const auto                   now = Clock::now();
		for (auto& [id, rec] : g_recitations) {
			if (rec.paused || rec.quietSent || rec.heard.empty() || rec.quietSeconds <= 0.0f || now - rec.last < std::chrono::duration<float>(rec.quietSeconds)) {
				continue;
			}
			rec.quietSent = true;
			out.push_back({ id, rec.spell, fraction(rec), static_cast<std::uint32_t>(rec.heard.size()), static_cast<std::uint32_t>(rec.chunks.size()), rec.forgetWhenQuiet });
			if (rec.forgetWhenQuiet) {
				rec.heard.clear();
			}
		}
		return out;
	}

	bool unregister_recitation(const std::string& a_id)
	{
		{
			std::scoped_lock lock(g_lock);
			if (!g_recitations.erase(incant::lower(a_id))) {
				return false;
			}
		}
		hearing::refresh_options();
		return true;
	}

	bool reset_recitation(const std::string& a_id)
	{
		std::scoped_lock lock(g_lock);
		const auto       it = g_recitations.find(incant::lower(a_id));
		if (it == g_recitations.end()) {
			return false;
		}
		it->second.heard.clear();
		return true;
	}

	bool unread_chunk(const std::string& a_id, int a_chunk)
	{
		std::scoped_lock lock(g_lock);
		const auto       it = g_recitations.find(incant::lower(a_id));
		return it != g_recitations.end() && it->second.heard.erase(a_chunk) > 0;
	}

	float recitation_progress(const std::string& a_id)
	{
		std::scoped_lock lock(g_lock);
		const auto       it = g_recitations.find(incant::lower(a_id));
		if (it == g_recitations.end()) {
			return -1.0f;
		}
		expire(it->second);
		return fraction(it->second);
	}

	std::vector<std::pair<std::string, std::vector<std::string>>> recitations()
	{
		std::scoped_lock                                              lock(g_lock);
		std::vector<std::pair<std::string, std::vector<std::string>>> out;
		for (const auto& [id, rec] : g_recitations) {
			if (!rec.paused) {  // a paused passage isn't listened for
				out.emplace_back(id, rec.chunks);
			}
		}
		return out;
	}

	std::vector<RecitationView> recitation_views()
	{
		std::scoped_lock            lock(g_lock);
		std::vector<RecitationView> out;
		for (auto& [id, rec] : g_recitations) {
			if (rec.paused) {
				continue;
			}
			expire(rec);
			out.push_back({ id, rec.chunks, std::vector<int>(rec.heard.begin(), rec.heard.end()) });
		}
		return out;
	}

	std::string recited(const std::string& a_id, const std::vector<int>& a_chunks)
	{
		float       progress;
		std::size_t heard, total;
		RE::FormID  spell = 0;
		{
			std::scoped_lock lock(g_lock);
			const auto       it = g_recitations.find(a_id);
			if (it == g_recitations.end()) {
				return {};
			}
			auto& rec = it->second;
			expire(rec);
			for (const int c : a_chunks) {
				if (c >= 0 && c < static_cast<int>(rec.chunks.size())) {
					rec.heard.insert(c);
				}
			}
			rec.last = Clock::now();
			rec.quietSent = false;
			progress = fraction(rec);
			heard = rec.heard.size();
			total = rec.chunks.size();
			spell = rec.spell;
		}
		tell_recitation(a_id, spell, progress, static_cast<std::uint32_t>(heard), static_cast<std::uint32_t>(total), false, false);
		return std::format("Reciting {}: {:.0f}% ({} of {})", a_id, progress * 100.0f, heard, total);
	}

	void announce_quiet(const QuietRecitation& a_quiet)
	{
		logs::info("api: recitation \"{}\" quiet at {:.0f}% read{}", a_quiet.id, a_quiet.progress * 100.0f, a_quiet.forgotten ? "; forgotten" : "");
		tell_recitation(a_quiet.id, a_quiet.spell, a_quiet.progress, a_quiet.heard, a_quiet.total, true, a_quiet.forgotten);
	}

	std::string recitation_charges(const RE::SpellItem* a_spell)
	{
		std::scoped_lock lock(g_lock);
		std::string      out;
		for (auto& [id, rec] : g_recitations) {
			if (rec.paused || !rec.chargeCasts || rec.heard.empty() || (rec.spell && (!a_spell || rec.spell != a_spell->GetFormID()))) {
				continue;
			}
			out += std::format("{}{}={:.3f}", out.empty() ? "" : ",", id, fraction(rec));
		}
		return out;
	}

	void spend_recitations(const RE::SpellItem* a_spell)
	{
		std::scoped_lock lock(g_lock);
		for (auto& [id, rec] : g_recitations) {
			if (!rec.paused && rec.chargeCasts && !rec.heard.empty() && (!rec.spell || (a_spell && rec.spell == a_spell->GetFormID()))) {
				rec.heard.clear();
			}
		}
	}

	void pre_cast(Context& a_cast)
	{
		{
			std::scoped_lock lock(g_lock);
			const auto       scale = [&](const char* a_name, float a_factor) {
                if (const auto it = a_cast.values.find(std::string_view(a_name)); it != a_cast.values.end()) {
                    it->second.number *= a_factor;
                }
			};
			// the recitations' charges, as Papyrus asked: 1 + (at full - 1) x the fraction read
			const std::string charges = a_cast.text("recitations");
			std::size_t       at = 0;
			while (at < charges.size()) {
				auto end = charges.find(',', at);
				end = end == std::string::npos ? charges.size() : end;
				const auto item = charges.substr(at, end - at);
				const auto eq = item.find('=');
				if (eq != std::string::npos) {
					if (const auto it = g_recitations.find(item.substr(0, eq)); it != g_recitations.end()) {
						const float f = std::strtof(item.c_str() + eq + 1, nullptr);
						const auto& full = it->second.atFull;
						scale("magnitude", 1.0f + (full.magnitude - 1.0f) * f);
						scale("duration", 1.0f + (full.duration - 1.0f) * f);
						scale("cost", 1.0f + (full.cost - 1.0f) * f);
					}
				}
				at = end + 1;
			}
			// the modifier words' own multipliers (Papyrus RegisterModifier)
			const std::string heard = a_cast.text("modifiers");
			std::size_t       start = 0;
			while (start < heard.size()) {
				auto end = heard.find(',', start);
				end = end == std::string::npos ? heard.size() : end;
				if (const auto it = g_modifiers.find(heard.substr(start, end - start)); it != g_modifiers.end()) {
					scale("magnitude", it->second.effect.magnitude);
					scale("duration", it->second.effect.duration);
					scale("cost", it->second.effect.cost);
				}
				start = end + 1;
			}
			if (auto* spell = a_cast.form("spell")) {
				if (const auto it = g_swaps.find(spell->GetFormID()); it != g_swaps.end() && RE::TESForm::LookupByID<RE::SpellItem>(it->second)) {
					a_cast.values["spell"].form = it->second;
				}
			}
			if (auto* spell = a_cast.form("spell")) {
				if (const auto it = g_cost.find(spell->GetFormID()); it != g_cost.end()) {
					scale("cost", it->second);
				}
				if (const auto it = g_experience.find(spell->GetFormID()); it != g_experience.end()) {
					scale("experience", it->second);
				}
			}
		}
		run_hooks(Event::kPreCast, a_cast, "cancel");  // a cancelled cast is not offered to later hooks
	}

	void post_cast(std::shared_ptr<Context> a_cast)
	{
		a_cast->event = Event::kPostCast;
		a_cast->freeze();
		run_hooks(Event::kPostCast, *a_cast);
		{
			std::scoped_lock lock(g_lock);
			g_lastCast = a_cast;  // Papyrus reads it as cast 0
		}
		// Papyrus: "failure|key|incantation|heard|modifiers" (failure "" on success; fields are only
		// ever added at the end), numArg the magicka spent. GetCastString(0, name) has every value.
		send_event("VoiceCasting_PostCast", std::format("{}|{}|{}|{}|{}", a_cast->text("failure"), a_cast->text("key"), a_cast->text("incantation"), a_cast->text("heard"), a_cast->text("modifiers")),
			static_cast<float>(a_cast->number("magickaSpent")), a_cast->form_as<RE::SpellItem>("spell"));
	}

	// ---- hooks ----

	bool has_hooks(const char* a_event)
	{
		std::scoped_lock lock(g_lock);
		const auto       it = g_hooks.find(std::string_view(a_event));
		return it != g_hooks.end() && !it->second.empty();
	}

	void run_hooks(const char* a_event, Context& a_context, const char* a_stopOn)
	{
		std::vector<Hooked> hooks;
		{
			std::scoped_lock lock(g_lock);
			if (const auto it = g_hooks.find(std::string_view(a_event)); it != g_hooks.end()) {
				hooks = it->second;
			}
		}
		for (const auto& h : hooks) {
			h.hook(&a_context, h.user);
			if (a_stopOn && a_context.flag(a_stopOn)) {
				break;
			}
		}
	}

	bool get_float(Context* a_context, const char* a_name, float* a_out)
	{
		std::scoped_lock lock(g_lock);
		const auto*      e = a_context && a_name ? a_context->find(a_name) : nullptr;
		if (!e || e->type == Context::Type::kForm || !a_out) {
			return false;
		}
		*a_out = static_cast<float>(a_context->number(a_name));
		return true;
	}

	bool set_float(Context* a_context, const char* a_name, float a_value)
	{
		std::scoped_lock lock(g_lock);
		auto*            e = writable(a_context, a_name, Context::Type::kFloat);
		if (!e || e->type == Context::Type::kForm) {
			return false;
		}
		if (e->type == Context::Type::kString) {
			e->text = std::format("{:g}", a_value);
		} else {
			e->number = e->type == Context::Type::kInt ? std::round(a_value) : a_value;
		}
		return true;
	}

	bool get_int(Context* a_context, const char* a_name, std::int32_t* a_out)
	{
		float value = 0.0f;
		if (!a_out || !get_float(a_context, a_name, &value)) {
			return false;
		}
		*a_out = static_cast<std::int32_t>(std::lround(value));
		return true;
	}

	bool set_int(Context* a_context, const char* a_name, std::int32_t a_value)
	{
		std::scoped_lock lock(g_lock);
		auto*            e = writable(a_context, a_name, Context::Type::kInt);
		if (!e || e->type == Context::Type::kForm) {
			return false;
		}
		if (e->type == Context::Type::kString) {
			e->text = std::to_string(a_value);
		} else {
			e->number = a_value;
		}
		return true;
	}

	bool get_string(Context* a_context, const char* a_name, std::string& a_out)
	{
		std::scoped_lock lock(g_lock);
		if (!a_context || !a_name || !a_context->find(a_name)) {
			return false;
		}
		a_out = a_context->text(a_name);
		return true;
	}

	bool set_string(Context* a_context, const char* a_name, const char* a_value)
	{
		std::scoped_lock lock(g_lock);
		auto*            e = writable(a_context, a_name, Context::Type::kString);
		if (!e || e->type == Context::Type::kForm) {
			return false;
		}
		const std::string value = a_value ? a_value : "";
		if (e->type == Context::Type::kString) {
			e->text = value;
		} else {
			e->number = std::strtod(value.c_str(), nullptr);
		}
		return true;
	}

	bool get_form(Context* a_context, const char* a_name, RE::TESForm** a_out)
	{
		std::scoped_lock lock(g_lock);
		const auto*      e = a_context && a_name ? a_context->find(a_name) : nullptr;
		if (!e || e->type != Context::Type::kForm || !a_out) {
			return false;
		}
		*a_out = e->form ? RE::TESForm::LookupByID(e->form) : nullptr;
		return true;
	}

	bool set_form(Context* a_context, const char* a_name, RE::TESForm* a_value)
	{
		std::scoped_lock lock(g_lock);
		auto*            e = writable(a_context, a_name, Context::Type::kForm);
		if (!e || e->type != Context::Type::kForm) {
			return false;
		}
		e->form = a_value ? a_value->GetFormID() : 0;
		return true;
	}

	// ---- held casts ----

	bool hold_casts(const std::string& a_owner, bool a_hold)
	{
		std::scoped_lock lock(g_lock);
		return a_hold ? g_holders.insert(a_owner).second : g_holders.erase(a_owner) > 0;
	}

	bool holding()
	{
		std::scoped_lock lock(g_lock);
		return !g_holders.empty();
	}

	// ---- blocked casting ----

	bool block_casting(const std::string& a_owner, bool a_block, const std::string& a_reason)
	{
		std::scoped_lock lock(g_lock);
		std::erase_if(g_blockers, [&](const auto& b) { return b.first == a_owner; });
		if (a_block) {
			g_blockers.emplace_back(a_owner, a_reason);
		}
		return true;
	}

	bool cast_blocked(std::string& a_reason)
	{
		std::scoped_lock lock(g_lock);
		if (g_blockers.empty()) {
			return false;
		}
		a_reason = g_blockers.back().second;
		return true;
	}

	void set_hold_seconds(float a_seconds)
	{
		std::scoped_lock lock(g_lock);
		g_holdSeconds = std::isfinite(a_seconds) ? std::clamp(a_seconds, 0.1f, 30.0f) : 1.0f;
	}

	std::int32_t park(std::shared_ptr<Context> a_context)
	{
		std::scoped_lock lock(g_lock);
		const auto       id = g_nextCast++;
		g_parked[id] = { std::move(a_context), std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<float>(g_holdSeconds)) };
		return id;
	}

	std::shared_ptr<Context> take(std::int32_t a_id)
	{
		std::scoped_lock lock(g_lock);
		const auto       it = g_parked.find(a_id);
		if (it == g_parked.end()) {
			return nullptr;
		}
		auto context = std::move(it->second.context);
		g_parked.erase(it);
		return context;
	}

	std::shared_ptr<Context> peek(std::int32_t a_id)
	{
		std::scoped_lock lock(g_lock);
		if (a_id == 0) {
			return g_lastCast;
		}
		const auto it = g_parked.find(a_id);
		return it == g_parked.end() ? nullptr : it->second.context;
	}

	std::vector<std::int32_t> overdue()
	{
		std::scoped_lock          lock(g_lock);
		std::vector<std::int32_t> out;
		const auto                now = std::chrono::steady_clock::now();
		for (const auto& [id, parked] : g_parked) {
			if (parked.until <= now) {
				out.push_back(id);
			}
		}
		return out;
	}

	// ---- commands ----

	std::string register_command(const std::string& a_id, const std::string& a_words)
	{
		const auto id = incant::lower(a_id);
		if (id.empty() || id.find_first_of(",|=") != std::string::npos) {
			return "the id must be a name without commas, bars or equals signs";
		}
		std::string phrase;
		if (auto why = clean_words(a_words, phrase); !why.empty()) {
			return why;
		}
		{
			std::scoped_lock lock(g_lock);
			for (const auto& [other, words] : g_commands) {
				if (other != id && words == phrase) {
					return std::format("\"{}\" is already the command \"{}\"", phrase, other);
				}
			}
			for (const auto& [other, mod] : g_modifiers) {
				if (mod.words == phrase) {
					return std::format("\"{}\" is already the modifier \"{}\"", phrase, other);
				}
			}
			g_commands[id] = phrase;
		}
		logs::info("api: command \"{}\" is \"{}\"", id, phrase);
		hearing::refresh_phrases();
		return {};
	}

	bool unregister_command(const std::string& a_id)
	{
		{
			std::scoped_lock lock(g_lock);
			if (!g_commands.erase(incant::lower(a_id))) {
				return false;
			}
		}
		hearing::refresh_phrases();
		return true;
	}

	std::vector<std::pair<std::string, std::string>> commands()
	{
		std::scoped_lock lock(g_lock);
		return { g_commands.begin(), g_commands.end() };
	}

	void command_heard(const std::string& a_id, const std::string& a_text, float a_confidence)
	{
		logs::info("api: command \"{}\" heard", a_id);
		Context context;
		context.event = Event::kCommand;
		context.put_text("id", a_id);
		context.put_text("heard", a_text);
		context.put_float("confidence", a_confidence);
		run_hooks(Event::kCommand, context);
		// Papyrus: strArg the command's id, numArg the recogniser's confidence
		send_event("VoiceCasting_Command", a_id, a_confidence, nullptr);
	}

	// ---- add-ons' settings pages ----

	bool add_menu_page(const std::string& a_owner, const std::string& a_title, Hook a_hook, void* a_user)
	{
		std::scoped_lock lock(g_lock);
		if (!a_hook || a_title.empty() || std::ranges::any_of(g_menuPages, [&](const MenuPage& p) { return p.owner == a_owner && p.title == a_title; })) {
			return false;
		}
		g_menuPages.push_back({ a_owner, a_title, a_hook, a_user });
		logs::info("api: {} added the settings page \"{}\"", a_owner, a_title);
		return true;
	}

	bool remove_menu_page(const std::string& a_owner, const std::string& a_title)
	{
		std::scoped_lock lock(g_lock);
		g_menuBuilt = -1;
		return std::erase_if(g_menuPages, [&](const MenuPage& p) { return p.owner == a_owner && p.title == a_title; }) > 0;
	}

	std::vector<std::string> menu_pages()
	{
		std::scoped_lock         lock(g_lock);
		std::vector<std::string> out;
		for (const auto& page : g_menuPages) {
			out.push_back(page.title);
		}
		return out;
	}

	std::vector<std::string> menu_owners()
	{
		std::scoped_lock         lock(g_lock);
		std::vector<std::string> out;
		for (const auto& page : g_menuPages) {
			out.push_back(page.owner);
		}
		return out;
	}

	std::vector<MenuOptionData> menu_build(std::int32_t a_page)
	{
		MenuPage page;
		{
			std::scoped_lock lock(g_lock);
			g_menuOptions.clear();
			g_menuBuilt = -1;
			if (a_page < 0 || a_page >= static_cast<std::int32_t>(g_menuPages.size())) {
				return {};
			}
			page = g_menuPages[a_page];
		}
		Context context;
		context.event = "menu";
		context.put_text("action", "build");
		context.put_text("page", page.title);
		g_menuBuilding = &context;
		page.hook(&context, page.user);
		g_menuBuilding = nullptr;
		std::scoped_lock lock(g_lock);
		g_menuBuilt = a_page;
		return g_menuOptions;
	}

	bool menu_option(Context* a_page, const MenuOptionData& a_option)
	{
		std::scoped_lock lock(g_lock);
		if (!a_page || a_page != g_menuBuilding || a_option.type.empty()) {
			return false;  // only while that page's hook is building it
		}
		g_menuOptions.push_back(a_option);
		return true;
	}

	std::string menu_change(std::int32_t a_page, std::int32_t a_option, const std::string& a_value)
	{
		MenuPage       page;
		MenuOptionData option;
		{
			std::scoped_lock lock(g_lock);
			if (a_page != g_menuBuilt || a_page < 0 || a_page >= static_cast<std::int32_t>(g_menuPages.size()) || a_option < 0 || a_option >= static_cast<std::int32_t>(g_menuOptions.size())) {
				return {};
			}
			page = g_menuPages[a_page];
			option = g_menuOptions[a_option];
		}
		Context context;
		context.event = "menu";
		context.put_text("action", option.type == "text" || option.type == "button" ? "select" : "change");
		context.put_text("page", page.title);
		context.put_text("option", option.id);
		context.put_text("value", a_value);
		context.put_text("message", "", true);
		page.hook(&context, page.user);
		return context.text("message");
	}

	bool show(const std::string& a_text, const std::string& a_where, float a_seconds)
	{
		if (a_text.empty()) {
			return false;
		}
		if (incant::lower(a_where) != "subtitle") {
			SKSE::GetTaskInterface()->AddTask([a_text] {
				// Debug.Notification's engine function (not in this CommonLibSSE-NG)
				using notify_t = void(const char* a_text, const char* a_sound, bool a_cancelIfQueued);
				static REL::Relocation<notify_t*> notify{ RELOCATION_ID(52050, 52933) };
				notify(a_text.c_str(), nullptr, false);
			});
			return true;
		}
		// the HUD's own subtitle line, shown and hidden by its Flash functions
		const auto invoke = [](const char* a_function, const std::string* a_argument) {
			auto* ui = RE::UI::GetSingleton();
			auto  hud = ui ? ui->GetMenu<RE::HUDMenu>() : nullptr;
			if (!hud || !hud->uiMovie) {
				return;
			}
			if (a_argument) {
				RE::GFxValue argument;
				argument.SetString(a_argument->c_str());
				hud->uiMovie->Invoke(a_function, nullptr, &argument, 1);
			} else {
				hud->uiMovie->Invoke(a_function, nullptr, nullptr, 0);
			}
		};
		const auto mine = ++g_subtitle;
		SKSE::GetTaskInterface()->AddTask([a_text, invoke] { invoke("_root.HUDMovieBaseInstance.ShowSubtitle", &a_text); });
		const auto seconds = std::isfinite(a_seconds) && a_seconds > 0.0f ? (std::min)(a_seconds, 60.0f) : 3.0f;
		std::thread([mine, seconds, invoke] {
			std::this_thread::sleep_for(std::chrono::duration<float>(seconds));
			if (g_subtitle == mine) {  // no newer one took the line
				SKSE::GetTaskInterface()->AddTask([invoke] { invoke("_root.HUDMovieBaseInstance.HideSubtitle", nullptr); });
			}
		}).detach();
		return true;
	}

	std::string query(const std::string& a_what, const std::string& a_argument)
	{
		const auto what = incant::lower(a_what);
		if (what == "version") {
			const auto v = SKSE::GetPluginVersion();
			return std::format("{}.{}.{}", v.major(), v.minor(), v.patch());
		}
		if (what == "events") {
			std::string out;
			for (const auto* e : kEvents) {
				out += (out.empty() ? "" : ",") + std::string(e);
			}
			return out;
		}
		if (what == "rules") {
			RE::SpellItem* spell = nullptr;
			if (const auto bar = a_argument.find("|0x"); bar != std::string::npos) {
				if (auto* data = RE::TESDataHandler::GetSingleton()) {
					spell = RE::TESForm::LookupByID<RE::SpellItem>(data->LookupFormID(static_cast<RE::FormID>(std::strtoul(a_argument.c_str() + bar + 3, nullptr, 16)), a_argument.substr(0, bar)));
				}
			}
			return incant::rules_text(spell);
		}
		std::scoped_lock lock(g_lock);
		std::string      out;
		if (what == "modifiers") {
			for (const auto& [id, mod] : g_modifiers) {
				out += std::format("{}{}={}", out.empty() ? "" : ";", id, mod.words);
			}
		} else if (what == "commands") {
			for (const auto& [id, words] : g_commands) {
				out += std::format("{}{}={}", out.empty() ? "" : ";", id, words);
			}
		} else if (what == "recitations") {
			for (const auto& [id, rec] : g_recitations) {
				out += std::format("{}{}={:.3f}", out.empty() ? "" : ",", id, fraction(rec));
			}
		}
		return out;
	}

	bool set_recitation_progress(const std::string& a_id, float a_fraction)
	{
		std::scoped_lock lock(g_lock);
		const auto       it = g_recitations.find(incant::lower(a_id));
		if (it == g_recitations.end() || !std::isfinite(a_fraction)) {
			return false;
		}
		auto&      rec = it->second;
		const auto count = static_cast<int>(std::lround(std::clamp(a_fraction, 0.0f, 1.0f) * static_cast<float>(rec.chunks.size())));
		rec.heard.clear();
		for (int i = 0; i < count; ++i) {
			rec.heard.insert(i);
		}
		rec.last = std::chrono::steady_clock::now();
		rec.quietSent = false;
		return true;
	}

	bool set_swap(RE::SpellItem* a_from, RE::SpellItem* a_to)
	{
		if (!a_from || (a_to && a_to->GetSpellType() != RE::MagicSystem::SpellType::kSpell)) {
			return false;
		}
		std::scoped_lock lock(g_lock);
		if (a_to && a_to != a_from) {
			g_swaps[a_from->GetFormID()] = a_to->GetFormID();
		} else {
			g_swaps.erase(a_from->GetFormID());
		}
		return true;
	}

	bool set_cost_multiplier(RE::SpellItem* a_spell, float a_multiplier)
	{
		if (!a_spell || a_multiplier < 0.0f) {
			return false;
		}
		std::scoped_lock lock(g_lock);
		if (a_multiplier == 1.0f) {
			g_cost.erase(a_spell->GetFormID());
		} else {
			g_cost[a_spell->GetFormID()] = a_multiplier;
		}
		return true;
	}

	bool set_experience_multiplier(RE::SpellItem* a_spell, float a_multiplier)
	{
		if (!a_spell || a_multiplier < 0.0f) {
			return false;
		}
		std::scoped_lock lock(g_lock);
		if (a_multiplier == 1.0f) {
			g_experience.erase(a_spell->GetFormID());
		} else {
			g_experience[a_spell->GetFormID()] = a_multiplier;
		}
		return true;
	}

	std::string display_key(const RE::SpellItem* a_spell)
	{
		const auto* file = a_spell ? a_spell->GetFile(0) : nullptr;
		if (!file) {
			return {};
		}
		const auto local = a_spell->GetFormID() & (file->IsLight() ? 0xFFF : 0xFFFFFF);
		return incant::spell_key(std::string(file->GetFilename()), local);
	}

	void send_event(const char* a_name, const std::string& a_str, float a_num, RE::SpellItem* a_spell)
	{
		SKSE::ModCallbackEvent event{ a_name, a_str.c_str(), a_num, a_spell };
		SKSE::GetModCallbackEventSource()->SendEvent(&event);
	}
}

// the second way to get the interface (include/VoiceCastingAPI.h): GetProcAddress
extern "C" __declspec(dllexport) VoiceCastingAPI::IVoiceCasting* VoiceCasting_GetAPI(std::uint32_t a_version)
{
	return api::interface_for(a_version);
}

// Metamagic for spells a plugin casts on a spell's behalf (0.11.6; VoiceCastingApi.ShapedLike in C++):
// a_other shaped like a_cast was (stronger / longer / wider), or a_other itself after a plain cast.
// Found with GetProcAddress, so a caller needs no header and works without Voice Casting installed.
extern "C" __declspec(dllexport) RE::SpellItem* VoiceCasting_ShapedLike(RE::SpellItem* a_cast, RE::SpellItem* a_other)
{
	return hearing::shaped_like(a_cast, a_other);
}
