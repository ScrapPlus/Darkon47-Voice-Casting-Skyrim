#include "papyrus.h"

#include "api.h"
#include "describe.h"
#include "incant.h"
#include "listen.h"
#include "page.h"
#include "mirror.h"
#include "runes.h"
#include "table.h"
#include "train.h"

namespace papyrus
{
	namespace
	{
		constexpr auto kScript = "VoiceCastingNative"sv;

		RE::BSFixedString GetVersion(RE::StaticFunctionTag*)
		{
			return SKSE::GetPluginVersion().string();
		}

		bool LoadTable(RE::StaticFunctionTag*, RE::BSFixedString a_path)
		{
			return table::load(a_path.c_str());
		}

		std::int32_t TableSize(RE::StaticFunctionTag*)
		{
			return static_cast<std::int32_t>(table::size());
		}

		void SetDescriptionLine(RE::StaticFunctionTag*, bool a_enabled)
		{
			describe::set_enabled(a_enabled);
		}

		bool IsDescriptionHooked(RE::StaticFunctionTag*)
		{
			return describe::hooked();
		}

		std::vector<std::string> to_strings(const std::vector<RE::BSFixedString>& a_in)
		{
			std::vector<std::string> out;
			out.reserve(a_in.size());
			for (const auto& s : a_in) {
				out.emplace_back(s.c_str());
			}
			return out;
		}

		// the phrases the built-in recogniser listens for: per known spell its key, incantation and name
		// ("" leaves that one out)
		void SetVocabulary(RE::StaticFunctionTag*, std::vector<RE::BSFixedString> a_keys, std::vector<RE::BSFixedString> a_codes, std::vector<RE::BSFixedString> a_names)
		{
			hearing::set_vocabulary(to_strings(a_keys), to_strings(a_codes), to_strings(a_names));
		}

		void SetListening(RE::StaticFunctionTag*, bool a_listening)
		{
			hearing::set_listening(a_listening);
		}

		// fire: 0 when the phrase is finished, 1 as soon as it is complete, 2 as soon as it is unambiguous
		void SetRecognizerOptions(RE::StaticFunctionTag*, std::int32_t a_fire, float a_minConfidence, float a_tolerance)
		{
			hearing::set_options(a_fire, a_minConfidence, a_tolerance);
		}

		void CastKey(RE::StaticFunctionTag*, RE::BSFixedString a_key, RE::BSFixedString a_text)
		{
			hearing::cast_key(a_key.c_str(), a_text.c_str());
		}

		void StopChannel(RE::StaticFunctionTag*)
		{
			hearing::stop_channel();
		}

		bool IsChanneling(RE::StaticFunctionTag*)
		{
			return hearing::is_channeling();
		}

		void SetBindings(RE::StaticFunctionTag*, std::vector<RE::BSFixedString> a_keys, std::vector<RE::BSFixedString> a_phrases)
		{
			hearing::set_bindings(to_strings(a_keys), to_strings(a_phrases));
		}

		void CapturePhrase(RE::StaticFunctionTag*, std::int32_t a_mode)
		{
			hearing::capture(a_mode);
		}

		// the incantation table (incant.h): build for a length mode, a spell's code, a status text
		std::int32_t BuildTable(RE::StaticFunctionTag*, std::int32_t a_mode, bool a_reset)
		{
			return incant::build(a_mode, a_reset).total;
		}

		RE::BSFixedString CodeOf(RE::StaticFunctionTag*, RE::SpellItem* a_spell)
		{
			return incant::code_for(a_spell);
		}

		// spelling: 0 plain, 1 IPA (MCM iSpelling:Incantations); ShownCode writes a code in it
		void SetSpelling(RE::StaticFunctionTag*, std::int32_t a_spelling)
		{
			table::set_spelling(a_spelling);
		}

		RE::BSFixedString ShownCode(RE::StaticFunctionTag*, RE::BSFixedString a_code)
		{
			return table::shown(a_code.c_str());
		}

		void SetCommandConfidence(RE::StaticFunctionTag*, float a_confidence)
		{
			hearing::set_command_confidence(a_confidence);
		}

		// 0.10.0: the MCM's settings kept in MCM Helper's file (hearing::set_setting names them)
		void SetOption(RE::StaticFunctionTag*, RE::BSFixedString a_name, float a_value)
		{
			hearing::set_setting(a_name.c_str(), a_value);
		}

