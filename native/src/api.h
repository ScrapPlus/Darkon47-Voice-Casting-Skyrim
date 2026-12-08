#pragma once

// Voice Casting's API (0.9.0): hooks for SKSE plugins (include/VoiceCastingAPI.h), the same powers
// for Papyrus where Papyrus can use them (VoiceCastingApi.psc), and the state both share:
// deregistered spells, incantation overrides, spell swaps, cost and XP multipliers.

#include "../include/VoiceCastingAPI.h"

#include "incant_core.h"

#include <functional>
#include <memory>

// What a hook is handed (opaque in the public header): an event's values by name. Forms are kept
// by id, so one parked for a Papyrus mod (a held cast) can't dangle.
struct VoiceCastingAPI::Context
{
	enum class Type
	{
		kFloat,
		kInt,
		kString,
		kForm,
	};
	struct Entry
	{
		Type        type = Type::kFloat;
		double      number = 0.0;
		std::string text;
		RE::FormID  form = 0;
		bool        writable = false;
	};

	std::string                              event;
	std::map<std::string, Entry, std::less<>> values;
	std::chrono::steady_clock::time_point    at{};  // when what led to it was heard (listen.cpp)

	void put_float(const std::string& a_name, double a_value, bool a_writable = false) { values[a_name] = { Type::kFloat, a_value, {}, 0, a_writable }; }
	void put_int(const std::string& a_name, std::int64_t a_value, bool a_writable = false) { values[a_name] = { Type::kInt, static_cast<double>(a_value), {}, 0, a_writable }; }
	void put_text(const std::string& a_name, const std::string& a_value, bool a_writable = false) { values[a_name] = { Type::kString, 0.0, a_value, 0, a_writable }; }
	void put_form(const std::string& a_name, const RE::TESForm* a_value, bool a_writable = false)
	{
		values[a_name] = { Type::kForm, 0.0, {}, a_value ? a_value->GetFormID() : 0, a_writable };
	}

	const Entry* find(std::string_view a_name) const
	{
		const auto it = values.find(a_name);
		return it == values.end() ? nullptr : &it->second;
	}
	double number(std::string_view a_name, double a_fallback = 0.0) const
	{
		const auto* e = find(a_name);
		if (!e) {
			return a_fallback;
		}
		return e->type == Type::kString ? std::strtod(e->text.c_str(), nullptr) : e->number;
	}
	bool flag(std::string_view a_name) const { return number(a_name) != 0.0; }
	std::string text(std::string_view a_name) const
	{
		const auto* e = find(a_name);
		if (!e) {
			return {};
		}
		switch (e->type) {
		case Type::kString: return e->text;
		case Type::kInt: return std::to_string(static_cast<std::int64_t>(e->number));
		case Type::kFloat: return std::format("{:g}", e->number);
		default: return e->form ? std::format("0x{:08X}", e->form) : std::string{};
		}
	}
	RE::TESForm* form(std::string_view a_name) const
	{
		const auto* e = find(a_name);
		return e && e->type == Type::kForm && e->form ? RE::TESForm::LookupByID(e->form) : nullptr;
	}
	template <class T>
	T* form_as(std::string_view a_name) const
	{
		auto* f = form(a_name);
		return f ? f->As<T>() : nullptr;
	}
	// nothing can be changed any more (a finished cast)
	void freeze()
	{
		for (auto& [name, entry] : values) {
			entry.writable = false;
		}
	}
};

namespace api
{
	using Context = VoiceCastingAPI::Context;

	// ---- hooks ----
	bool has_hooks(const char* a_event);
	// runs the event's hooks over the context, by priority; a_stopOn: a value that ends the run
	// once a hook sets it (a cancelled cast isn't offered to later hooks)
	void run_hooks(const char* a_event, Context& a_context, const char* a_stopOn = nullptr);

	// a context's values, as the interface and Papyrus reach them (locked; "x." names are created)
	bool get_float(Context* a_context, const char* a_name, float* a_out);
	bool set_float(Context* a_context, const char* a_name, float a_value);
	bool get_int(Context* a_context, const char* a_name, std::int32_t* a_out);
	bool set_int(Context* a_context, const char* a_name, std::int32_t a_value);
	bool get_string(Context* a_context, const char* a_name, std::string& a_out);
	bool set_string(Context* a_context, const char* a_name, const char* a_value);
	bool get_form(Context* a_context, const char* a_name, RE::TESForm** a_out);
	bool set_form(Context* a_context, const char* a_name, RE::TESForm* a_value);

	// ---- held casts (Papyrus's pre-cast) ----
	// While any owner holds casts, each one is parked after the C++ hooks, announced to Papyrus
	// (VoiceCasting_PreCast, numArg its id) and continues when released or after the hold time.
	bool hold_casts(const std::string& a_owner, bool a_hold);
	bool holding();

