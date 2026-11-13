#include "describe.h"

#include "incant.h"
#include "table.h"

namespace describe
{
	namespace
	{
		using Visit_t = std::int32_t (*)(void*, RE::Effect*);

		Visit_t           g_visit = nullptr;      // GetMagicItemDescriptionFunctor
		Visit_t           g_visitMenu = nullptr;  // the magic menu's own copy of it
		std::atomic<bool> g_enabled = true;
		bool              g_hooked = false;

		// The visitor is handed one effect at a time, not the spell, so each effect is mapped back to its
		// spell once the forms are loaded. Effects are owned by their spell and never move.
		std::unordered_map<const RE::Effect*, const RE::SpellItem*> g_owner;

		// The line goes on the spell's last effect that has text, so it ends up under everything else.
		bool is_last_with_text(const RE::SpellItem* a_spell, const RE::Effect* a_effect)
		{
			const RE::Effect* last = nullptr;
			for (const auto* effect : a_spell->effects) {
				if (effect && effect->baseEffect) {
					const char* text = effect->baseEffect->magicItemDescription.c_str();
					if (text && *text) {
						last = effect;
					}
				}
			}
			return last == a_effect;
		}

		// For the length of one call the effect's description gets the incantation line appended, then is
		// put back. This chains with other mods that hook the same visitor the same way (Spell Leveling):
		// each saves what it found, adds its line, and restores what it saved, so every line shows.
		std::int32_t visit_common(void* a_self, RE::Effect* a_effect, Visit_t a_original)
		{
			RE::EffectSetting* base = nullptr;
			RE::BSFixedString  saved;

			if (g_enabled && a_effect && a_effect->baseEffect) {
				const auto it = g_owner.find(a_effect);
				if (it != g_owner.end() && is_last_with_text(it->second, a_effect)) {
					auto code = table::display(it->second);
					if (code.empty()) {
						// a spell no tome teaches (a quest or mod grant): give it its incantation now, so
						// the card shows it the first time it is seen
						code = incant::code_for(const_cast<RE::SpellItem*>(it->second));
					}
					if (!code.empty()) {
						base = a_effect->baseEffect;
						saved = base->magicItemDescription;
						// no [ ] around it: the magic menu strips anything in square brackets
						const auto combined = std::format("{}\nIncantation: {}", saved.c_str(), table::shown(code));
						base->magicItemDescription = RE::BSFixedString(combined.c_str());
					}
				}
			}

			const auto result = a_original(a_self, a_effect);

			if (base) {
				base->magicItemDescription = saved;
			}
			return result;
		}

		std::int32_t visit_effect(void* a_self, RE::Effect* a_effect)
		{
			return visit_common(a_self, a_effect, g_visit);
		}

		std::int32_t visit_effect_menu(void* a_self, RE::Effect* a_effect)
		{
			return visit_common(a_self, a_effect, g_visitMenu);
		}
	}

	void on_data_loaded()
	{
		auto* data = RE::TESDataHandler::GetSingleton();
		if (!data) {
			return;
		}
		for (const auto* spell : data->GetFormArray<RE::SpellItem>()) {
			if (!spell) {
				continue;
			}
			for (const auto* effect : spell->effects) {
				if (effect) {
					g_owner.emplace(effect, spell);
				}
			}
		}
		logs::info("describe: mapped {} spell effects", g_owner.size());
	}

	void install()
	{
		if (REL::Module::IsVR()) {
			logs::warn("describe: not on VR (different addresses)");
			return;
		}
		REL::Relocation<std::uintptr_t> visitor{ RE::VTABLE_GetMagicItemDescriptionFunctor[0] };
		g_visit = reinterpret_cast<Visit_t>(visitor.write_vfunc(1, visit_effect));
		REL::Relocation<std::uintptr_t> menuVisitor{ RE::VTABLE___GetMagicItemDescriptionFunctor[0] };
		g_visitMenu = reinterpret_cast<Visit_t>(menuVisitor.write_vfunc(1, visit_effect_menu));
		g_hooked = true;
		logs::info("describe: description visitors hooked");
	}

	void set_enabled(bool a_enabled)
	{
		g_enabled = a_enabled;
	}

	bool hooked()
	{
		return g_hooked;
	}
}