		RE::BSFixedString RecognizerStatus(RE::StaticFunctionTag*)
		{
			return hearing::status();
		}

		// the player's shouts and powers: "key|name|kind|phrase; phrase"
		std::vector<RE::BSFixedString> ShoutsAndPowers(RE::StaticFunctionTag*)
		{
			std::vector<RE::BSFixedString> out;
			for (const auto& line : hearing::extra_lines()) {
				out.emplace_back(line);
			}
			return out;
		}

		// a spell keeps its name and the player's phrases, but its generated incantation is not listened for
		bool SetIncantationOff(RE::StaticFunctionTag*, RE::SpellItem* a_spell, bool a_off)
		{
			return api::set_incantation_off(a_spell, a_off);
		}

		bool IsIncantationOff(RE::StaticFunctionTag*, RE::SpellItem* a_spell)
		{
			return api::incantation_off(a_spell);
		}

		// ---- 0.11.3: voice training (train.cpp) ----
		RE::BSFixedString TrainStart(RE::StaticFunctionTag*, RE::BSFixedString a_mode, std::int32_t a_reps, bool a_adapt)
		{
			return training::start(a_mode.c_str() ? a_mode.c_str() : "all", a_reps, a_adapt, false);
		}
		void TrainNext(RE::StaticFunctionTag*) { training::next(); }
		void TrainAgain(RE::StaticFunctionTag*) { training::again(); }
		void TrainStop(RE::StaticFunctionTag*) { training::stop(); }
		bool IsTraining(RE::StaticFunctionTag*) { return training::active(); }
		RE::BSFixedString TrainStatus(RE::StaticFunctionTag*) { return training::status(); }
		std::vector<RE::BSFixedString> TrainResults(RE::StaticFunctionTag*)
		{
			std::vector<RE::BSFixedString> out;
			for (const auto& line : training::results()) {
				out.emplace_back(line);
			}
			return out;
		}
		void BindTrial(RE::StaticFunctionTag*, RE::BSFixedString a_feedback)
		{
			training::bind_trial(a_feedback.c_str() ? a_feedback.c_str() : "");
		}

		// 0.11.1: a spell not cast by its name
		bool SetNameOff(RE::StaticFunctionTag*, RE::SpellItem* a_spell, bool a_off)
		{
			return api::set_name_off(a_spell, a_off);
		}

		bool IsNameOff(RE::StaticFunctionTag*, RE::SpellItem* a_spell)
		{
			return api::name_off(a_spell);
		}

		// one shout or power ("shout:Skyrim.esm|0x013E07") not listened for, its bound phrases included
		bool SetVoiceOff(RE::StaticFunctionTag*, RE::BSFixedString a_key, bool a_off)
		{
			return api::set_player_off(a_key.c_str(), a_off);
		}

		// ---- the MCM's Add-ons page: pages other plugins registered (api::add_menu_page) ----
		std::vector<api::MenuOptionData> g_menu;  // the page as last built (script thread, menu open)

		std::vector<RE::BSFixedString> MenuPages(RE::StaticFunctionTag*)
		{
			std::vector<RE::BSFixedString> out;
			for (const auto& title : api::menu_pages()) {
				out.emplace_back(title);
			}
			return out;
		}

		std::int32_t MenuBuild(RE::StaticFunctionTag*, std::int32_t a_page)
		{
			g_menu = api::menu_build(a_page);
			return static_cast<std::int32_t>(g_menu.size());
		}

		// one field of every option of the built page: "type", "label", "value", "extra", "help"
		std::vector<RE::BSFixedString> MenuColumn(RE::StaticFunctionTag*, RE::BSFixedString a_field)
		{
			const std::string              field = a_field.c_str() ? a_field.c_str() : "";
			std::vector<RE::BSFixedString> out;
			for (const auto& o : g_menu) {
				out.emplace_back(field == "type" ? o.type : field == "label" ? o.label : field == "value" ? o.value : field == "extra" ? o.extra : field == "help" ? o.help : o.id);
			}
			return out;
		}

		RE::BSFixedString MenuChange(RE::StaticFunctionTag*, std::int32_t a_page, std::int32_t a_option, RE::BSFixedString a_value)
		{
			return api::menu_change(a_page, a_option, a_value.c_str() ? a_value.c_str() : "");
		}