	// ---- blocked casting (0.14.0) ----
	// While any owner blocks (a gag, a defeat, ...), the voice casts nothing and says why; Cast()
	// from a mod still works. a_reason: what the player is told ("" keeps a plain one).
	bool block_casting(const std::string& a_owner, bool a_block, const std::string& a_reason);
	// whether casting is blocked; a_reason: the newest blocker's reason
	bool cast_blocked(std::string& a_reason);
	void set_hold_seconds(float a_seconds);
	std::int32_t park(std::shared_ptr<Context> a_context);
	std::shared_ptr<Context> take(std::int32_t a_id);  // removes it; null when gone
	std::shared_ptr<Context> peek(std::int32_t a_id);  // 0: the last finished cast
	std::vector<std::int32_t> overdue();               // parked past the hold time

	// ---- commands ----
	std::string register_command(const std::string& a_id, const std::string& a_words);
	bool unregister_command(const std::string& a_id);
	std::vector<std::pair<std::string, std::string>> commands();  // id -> words
	void command_heard(const std::string& a_id, const std::string& a_text, float a_confidence);  // main thread

	// ---- add-ons' settings pages in Voice Casting's MCM (the Add-ons page, VC_MCM) ----
	struct MenuOptionData
	{
		std::string type, id, label, value, extra, help;
	};
	bool add_menu_page(const std::string& a_owner, const std::string& a_title, VoiceCastingAPI::Hook a_hook, void* a_user);
	bool remove_menu_page(const std::string& a_owner, const std::string& a_title);
	std::vector<std::string> menu_pages();                   // titles
	std::vector<std::string> menu_owners();                  // 0.15.0: who added each page, in the same order
	std::vector<MenuOptionData> menu_build(std::int32_t a_page);  // runs the page's hook ("build")
	// the player changed or clicked option a_option of the page as last built; returns a message to show
	std::string menu_change(std::int32_t a_page, std::int32_t a_option, const std::string& a_value);
	bool menu_option(Context* a_page, const MenuOptionData& a_option);

	// text on screen: "notification" or "subtitle" (for a_seconds); any thread
	bool show(const std::string& a_text, const std::string& a_where, float a_seconds);

	// "version", "events", "rules", ...: the interface's Query
	std::string query(const std::string& a_what, const std::string& a_argument);

	// ---- for main.cpp ----
	void load_player_deregistrations();  // kDataLoaded, before the first incantation build
	void send_interface();               // kPostPostLoad: the interface to every listener

	// ---- registration state ----
	// a key is the table's lowercase "plugin.esp|0x012fcd"
	bool is_registered(const std::string& a_key);
	bool is_registered(const RE::SpellItem* a_spell);
	bool deregister(RE::SpellItem* a_spell, const std::string& a_owner);
	bool reregister(RE::SpellItem* a_spell, const std::string& a_owner);
	// who holds a spell's deregistration ("player", a mod's name), comma separated; "" = registered
	std::string deregistered_by(const RE::SpellItem* a_spell);
	// A spell whose generated incantation the player switched off (the Grimoire): it keeps its name
	// and the player's own phrases, but its incantation is not listened for, shown or looked up.
	// Kept with the deregistrations (all characters).
	// a shout or power ("shout:Skyrim.esm|0x013e07", "power:...") the player switched off on the
	// Shouts and Powers page; kept with the Grimoire's choices (all characters)
	bool player_off(const std::string& a_key);
	bool set_player_off(const std::string& a_key, bool a_off);
	// 0.12.0: chosen shouts and powers. With "only chosen" on for a group ("powers" or "shouts"), only
	// the chosen ones of it answer the voice (the player's bound phrases for the rest included). Keys
	// as for player_off (a shout without "#n"); kept with the deregistrations (all characters).
	bool chosen(const std::string& a_key);
	bool set_chosen(const std::string& a_key, bool a_chosen);
	bool chosen_only(const std::string& a_group);
	bool set_chosen_only(const std::string& a_group, bool a_on);
	// whether a shout or power key ("power:...", "shout:...#2") is held back by "only chosen"
	bool held_back(const std::string& a_key);
	bool incantation_off(const std::string& a_key);
	bool incantation_off(const RE::SpellItem* a_spell);
	bool set_incantation_off(RE::SpellItem* a_spell, bool a_off);
	// 0.11.1: a spell not cast by saying its name (its incantation and the player's phrases still
	// cast it); kept with the deregistrations (all characters)
	bool name_off(const std::string& a_key);
	bool name_off(const RE::SpellItem* a_spell);
	bool set_name_off(RE::SpellItem* a_spell, bool a_off);
	// bumps on every change to registration or incantations, so Papyrus knows to reread its lists
	std::int32_t epoch();
	void bump_epoch();

	// ---- incantation overrides (Papyrus SetIncantation; registration hooks) ----
	// what incant::publish lays over the generated codes: lowercase key -> code
	std::unordered_map<std::string, std::string> overrides();

	// Called by incant for each spell with an incantation, at a build (a_fresh: the hooks' earlier
	// overrides and deregistrations are dropped first) or when one spell gets a code on sight.
	// a_check validates an override ("" = fine, else why not). Returns the override to use, or "".
	struct RegistrationInput
	{
		RE::SpellItem*           spell;
		std::string              key;   // lowercase
		std::string              code;  // proposed, "ka dibi"
		const incant::SpellInfo* info;
		std::string              root;
		std::string              meaning;
		int                      mode;
	};
	void begin_registration();  // before a full build's hook pass
	std::string run_registration_hooks(const RegistrationInput& a_in, const std::function<std::string(const std::string&)>& a_check);