		bool Show(RE::StaticFunctionTag*, RE::BSFixedString a_text, RE::BSFixedString a_where, float a_seconds)
		{
			return api::show(a_text.c_str() ? a_text.c_str() : "", a_where.c_str() ? a_where.c_str() : "", a_seconds);
		}

		// ---- for Voice Casting's own scripts: registration state ----
		std::int32_t RegistrationEpoch(RE::StaticFunctionTag*)
		{
			return api::epoch();
		}

		RE::BSFixedString DeregisteredBy(RE::StaticFunctionTag*, RE::SpellItem* a_spell)
		{
			return api::deregistered_by(a_spell);
		}

		// Bind mode's check: the spell whose incantation a phrase sounds like, as "key|name" (name ""
		// when its plugin isn't loaded), or "" when none does. Every incantation counts, not only
		// the player's spells': with incantations heard as syllables, a bound chant shaped like an
		// unlearned spell's would take that spell's words.
		RE::BSFixedString IncantationClash(RE::StaticFunctionTag*, RE::BSFixedString a_phrase)
		{
			const auto key = incant::sound_owner(a_phrase.c_str() ? a_phrase.c_str() : "");
			if (key.empty()) {
				return std::string{};
			}
			std::string name;
			const auto  bar = key.find("|0x");
			if (auto* data = RE::TESDataHandler::GetSingleton(); data && bar != std::string::npos) {
				const auto local = static_cast<RE::FormID>(std::strtoul(key.c_str() + bar + 3, nullptr, 16));
				for (auto* file : data->files) {
					if (file && _stricmp(file->GetFilename().data(), key.substr(0, bar).c_str()) == 0) {
						if (auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(data->LookupFormID(local, file->GetFilename()))) {
							name = spell->GetName() ? spell->GetName() : "";
						}
						break;
					}
				}
			}
			return key + "|" + name;
		}

		// ---- VoiceCastingApi.psc: the API for other mods' scripts ----
		constexpr auto kApiScript = "VoiceCastingApi"sv;

		std::int32_t GetApiVersion(RE::StaticFunctionTag*)
		{
			return static_cast<std::int32_t>(VoiceCastingAPI::kVersion);
		}

		std::string owner_of(const RE::BSFixedString& a_owner)
		{
			const std::string owner = a_owner.c_str() ? a_owner.c_str() : "";
			return owner.empty() ? "unnamed mod" : owner;
		}

		bool Deregister(RE::StaticFunctionTag*, RE::SpellItem* a_spell, RE::BSFixedString a_owner)
		{
			return api::deregister(a_spell, owner_of(a_owner));
		}

		bool Reregister(RE::StaticFunctionTag*, RE::SpellItem* a_spell, RE::BSFixedString a_owner)
		{
			return api::reregister(a_spell, owner_of(a_owner));
		}

		bool IsRegistered(RE::StaticFunctionTag*, RE::SpellItem* a_spell)
		{
			return api::is_registered(a_spell);
		}

		RE::BSFixedString GetIncantation(RE::StaticFunctionTag*, RE::SpellItem* a_spell)
		{
			return a_spell ? incant::lower(table::display(a_spell)) : std::string{};
		}

		RE::BSFixedString GetIncantationRules(RE::StaticFunctionTag*, RE::SpellItem* a_spell)
		{
			return incant::rules_text(a_spell);
		}

		RE::BSFixedString SetIncantation(RE::StaticFunctionTag*, RE::SpellItem* a_spell, RE::BSFixedString a_incantation)
		{
			return api::set_incantation(a_spell, a_incantation.c_str() ? a_incantation.c_str() : "");
		}

		bool SwapSpell(RE::StaticFunctionTag*, RE::SpellItem* a_from, RE::SpellItem* a_to)
		{
			return api::set_swap(a_from, a_to);
		}

		bool SetCostMultiplier(RE::StaticFunctionTag*, RE::SpellItem* a_spell, float a_multiplier)
		{
			return api::set_cost_multiplier(a_spell, a_multiplier);
		}

		bool SetExperienceMultiplier(RE::StaticFunctionTag*, RE::SpellItem* a_spell, float a_multiplier)
		{
			return api::set_experience_multiplier(a_spell, a_multiplier);
		}

		RE::BSFixedString RegisterModifier(RE::StaticFunctionTag*, RE::BSFixedString a_id, RE::BSFixedString a_words, float a_magnitude, float a_duration, float a_cost)
		{
			const api::ModifierEffect effect{ (std::max)(a_magnitude, 0.0f), (std::max)(a_duration, 0.0f), (std::max)(a_cost, 0.0f) };
			return api::register_modifier(a_id.c_str() ? a_id.c_str() : "", a_words.c_str() ? a_words.c_str() : "", effect);
		}

		bool UnregisterModifier(RE::StaticFunctionTag*, RE::BSFixedString a_id)
		{
			return api::unregister_modifier(a_id.c_str() ? a_id.c_str() : "");
		}

		std::string text_of(const RE::BSFixedString& a_text)
		{
			return a_text.c_str() ? a_text.c_str() : "";
		}

		RE::BSFixedString RegisterRecitation(RE::StaticFunctionTag*, RE::BSFixedString a_id, RE::BSFixedString a_text, RE::SpellItem* a_spell, float a_quiet, bool a_forget, bool a_charge,
			float a_magnitude, float a_duration, float a_cost)
		{
			const api::ModifierEffect atFull{ (std::max)(a_magnitude, 0.0f), (std::max)(a_duration, 0.0f), (std::max)(a_cost, 0.0f) };
			return api::register_recitation(text_of(a_id), text_of(a_text), a_spell, { a_quiet, a_forget, a_charge }, atFull);
		}

		// a passage too long for one Papyrus string: read from a text file, a path from the game folder
		RE::BSFixedString RegisterRecitationFile(RE::StaticFunctionTag*, RE::BSFixedString a_id, RE::BSFixedString a_path, RE::SpellItem* a_spell, float a_quiet, bool a_forget,
			bool a_charge, float a_magnitude, float a_duration, float a_cost)
		{
			std::ifstream in(text_of(a_path), std::ios::binary);
			if (!in) {
				return std::format("cannot open {}", text_of(a_path));
			}
			const std::string         text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			const api::ModifierEffect atFull{ (std::max)(a_magnitude, 0.0f), (std::max)(a_duration, 0.0f), (std::max)(a_cost, 0.0f) };
			return api::register_recitation(text_of(a_id), text, a_spell, { a_quiet, a_forget, a_charge }, atFull);
		}

		bool UnregisterRecitation(RE::StaticFunctionTag*, RE::BSFixedString a_id) { return api::unregister_recitation(text_of(a_id)); }
		bool ResetRecitation(RE::StaticFunctionTag*, RE::BSFixedString a_id) { return api::reset_recitation(text_of(a_id)); }
		float GetRecitationProgress(RE::StaticFunctionTag*, RE::BSFixedString a_id) { return api::recitation_progress(text_of(a_id)); }
		bool PauseRecitation(RE::StaticFunctionTag*, RE::BSFixedString a_id) { return api::pause_recitation(text_of(a_id), true); }
		bool ResumeRecitation(RE::StaticFunctionTag*, RE::BSFixedString a_id) { return api::pause_recitation(text_of(a_id), false); }
		float GetRecitationIdleSeconds(RE::StaticFunctionTag*, RE::BSFixedString a_id) { return api::recitation_idle(text_of(a_id)); }
		bool SetWaitForPhraseEnd(RE::StaticFunctionTag*, RE::BSFixedString a_owner, bool a_wait) { return api::set_wait(owner_of(a_owner), a_wait); }
		bool SetRecitationProgress(RE::StaticFunctionTag*, RE::BSFixedString a_id, float a_fraction) { return api::set_recitation_progress(text_of(a_id), a_fraction); }

		RE::BSFixedString RegisterCommand(RE::StaticFunctionTag*, RE::BSFixedString a_id, RE::BSFixedString a_words) { return api::register_command(text_of(a_id), text_of(a_words)); }
		bool UnregisterCommand(RE::StaticFunctionTag*, RE::BSFixedString a_id) { return api::unregister_command(text_of(a_id)); }
		bool IsListening(RE::StaticFunctionTag*) { return hearing::is_listening(); }
		bool StopBurst(RE::StaticFunctionTag*)
		{
			if (!hearing::is_channeling()) {
				return false;
			}
			hearing::stop_channel();
			return true;
		}
		RE::BSFixedString Query(RE::StaticFunctionTag*, RE::BSFixedString a_what, RE::BSFixedString a_argument)
		{
			// "has": is this later-added Papyrus function in this DLL? (older DLLs answer "" to it)
			if (text_of(a_what) == "has") {
				const auto name = text_of(a_argument);
				return name == "ShapedLike" || name == "ShapedCopy" || name == "SetModifierHold" || name == "RegisterMishap" || name == "UnregisterMishap" ||
				               name == "SetMishapSeverity" || name == "GetMishapFloat" || name == "GetMishapString" || name == "BlockCasting" ||
				               name == "SetMishapDescription" || name == "AddMcmHelperPage" ?
				           "1" :
				           "";
			}
			return api::query(text_of(a_what), text_of(a_argument));
		}