	// Papyrus SetIncantation: "" clears; returns "" or why it was refused
	std::string set_incantation(RE::SpellItem* a_spell, const std::string& a_code);

	// ---- casting ----
	// Papyrus's standing settings (swaps, multipliers, modifier and recitation effects), then the
	// "precast" hooks: anything about the cast may be changed
	void pre_cast(Context& a_cast);
	// the "postcast" hooks and Papyrus's event; the context becomes "the last cast"
	void post_cast(std::shared_ptr<Context> a_cast);

	bool set_swap(RE::SpellItem* a_from, RE::SpellItem* a_to);  // a_to null clears
	bool set_cost_multiplier(RE::SpellItem* a_spell, float a_multiplier);
	bool set_experience_multiplier(RE::SpellItem* a_spell, float a_multiplier);

	// ---- modifier words ----
	// "" when registered, else why not. The multipliers are Papyrus's way to give the words an
	// effect without a hook (1 = none); C++ hooks read PreCast::modifiers instead.
	struct ModifierEffect
	{
		float magnitude = 1.0f;
		float duration = 1.0f;
		float cost = 1.0f;
	};
	std::string register_modifier(const std::string& a_id, const std::string& a_words, ModifierEffect a_effect = {});
	bool unregister_modifier(const std::string& a_id);
	// id -> words, for the recogniser
	std::vector<std::pair<std::string, std::string>> modifiers();
	// 0.14.0: a modifier's cost multiplier as Papyrus registered it (1 when none, or a C++ one)
	float modifier_cost(const std::string& a_id);

	// ---- recitations ----
	// A passage the player reads aloud in cast mode, in any order and with pauses. What happens to
	// an unfinished reading is the mod's choice: these are the tools it gets.
	struct RecitationRules
	{
		float quietSeconds = 30.0f;    // the quiet event after this long with nothing read (0: none)
		bool  forgetWhenQuiet = false;  // and forget the reading then
		bool  chargeCasts = true;       // the next cast of its spell carries the charge, and spends it
	};
	// a_atFull: Papyrus's multipliers when all of it was read, that much of the way from 1 for less
	std::string register_recitation(const std::string& a_id, const std::string& a_text, RE::SpellItem* a_spell, const RecitationRules& a_rules, ModifierEffect a_atFull = {});
	bool unregister_recitation(const std::string& a_id);
	bool pause_recitation(const std::string& a_id, bool a_paused);  // paused: not listened for, kept as it is
	float recitation_idle(const std::string& a_id);                 // seconds since a chunk was heard, -1 if none
	// a chunk of a recitation heard in the last few seconds: casts wait for the phrase's end
	bool reading_now();
	// modifier words said by themselves are kept this long for the next cast (0: not at all); the
	// longest any owner asked for (SetModifierHold)
	bool set_modifier_hold(const std::string& a_owner, float a_seconds);
	float modifier_hold();
	// a mod's own wish that casts wait for the phrase's end
	bool set_wait(const std::string& a_owner, bool a_wait);
	bool wait_requested();
	// recitations that have just gone quiet (each stretch of silence once), for the event
	struct QuietRecitation
	{
		std::string   id;
		RE::FormID    spell;
		float         progress;
		std::uint32_t heard;
		std::uint32_t total;
		bool          forgotten;
	};
	std::vector<QuietRecitation> poll_quiet();
	void announce_quiet(const QuietRecitation& a_quiet);  // main thread: hooks and the Papyrus event
	bool reset_recitation(const std::string& a_id);
	bool unread_chunk(const std::string& a_id, int a_chunk);  // 0.17.0: its rune broke
	bool set_recitation_progress(const std::string& a_id, float a_fraction);
	float recitation_progress(const std::string& a_id);  // 0..1, -1 when there is no such recitation
	// for the recogniser: id -> chunks
	std::vector<std::pair<std::string, std::vector<std::string>>> recitations();
	// 0.12.2: the same with the chunks heard so far (indices), for the prediction overlay
	struct RecitationView
	{
		std::string              id;
		std::vector<std::string> chunks;
		std::vector<int>         heard;
	};
	std::vector<RecitationView> recitation_views();
	// the recogniser heard these chunks; returns a line for the "show what it heard" message
	std::string recited(const std::string& a_id, const std::vector<int>& a_chunks);
	// "id=0.850,other=0.200": the charges a cast of a_spell would carry now
	std::string recitation_charges(const RE::SpellItem* a_spell);
	// a cast of a_spell went off: its charges are spent
	void spend_recitations(const RE::SpellItem* a_spell);

	// "Skyrim.esm|0x012FCD" for a spell (the case its plugin is written in), "" when it has no file
	std::string display_key(const RE::SpellItem* a_spell);

	// a Papyrus event with the spell as its sender
	void send_event(const char* a_name, const std::string& a_str, float a_num, RE::SpellItem* a_spell);
}