		// ---- shaped copies, for scripts that cast a second spell on a voice-cast spell's behalf
		RE::SpellItem* ShapedLike(RE::StaticFunctionTag*, RE::SpellItem* a_cast, RE::SpellItem* a_other) { return hearing::shaped_like(a_cast, a_other); }
		bool SetModifierHold(RE::StaticFunctionTag*, RE::BSFixedString a_owner, float a_seconds) { return api::set_modifier_hold(owner_of(a_owner), a_seconds); }
		// 0.13.0: spell-rune mishaps of a Papyrus mod's own, announced as "VoiceCasting_Mishap"
		RE::BSFixedString RegisterMishap(RE::StaticFunctionTag*, RE::BSFixedString a_id, RE::BSFixedString a_name, float a_weight)
		{
			return runes::register_mishap(text_of(a_id), text_of(a_name), a_weight, nullptr, nullptr);
		}
		bool UnregisterMishap(RE::StaticFunctionTag*, RE::BSFixedString a_id) { return runes::unregister_mishap(text_of(a_id)); }
		// 0.14.0: mishap severity, the last mishap's values, blocked casting
		bool SetMishapSeverity(RE::StaticFunctionTag*, RE::BSFixedString a_id, float a_min, float a_max) { return runes::set_mishap_severity(text_of(a_id), a_min, a_max); }
		float GetMishapFloat(RE::StaticFunctionTag*, RE::BSFixedString a_name) { return static_cast<float>(runes::last_mishap_number(text_of(a_name))); }
		RE::BSFixedString GetMishapString(RE::StaticFunctionTag*, RE::BSFixedString a_name) { return runes::last_mishap_text(text_of(a_name)); }
		bool BlockCasting(RE::StaticFunctionTag*, RE::BSFixedString a_owner, bool a_block, RE::BSFixedString a_reason)
		{
			return api::block_casting(owner_of(a_owner), a_block, text_of(a_reason));
		}
		// 0.15.0: mishap descriptions; an MCM Helper mod's settings on the Add-ons page
		bool SetMishapDescription(RE::StaticFunctionTag*, RE::BSFixedString a_id, RE::BSFixedString a_text) { return runes::set_mishap_description(text_of(a_id), text_of(a_text)); }
		bool AddMcmHelperPage(RE::StaticFunctionTag*, RE::BSFixedString a_owner, RE::BSFixedString a_title, RE::BSFixedString a_mod)
		{
			return mirror::add(owner_of(a_owner), text_of(a_title), text_of(a_mod));
		}
		RE::SpellItem* ShapedCopy(RE::StaticFunctionTag*, RE::SpellItem* a_spell, float a_magnitude, float a_duration, float a_area)
		{
			return hearing::shaped_copy(a_spell, a_magnitude, a_duration, a_area);
		}

		// ---- held casts: Papyrus's pre-cast. A cast's values by name; cast 0 is the last finished one.
		bool HoldCasts(RE::StaticFunctionTag*, RE::BSFixedString a_owner, bool a_hold) { return api::hold_casts(owner_of(a_owner), a_hold); }
		void SetCastHoldSeconds(RE::StaticFunctionTag*, float a_seconds) { api::set_hold_seconds(a_seconds); }
		bool ReleaseCast(RE::StaticFunctionTag*, std::int32_t a_id)
		{
			if (a_id <= 0 || !api::peek(a_id)) {
				return false;
			}
			hearing::release_cast(a_id);
			return true;
		}
		float GetCastFloat(RE::StaticFunctionTag*, std::int32_t a_id, RE::BSFixedString a_name)
		{
			float      out = 0.0f;
			const auto context = api::peek(a_id);
			return context && api::get_float(context.get(), a_name.c_str(), &out) ? out : 0.0f;
		}
		bool SetCastFloat(RE::StaticFunctionTag*, std::int32_t a_id, RE::BSFixedString a_name, float a_value)
		{
			const auto context = a_id > 0 ? api::peek(a_id) : nullptr;
			return context && api::set_float(context.get(), a_name.c_str(), a_value);
		}
		std::int32_t GetCastInt(RE::StaticFunctionTag*, std::int32_t a_id, RE::BSFixedString a_name)
		{
			std::int32_t out = 0;
			const auto   context = api::peek(a_id);
			return context && api::get_int(context.get(), a_name.c_str(), &out) ? out : 0;
		}
		bool SetCastInt(RE::StaticFunctionTag*, std::int32_t a_id, RE::BSFixedString a_name, std::int32_t a_value)
		{
			const auto context = a_id > 0 ? api::peek(a_id) : nullptr;
			return context && api::set_int(context.get(), a_name.c_str(), a_value);
		}
		RE::BSFixedString GetCastString(RE::StaticFunctionTag*, std::int32_t a_id, RE::BSFixedString a_name)
		{
			std::string out;
			const auto  context = api::peek(a_id);
			if (context) {
				api::get_string(context.get(), a_name.c_str(), out);
			}
			return out;
		}
		bool SetCastString(RE::StaticFunctionTag*, std::int32_t a_id, RE::BSFixedString a_name, RE::BSFixedString a_value)
		{
			const auto context = a_id > 0 ? api::peek(a_id) : nullptr;
			return context && api::set_string(context.get(), a_name.c_str(), a_value.c_str());
		}
		RE::TESForm* GetCastForm(RE::StaticFunctionTag*, std::int32_t a_id, RE::BSFixedString a_name)
		{
			RE::TESForm* out = nullptr;
			const auto   context = api::peek(a_id);
			return context && api::get_form(context.get(), a_name.c_str(), &out) ? out : nullptr;
		}
		bool SetCastForm(RE::StaticFunctionTag*, std::int32_t a_id, RE::BSFixedString a_name, RE::TESForm* a_value)
		{
			const auto context = a_id > 0 ? api::peek(a_id) : nullptr;
			return context && api::set_form(context.get(), a_name.c_str(), a_value);
		}

		// a voice cast of a_spell by the player, through every hook; the result arrives as
		// VoiceCasting_PostCast
		bool Cast(RE::StaticFunctionTag*, RE::SpellItem* a_spell, RE::BSFixedString a_said)
		{
			const auto key = api::display_key(a_spell);
			if (key.empty()) {
				return false;
			}
			hearing::cast_key(key, a_said.c_str() && *a_said.c_str() ? a_said.c_str() : (a_spell->GetName() ? a_spell->GetName() : ""));
			return true;
		}

		RE::BSFixedString TableStatus(RE::StaticFunctionTag*)
		{
			return incant::status();
		}

		std::int32_t SpellSignature(RE::StaticFunctionTag*)
		{
			return static_cast<std::int32_t>(hearing::spell_signature());
		}

		// ---- 0.11.0: the Magelight / Prisma UI page (page.cpp, VC_Page.psc) ----
		void PageEvent(RE::StaticFunctionTag*, RE::BSFixedString a_kind, RE::BSFixedString a_text)
		{
			page::event(a_kind.c_str() ? a_kind.c_str() : "", a_text.c_str() ? a_text.c_str() : "");
		}

		void PageList(RE::StaticFunctionTag*, RE::BSFixedString a_kind, std::vector<RE::BSFixedString> a_lines)
		{
			std::vector<std::string> lines;
			lines.reserve(a_lines.size());
			for (const auto& l : a_lines) {
				lines.emplace_back(l.c_str() ? l.c_str() : "");
			}
			page::list(a_kind.c_str() ? a_kind.c_str() : "", lines);
		}

		std::vector<RE::BSFixedString> PageArgs(RE::StaticFunctionTag*, std::int32_t a_request)
		{
			std::vector<RE::BSFixedString> out;
			for (const auto& a : page::args(a_request)) {
				out.emplace_back(a);
			}
			return out;
		}

		void OpenPage(RE::StaticFunctionTag*) { page::open(); }
		void ClosePage(RE::StaticFunctionTag*) { page::close(); }
		bool IsPageOpen(RE::StaticFunctionTag*) { return page::is_open(); }
	}

	bool register_functions(RE::BSScript::IVirtualMachine* a_vm)
	{
		a_vm->RegisterFunction("PageEvent", kScript, PageEvent);
		a_vm->RegisterFunction("PageList", kScript, PageList);
		a_vm->RegisterFunction("PageArgs", kScript, PageArgs);
		a_vm->RegisterFunction("OpenPage", kScript, OpenPage);
		a_vm->RegisterFunction("ClosePage", kScript, ClosePage);
		a_vm->RegisterFunction("IsPageOpen", kScript, IsPageOpen);
		a_vm->RegisterFunction("GetVersion", kScript, GetVersion);
		a_vm->RegisterFunction("LoadTable", kScript, LoadTable);
		a_vm->RegisterFunction("TableSize", kScript, TableSize);
		a_vm->RegisterFunction("SetDescriptionLine", kScript, SetDescriptionLine);
		a_vm->RegisterFunction("IsDescriptionHooked", kScript, IsDescriptionHooked);
		a_vm->RegisterFunction("SetVocabulary", kScript, SetVocabulary);
		a_vm->RegisterFunction("SetListening", kScript, SetListening);
		a_vm->RegisterFunction("SetRecognizerOptions", kScript, SetRecognizerOptions);
		a_vm->RegisterFunction("CastKey", kScript, CastKey);
		a_vm->RegisterFunction("StopChannel", kScript, StopChannel);
		a_vm->RegisterFunction("IsChanneling", kScript, IsChanneling);
		a_vm->RegisterFunction("SpellSignature", kScript, SpellSignature);
		a_vm->RegisterFunction("BuildTable", kScript, BuildTable);
		a_vm->RegisterFunction("CodeOf", kScript, CodeOf);
		a_vm->RegisterFunction("TableStatus", kScript, TableStatus);
		a_vm->RegisterFunction("SetSpelling", kScript, SetSpelling);
		a_vm->RegisterFunction("SetCommandConfidence", kScript, SetCommandConfidence);
		a_vm->RegisterFunction("MenuPages", kScript, MenuPages);
		a_vm->RegisterFunction("MenuBuild", kScript, MenuBuild);
		a_vm->RegisterFunction("MenuColumn", kScript, MenuColumn);
		a_vm->RegisterFunction("MenuChange", kScript, MenuChange);
		a_vm->RegisterFunction("Show", "VoiceCastingApi"sv, Show);
		a_vm->RegisterFunction("RegistrationEpoch", kScript, RegistrationEpoch);
		a_vm->RegisterFunction("DeregisteredBy", kScript, DeregisteredBy);
		a_vm->RegisterFunction("IncantationClash", kScript, IncantationClash);
		a_vm->RegisterFunction("SetOption", kScript, SetOption);
		a_vm->RegisterFunction("RecognizerStatus", kScript, RecognizerStatus);
		a_vm->RegisterFunction("ShoutsAndPowers", kScript, ShoutsAndPowers);
		a_vm->RegisterFunction("SetIncantationOff", kScript, SetIncantationOff);
		a_vm->RegisterFunction("SetVoiceOff", kScript, SetVoiceOff);
		a_vm->RegisterFunction("IsIncantationOff", kScript, IsIncantationOff);
		a_vm->RegisterFunction("SetNameOff", kScript, SetNameOff);
		a_vm->RegisterFunction("IsNameOff", kScript, IsNameOff);
		a_vm->RegisterFunction("TrainStart", kScript, TrainStart);
		a_vm->RegisterFunction("TrainNext", kScript, TrainNext);
		a_vm->RegisterFunction("TrainAgain", kScript, TrainAgain);
		a_vm->RegisterFunction("TrainStop", kScript, TrainStop);
		a_vm->RegisterFunction("IsTraining", kScript, IsTraining);
		a_vm->RegisterFunction("TrainStatus", kScript, TrainStatus);
		a_vm->RegisterFunction("TrainResults", kScript, TrainResults);
		a_vm->RegisterFunction("BindTrial", kScript, BindTrial);
		a_vm->RegisterFunction("SetModifierHold", kApiScript, SetModifierHold);
		a_vm->RegisterFunction("RegisterMishap", kApiScript, RegisterMishap);
		a_vm->RegisterFunction("UnregisterMishap", kApiScript, UnregisterMishap);
		a_vm->RegisterFunction("SetMishapSeverity", kApiScript, SetMishapSeverity);
		a_vm->RegisterFunction("GetMishapFloat", kApiScript, GetMishapFloat);
		a_vm->RegisterFunction("GetMishapString", kApiScript, GetMishapString);
		a_vm->RegisterFunction("BlockCasting", kApiScript, BlockCasting);
		a_vm->RegisterFunction("SetMishapDescription", kApiScript, SetMishapDescription);
		a_vm->RegisterFunction("AddMcmHelperPage", kApiScript, AddMcmHelperPage);

		a_vm->RegisterFunction("GetApiVersion", kApiScript, GetApiVersion);
		a_vm->RegisterFunction("Deregister", kApiScript, Deregister);
		a_vm->RegisterFunction("Reregister", kApiScript, Reregister);
		a_vm->RegisterFunction("IsRegistered", kApiScript, IsRegistered);
		a_vm->RegisterFunction("GetIncantation", kApiScript, GetIncantation);
		a_vm->RegisterFunction("GetIncantationRules", kApiScript, GetIncantationRules);
		a_vm->RegisterFunction("SetIncantation", kApiScript, SetIncantation);
		a_vm->RegisterFunction("SwapSpell", kApiScript, SwapSpell);
		a_vm->RegisterFunction("SetCostMultiplier", kApiScript, SetCostMultiplier);
		a_vm->RegisterFunction("SetExperienceMultiplier", kApiScript, SetExperienceMultiplier);
		a_vm->RegisterFunction("Cast", kApiScript, Cast);
		a_vm->RegisterFunction("RegisterModifier", kApiScript, RegisterModifier);
		a_vm->RegisterFunction("UnregisterModifier", kApiScript, UnregisterModifier);
		a_vm->RegisterFunction("RegisterRecitation", kApiScript, RegisterRecitation);
		a_vm->RegisterFunction("RegisterRecitationFile", kApiScript, RegisterRecitationFile);
		a_vm->RegisterFunction("UnregisterRecitation", kApiScript, UnregisterRecitation);
		a_vm->RegisterFunction("ResetRecitation", kApiScript, ResetRecitation);
		a_vm->RegisterFunction("GetRecitationProgress", kApiScript, GetRecitationProgress);
		a_vm->RegisterFunction("PauseRecitation", kApiScript, PauseRecitation);
		a_vm->RegisterFunction("ResumeRecitation", kApiScript, ResumeRecitation);
		a_vm->RegisterFunction("GetRecitationIdleSeconds", kApiScript, GetRecitationIdleSeconds);
		a_vm->RegisterFunction("SetWaitForPhraseEnd", kApiScript, SetWaitForPhraseEnd);
		a_vm->RegisterFunction("SetRecitationProgress", kApiScript, SetRecitationProgress);
		a_vm->RegisterFunction("RegisterCommand", kApiScript, RegisterCommand);
		a_vm->RegisterFunction("UnregisterCommand", kApiScript, UnregisterCommand);
		a_vm->RegisterFunction("IsListening", kApiScript, IsListening);
		a_vm->RegisterFunction("StopBurst", kApiScript, StopBurst);
		a_vm->RegisterFunction("Query", kApiScript, Query);
		a_vm->RegisterFunction("HoldCasts", kApiScript, HoldCasts);
		a_vm->RegisterFunction("SetCastHoldSeconds", kApiScript, SetCastHoldSeconds);
		a_vm->RegisterFunction("ShapedLike", kApiScript, ShapedLike);
		a_vm->RegisterFunction("ShapedCopy", kApiScript, ShapedCopy);
		a_vm->RegisterFunction("ReleaseCast", kApiScript, ReleaseCast);
		a_vm->RegisterFunction("GetCastFloat", kApiScript, GetCastFloat);
		a_vm->RegisterFunction("SetCastFloat", kApiScript, SetCastFloat);
		a_vm->RegisterFunction("GetCastInt", kApiScript, GetCastInt);
		a_vm->RegisterFunction("SetCastInt", kApiScript, SetCastInt);
		a_vm->RegisterFunction("GetCastString", kApiScript, GetCastString);
		a_vm->RegisterFunction("SetCastString", kApiScript, SetCastString);
		a_vm->RegisterFunction("GetCastForm", kApiScript, GetCastForm);
		a_vm->RegisterFunction("SetCastForm", kApiScript, SetCastForm);
		a_vm->RegisterFunction("ShownCode", kScript, ShownCode);
		a_vm->RegisterFunction("SetBindings", kScript, SetBindings);
		a_vm->RegisterFunction("CapturePhrase", kScript, CapturePhrase);
		return true;
	}
}
