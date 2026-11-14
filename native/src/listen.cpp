#include "listen.h"

#include "api.h"
#include "incant.h"
#include "recog.h"
#include "table.h"

namespace hearing
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		std::atomic<bool>  g_listening = false;
		std::atomic<float> g_minConfidence = 0.6f;
		std::atomic<float> g_commandConfidence = 0.8f;  // MCM "Command certainty": what a mod's command phrase needs

		std::mutex                                  g_lock;
		std::unordered_map<std::string, RE::FormID> g_spellOf;  // key -> spell, for the known spells

		std::mutex     g_optionsLock;
		recog::Options g_options;  // as Papyrus last set them (refresh_options adds the modifiers)

		void send(const char* a_event, const std::string& a_str, float a_num)
		{
			SKSE::ModCallbackEvent event{ a_event, a_str.c_str(), a_num, nullptr };
			SKSE::GetModCallbackEventSource()->SendEvent(&event);
		}

		// "Plugin.esp|0x000D62" -> the loaded form id
		RE::FormID resolve(const std::string& a_key)
		{
			const auto bar = a_key.find("|0x");
			if (bar == std::string::npos) {
				return 0;
			}
			const auto local = static_cast<RE::FormID>(std::strtoul(a_key.c_str() + bar + 3, nullptr, 16));
			auto*      data = RE::TESDataHandler::GetSingleton();
			return data ? data->LookupFormID(local, a_key.substr(0, bar)) : 0;
		}

		// VoiceCasting.esp's settings globals (VC_Cast.GetFloat in Papyrus)
		float setting(RE::FormID a_local, float a_default)
		{
			auto* data = RE::TESDataHandler::GetSingleton();
			auto* global = data ? data->LookupForm<RE::TESGlobal>(a_local, "VoiceCasting.esp") : nullptr;
			return global ? global->value : a_default;
		}

		// VC_Cast.ResolveTarget: self spells land on the player; others take a living actor under the
		// crosshair, else fly along the player's facing (none)
		RE::TESObjectREFR* resolve_target(RE::PlayerCharacter* a_player, RE::MagicSystem::Delivery a_delivery)
		{
			if (a_delivery == RE::MagicSystem::Delivery::kSelf) {
				return a_player;
			}
			auto* pick = RE::CrosshairPickData::GetSingleton();
			if (!pick) {
				return nullptr;
			}
			const auto ref = pick->GetActiveTarget().get();
			auto*      actor = ref ? ref->As<RE::Actor>() : nullptr;
			if (actor && actor != a_player && !actor->IsDead()) {
				return actor;
			}
			return nullptr;
		}

		// the spell's cost before the caster's perks (Spell.GetMagickaCost): its override, else the
		// sum of its effects' own costs
		float base_cost(const RE::SpellItem* a_spell)
		{
			if (a_spell->data.flags.any(RE::SpellItem::SpellFlag::kCostOverride)) {
				return static_cast<float>(a_spell->data.costOverride);
			}
			float sum = 0.0f;
			for (const auto* effect : a_spell->effects) {
				if (effect) {
					sum += effect->cost;
				}
			}
			return sum;
		}

		// The game's spell-cast event (TESSpellCastEvent, Papyrus OnSpellCast). Whether CastSpellImmediate
		// sends one for the instant caster is not known for sure, so a sink watches during each voice
		// cast and Voice Casting sends it only when the game did not: mods see it exactly once.
		RE::FormID g_castExpected = 0;  // main thread only
		bool       g_castSeen = false;

		class SpellCastWatch : public RE::BSTEventSink<RE::TESSpellCastEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESSpellCastEvent* a_event, RE::BSTEventSource<RE::TESSpellCastEvent>*) override
			{
				if (a_event && g_castExpected && a_event->spell == g_castExpected && a_event->object && a_event->object.get() == RE::PlayerCharacter::GetSingleton()) {
					g_castSeen = true;
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		void watch_casts()
		{
			static SpellCastWatch sink;
			if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
				events->AddEventSink<RE::TESSpellCastEvent>(&sink);
			}
		}

		void announce_cast(RE::PlayerCharacter* a_player, RE::SpellItem* a_spell)
		{
			static bool logged = false;
			if (!logged) {
				logged = true;
				logs::info("spell cast event: {}", g_castSeen ? "the game sends it for voice casts" : "the game does not send it for voice casts; Voice Casting sends it");
			}
			if (g_castSeen) {
				return;
			}
			if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
				RE::TESSpellCastEvent event{ RE::NiPointer<RE::TESObjectREFR>(a_player), a_spell->GetFormID() };
				events->SendEvent(&event);
			}
		}

		// how one voice cast is charged, rewarded and empowered: the pre-cast hooks' multipliers (api)
		struct Terms
		{
			float cost = 1.0f;
			float experience = 1.0f;
			float magnitude = 1.0f;  // the cast's effectiveness
			float duration = 1.0f;   // applied to each effect as it lands (DurationWatch)
			float area = 1.0f;       // each effect's area: a copy of the spell is cast (widened)
			float range = 1.0f;      // its projectiles' range, changed for the length of the cast
			float costOverride = -1.0f;  // magicka for the cast (per second for a burst) whatever the spell costs; -1: none
			RE::ObjectRefHandle target;  // a hook's choice of target; empty: the crosshair's, as usual
		};

		// Duration multipliers: a voice cast with one is remembered for a few seconds, and each of its
		// effects that lands on someone in that time has its duration scaled. Effectiveness can't do
		// this (it scales magnitude); the effect's own duration is only known once it lands, and a
		// projectile may take a while. A hand cast of the same spell in those seconds would be
		// stretched too: rare, and short.
		struct Stretch
		{
			RE::FormID        spell;
			float             duration;
			Clock::time_point until;
		};
		std::mutex           g_stretchLock;
		std::vector<Stretch> g_stretches;

		class DurationWatch : public RE::BSTEventSink<RE::TESActiveEffectApplyRemoveEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESActiveEffectApplyRemoveEvent* a_event, RE::BSTEventSource<RE::TESActiveEffectApplyRemoveEvent>*) override
			{
				auto* player = RE::PlayerCharacter::GetSingleton();
				if (!a_event || !a_event->isApplied || !a_event->caster || a_event->caster.get() != player || !a_event->target) {
					return RE::BSEventNotifyControl::kContinue;
				}
				std::vector<Stretch> live;
				{
					std::scoped_lock lock(g_stretchLock);
					const auto       now = Clock::now();
					std::erase_if(g_stretches, [&](const Stretch& s) { return s.until < now; });
					live = g_stretches;
				}
				if (live.empty()) {
					return RE::BSEventNotifyControl::kContinue;
				}
				auto* target = a_event->target->As<RE::Actor>();
				auto* magic = target ? target->AsMagicTarget() : nullptr;
				auto* list = magic ? magic->GetActiveEffectList() : nullptr;
				if (!list) {
					return RE::BSEventNotifyControl::kContinue;
				}
				for (auto* effect : *list) {
					if (!effect || effect->usUniqueID != a_event->activeEffectUniqueID || !effect->spell) {
						continue;
					}
					for (const auto& s : live) {
						if (effect->spell->GetFormID() == s.spell && effect->duration > 0.0f) {
							effect->duration *= s.duration;
							break;
						}
					}
					break;
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		void watch_durations()
		{
			static DurationWatch sink;
			if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
				events->AddEventSink<RE::TESActiveEffectApplyRemoveEvent>(&sink);
			}
		}

		void stretch(RE::SpellItem* a_spell, float a_duration)
		{
			if (a_duration == 1.0f || !a_spell) {
				return;
			}
			std::scoped_lock lock(g_stretchLock);
			std::erase_if(g_stretches, [&](const Stretch& s) { return s.spell == a_spell->GetFormID(); });
			g_stretches.push_back({ a_spell->GetFormID(), a_duration, Clock::now() + 8s });
		}

		// A shaped cast (stronger, longer, wider) is a copy of the spell with those numbers changed on
		// its effects. Nothing else is sure to work: the "effectiveness" CastSpellImmediate takes
		// changed no damage in game (0.9.4: a x3.38 cast hit like a plain one), and area is read from
		// the spell when the effect lands, which for a projectile is after the cast.
		// A copy is made once per spell and set of numbers and kept for the session. Everything that
		// says which spell was cast (the magicka cost, the skill XP, the spell-cast event, the API's
		// hooks) still names the original. The copy shares the original's magic effects, so perks and
		// resistances treat it alike; it is a form of its own only to things that test for the exact
		// spell. A copy is a runtime form, and one still in flight or in effect when the game is
		// saved is not in the save.
		// The copies, and each copy's numbers by its form id (for shaped_like). Casts are made on the
		// main thread, but other mods' scripts ask from Papyrus threads (ShapedLike), hence the lock.
		std::mutex                                                             g_shapeLock;
		std::map<std::pair<RE::FormID, std::array<int, 3>>, RE::SpellItem*> g_copies;
		std::map<RE::FormID, std::array<int, 3>>                             g_shapes;

		RE::SpellItem* shaped(RE::SpellItem* a_spell, float a_magnitude, float a_duration, float a_area)
		{
			// multipliers are kept to steps (finer near 1) so near-equal casts share a copy
			const auto step = [](float a_value) {
				const float size = a_value < 3.0f ? 0.05f : a_value < 10.0f ? 0.25f : a_value < 100.0f ? 1.0f : 10.0f;
				return static_cast<int>(std::lround(std::round(a_value / size) * size * 100.0f));  // hundredths
			};
			const std::array<int, 3> steps{ step(a_magnitude), step(a_duration), step(a_area) };
			if (steps == std::array<int, 3>{ 100, 100, 100 }) {
				return a_spell;
			}
			std::scoped_lock lock(g_shapeLock);
			auto&            copies = g_copies;
			const auto       key = std::make_pair(a_spell->GetFormID(), steps);
			if (const auto it = copies.find(key); it != copies.end()) {
				return it->second;
			}
			const float magnitude = static_cast<float>(steps[0]) / 100.0f;
			const float duration = static_cast<float>(steps[1]) / 100.0f;
			const float area = static_cast<float>(steps[2]) / 100.0f;
			// would anything in it change? (a spell with no magnitudes can't be made stronger)
			const bool any = std::ranges::any_of(a_spell->effects, [&](const RE::Effect* e) {
				return e && ((magnitude != 1.0f && e->effectItem.magnitude > 0.0f) || (duration != 1.0f && e->effectItem.duration > 0) || (area != 1.0f && e->effectItem.area > 0));
			});
			if (!any) {
				copies.emplace(key, a_spell);
				logs::info("shape: nothing in {} takes magnitude x{:.2f}, duration x{:.2f}, area x{:.2f}; cast as it is", a_spell->GetName(), magnitude, duration, area);
				return a_spell;
			}
			if (copies.size() >= 5000) {
				logs::warn("shape: 5000 shaped copies exist already; {} is cast as it is", a_spell->GetName());
				return a_spell;
			}
			auto* factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::SpellItem>();
			auto* copy = factory ? factory->Create() : nullptr;
			if (!copy) {
				logs::warn("shape: the game would not make a copy of {}", a_spell->GetName());
				return a_spell;
			}
			copy->fullName = a_spell->fullName;
			copy->data = a_spell->data;
			copy->avEffectSetting = a_spell->avEffectSetting;
			copy->hostileCount = a_spell->hostileCount;
			copy->preloadCount = a_spell->preloadCount;
			copy->SetEquipSlot(a_spell->GetEquipSlot());
			const auto keywords = a_spell->GetKeywords();
			copy->AddKeywords(std::vector<RE::BGSKeyword*>(keywords.begin(), keywords.end()));
			std::string was, now;
			for (const auto* effect : a_spell->effects) {
				if (!effect) {
					continue;
				}
				auto* twin = new RE::Effect();
				twin->effectItem = effect->effectItem;
				twin->baseEffect = effect->baseEffect;
				twin->cost = effect->cost;
				twin->conditions.head = effect->conditions.head;  // shared; neither spell is ever freed
				twin->effectItem.magnitude = effect->effectItem.magnitude * magnitude;
				twin->effectItem.duration = static_cast<std::uint32_t>(std::lround(static_cast<float>(effect->effectItem.duration) * duration));
				twin->effectItem.area = static_cast<std::uint32_t>(std::lround(static_cast<float>(effect->effectItem.area) * area));
				was += std::format("{}{:g}/{}s/{}", was.empty() ? "" : ", ", effect->effectItem.magnitude, effect->effectItem.duration, effect->effectItem.area);
				now += std::format("{}{:g}/{}s/{}", now.empty() ? "" : ", ", twin->effectItem.magnitude, twin->effectItem.duration, twin->effectItem.area);
				copy->effects.push_back(twin);
			}
			copies.emplace(key, copy);
			g_shapes[copy->GetFormID()] = steps;
			logs::info("shape: copy {:08X} of {} ({:08X}), magnitude x{:.2f}, duration x{:.2f}, area x{:.2f}; effects (magnitude/duration/area) {} -> {}", copy->GetFormID(), a_spell->GetName(),
				a_spell->GetFormID(), magnitude, duration, area, was, now);
			return copy;
		}

		// VC_Cast.CastAsPlayer for a fire-and-forget spell: real magicka cost, skill XP, the player as
		// the source. Returns "" or why it failed. a_cast false only charges the cost and gives the XP
		// (each further second of a concentration burst). a_spent gets the magicka charged.
		std::string cast_as_player(RE::PlayerCharacter* a_player, RE::SpellItem* a_spell, float a_scale = 1.0f, bool a_cast = true, Terms a_terms = {}, float* a_spent = nullptr)
		{
			auto* effect = a_spell->GetCostliestEffectItem();
			auto* base = effect ? effect->baseEffect : nullptr;
			if (!base) {
				return "no effect";
			}
			auto*       values = a_player->AsActorValueOwner();
			const float cost = (a_terms.costOverride >= 0.0f ? a_terms.costOverride : a_spell->CalculateMagickaCost(a_player) * setting(0x806, 1.0f) * a_terms.cost) * a_scale;
			if (a_spent) {
				*a_spent = 0.0f;
			}
			if (values->GetActorValue(RE::ActorValue::kMagicka) < cost) {
				return "not enough magicka";
			}
			if (a_cast) {
				const auto delivery = base->data.delivery;
				const auto chosen = a_terms.target.get();  // a hook's target, if it still exists
				auto*      target = chosen ? chosen.get() : resolve_target(a_player, delivery);
				if (!target && (delivery == RE::MagicSystem::Delivery::kTouch || delivery == RE::MagicSystem::Delivery::kTargetActor)) {
					return "no target";
				}
				auto* caster = a_player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
				if (!caster) {
					return "cannot cast";
				}
				g_castSeen = false;
				g_castExpected = a_spell->GetFormID();
				// a shaped cast (stronger, longer, wider) is a copy of the spell; the cost, the XP and the
				// event below stay the original's
				auto* cast = shaped(a_spell, a_terms.magnitude, a_terms.duration, a_terms.area);
				// Range belongs to the projectile, which takes it from its base form as it is launched,
				// during this call: the base's range is changed for the call's length. (If the game
				// read it later than the launch, this would do nothing; not yet seen in game.)
				std::vector<std::pair<RE::BGSProjectile*, float>> ranges;
				if (a_terms.range != 1.0f) {
					for (const auto* item : cast->effects) {
						auto* projectile = item && item->baseEffect ? item->baseEffect->data.projectileBase : nullptr;
						if (projectile && std::ranges::none_of(ranges, [&](const auto& r) { return r.first == projectile; })) {
							ranges.emplace_back(projectile, projectile->data.range);
							projectile->data.range *= a_terms.range;
						}
					}
				}
				caster->CastSpellImmediate(cast, false, target, 1.0f, false, 0.0f, a_player);
				for (const auto& [projectile, range] : ranges) {
					projectile->data.range = range;
				}
				g_castExpected = 0;
				// the cast proper (not a burst's free renewal) is a spell cast for every mod that listens
				// for one (Papyrus OnSpellCast: custom skill frameworks, ...); send it unless the game did
				if (a_scale > 0.0f) {
					announce_cast(a_player, a_spell);
				}
			}
			if (cost > 0.0f) {
				values->DamageActorValue(RE::ActorValue::kMagicka, cost);
				if (a_spent) {
					*a_spent = cost;
				}
			}

			// Skill XP through the game's own "skill used" call, as a hand cast gives it: the points are
			// the spell's base cost x the effect's skill usage multiplier (vanilla magic), and UseSkill
			// applies the skill's XP rate and learning bonuses (standing stones, "skills improve faster"
			// effects) before adding them. AddSkillExperience, used before 0.8.3, added raw XP.
			const auto skill = base->GetMagickSkill();
			if (skill != RE::ActorValue::kNone) {
				float usage = base->data.skillUsageMult;
				if (usage <= 0.0f) {
					usage = 1.0f;
				}
				const float points = base_cost(a_spell) * usage * setting(0x807, 1.0f) * a_terms.experience * a_scale;
				if (points > 0.0f) {
					a_player->UseSkill(skill, points, a_spell);
				}
			}
			return {};
		}

		// Concentration spells are a burst. Cast like this (or with Papyrus' Spell.Cast) a concentration
		// spell never ends on its own: the instant caster keeps its stream going, and 0.6.2's Papyrus
		// channel recast it every half second, piling streams up until the game froze. So a burst is a
		// single cast that the instant caster is told to end after VC_ChannelSeconds of unpaused game
		// (sooner on a stop word or empty magicka), charged the per-second cost at the start of each
		// second. Nothing is ever recast while one runs.
		struct Burst
		{
			RE::FormID        spell = 0;
			float             length = 0.0f;   // seconds
			float             elapsed = 0.0f;  // unpaused seconds since the cast
			int               paid = 0;        // seconds charged so far
			float             recastAt = 0.0f; // when the cast is renewed
			int               casts = 0;
			Terms             terms;           // the pre-cast hooks' multipliers, for every second
			Clock::time_point lastTick{};
		};
		Burst             g_burst;  // main thread only
		std::atomic<bool> g_bursting = false;

		void end_instant_cast(RE::PlayerCharacter* a_player)
		{
			if (auto* caster = a_player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
				caster->InterruptCast(false);
			}
		}

		void stop_channel(const char* a_why)
		{
			if (!g_burst.spell) {
				return;
			}
			const auto ran = g_burst.elapsed;
			const auto casts = g_burst.casts;
			const auto spell = g_burst.spell;
			g_burst = {};
			g_bursting = false;
			if (auto* player = RE::PlayerCharacter::GetSingleton()) {
				end_instant_cast(player);
			}
			logs::info("burst: ended ({}) after {:.1f} s, {} cast(s)", a_why, ran, casts);
			if (api::has_hooks(VoiceCastingAPI::Event::kBurstEnd)) {
				api::Context context;
				context.event = VoiceCastingAPI::Event::kBurstEnd;
				context.put_form("spell", RE::TESForm::LookupByID(spell));
				context.put_float("elapsed", ran);
				context.put_int("casts", casts);
				context.put_text("reason", a_why);
				api::run_hooks(VoiceCastingAPI::Event::kBurstEnd, context);
			}
			send("VoiceCasting_ChannelEnded", a_why, 0.0f);
		}

		std::string start_channel(RE::PlayerCharacter* a_player, RE::SpellItem* a_spell, Terms a_terms = {}, float* a_spent = nullptr, float a_length = 0.0f)
		{
			if (setting(0x817, 1.0f) == 0.0f) {
				return "concentration spells are off";
			}
			stop_channel("replaced");
			end_instant_cast(a_player);
			auto reason = cast_as_player(a_player, a_spell, 1.0f, true, a_terms, a_spent);  // and the first second's cost
			if (!reason.empty()) {
				return reason;
			}
			g_burst.terms = a_terms;
			g_burst.spell = a_spell->GetFormID();
			// the MCM's Burst length, unless a pre-cast hook chose one (any length it likes)
			g_burst.length = a_length > 0.0f && std::isfinite(a_length) ? a_length : std::clamp(setting(0x809, 5.0f), 0.5f, 30.0f);
			g_burst.elapsed = 0.0f;
			g_burst.paid = 1;
			g_burst.recastAt = 0.9f;
			g_burst.casts = 1;
			g_burst.lastTick = Clock::now();
			g_bursting = true;
			logs::info("burst: {} for {:.1f} s", a_spell->GetName(), g_burst.length);
			return {};
		}

		// main thread, every 50 ms while a burst runs: the time comes from the clock, so the length
		// doesn't drift with the tick rate
		void tick_channel()
		{
			if (!g_burst.spell) {
				return;
			}
			const auto now = Clock::now();
			const auto step = std::chrono::duration<float>(now - g_burst.lastTick).count();
			g_burst.lastTick = now;
			auto* ui = RE::UI::GetSingleton();
			if (ui && ui->GameIsPaused()) {
				return;  // menus pause the burst along with the game
			}
			g_burst.elapsed += step;
			if (g_burst.elapsed >= g_burst.length) {
				stop_channel("time");
				return;
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(g_burst.spell);
			if (!player || !spell) {
				stop_channel("spell gone");
				return;
			}
			if (g_burst.elapsed >= static_cast<float>(g_burst.paid)) {
				// each second: the "bursttick" hooks may stop it, lengthen or shorten it
				if (api::has_hooks(VoiceCastingAPI::Event::kBurstTick)) {
					api::Context context;
					context.event = VoiceCastingAPI::Event::kBurstTick;
					context.put_form("spell", spell);
					context.put_float("elapsed", g_burst.elapsed);
					context.put_int("second", g_burst.paid);
					context.put_float("length", g_burst.length, true);
					context.put_int("stop", 0, true);
					api::run_hooks(VoiceCastingAPI::Event::kBurstTick, context);
					if (!g_burst.spell) {
						return;  // a hook ended it through the API
					}
					if (const auto length = static_cast<float>(context.number("length")); std::isfinite(length)) {
						g_burst.length = length;
					}
					if (context.flag("stop") || g_burst.elapsed >= g_burst.length) {
						stop_channel("hook");
						return;
					}
				}
				if (!cast_as_player(player, spell, 1.0f, false, g_burst.terms).empty()) {
					stop_channel("out of magicka");
					return;
				}
				g_burst.paid += 1;
			}
			// Cast like this, a concentration spell fades by itself after about a second (0.8.0 in
			// game: bursts ended early whatever their length). So it is renewed every 0.9 s, the old
			// cast ended first: only one ever runs. Renewals are free; the cost is per second above.
			if (g_burst.elapsed >= g_burst.recastAt) {
				end_instant_cast(player);
				if (!cast_as_player(player, spell, 0.0f, true, g_burst.terms).empty()) {
					stop_channel("cannot continue");
					return;
				}
				g_burst.casts += 1;
				g_burst.recastAt += 0.9f;
			}
		}

		std::atomic<bool> g_waiting = false;  // the recogniser was last told to wait for phrase ends

		void tick_channels()
		{
			for (int n = 0;; ++n) {
				std::this_thread::sleep_for(50ms);
				if (g_bursting) {
					SKSE::GetTaskInterface()->AddTask(tick_channel);
				}
				if (n % 5 != 0) {
					continue;
				}
				// every quarter second: casts wait for a phrase's end only while a passage is being
				// read or a mod holds it, and recitations that went quiet are announced
				if (const bool wait = api::reading_now() || api::wait_requested(); wait != g_waiting) {
					refresh_options();
				}
				for (auto& quiet : api::poll_quiet()) {
					SKSE::GetTaskInterface()->AddTask([quiet] { api::announce_quiet(quiet); });
				}
				// casts a Papyrus mod held past the hold time go ahead as they are
				for (const auto id : api::overdue()) {
					release_cast(id);
				}
			}
		}

		// the spell a key names: from the known spells, else looked up (keys from the table are lowercase)
		RE::SpellItem* spell_for(const std::string& a_key)
		{
			RE::FormID id = 0;
			{
				std::scoped_lock lock(g_lock);
				if (const auto it = g_spellOf.find(a_key); it != g_spellOf.end()) {
					id = it->second;
				}
			}
			if (!id) {
				id = resolve(a_key);
			}
			return id ? RE::TESForm::LookupByID<RE::SpellItem>(id) : nullptr;
		}

		// main thread: the cast itself, once every hook (and any Papyrus mod holding casts) has had
		// its say over the context
		void finish_cast(const std::shared_ptr<api::Context>& a_context)
		{
			auto&      c = *a_context;
			auto*      player = RE::PlayerCharacter::GetSingleton();
			auto*      heard = c.form_as<RE::SpellItem>("requested");
			auto*      spell = c.form_as<RE::SpellItem>("spell");
			const auto key = c.text("requestedKey");
			const auto text = c.text("heard");
			const auto modifiers = c.text("modifiers");
			const auto charges = c.text("recitations");

			std::string reason;
			Terms       terms;
			float       spent = 0.0f;
			bool        channel = false;
			if (!player || !heard) {
				reason = "unknown spell";
			} else if (c.flag("cancel")) {
				reason = c.text("reason");
				if (reason.empty()) {
					reason = "cancelled";
				}
			}
			// "handled": a hook did the casting itself; nothing is cast or charged here, and it counts
			// as a success
			const bool handled = reason.empty() && c.flag("handled");
			if (reason.empty() && !handled) {
				if (!spell || spell->GetSpellType() != RE::MagicSystem::SpellType::kSpell) {
					reason = "swapped for something that is not a spell";
				} else {
					// no ceiling: a submod may empower a spell as far as it likes; only a negative or
					// broken (NaN, infinite) number is refused, as 1
					const auto sane = [&](const char* a_name) {
						const auto value = static_cast<float>(c.number(a_name, 1.0));
						return std::isfinite(value) ? (std::max)(value, 0.0f) : 1.0f;
					};
					terms.cost = sane("cost");
					terms.experience = sane("experience");
					terms.magnitude = sane("magnitude");
					terms.duration = sane("duration");
					terms.area = sane("area");
					terms.range = sane("range");
					if (const auto fixed = static_cast<float>(c.number("costOverride", -1.0)); std::isfinite(fixed) && fixed >= 0.0f) {
						terms.costOverride = fixed;
					}
					if (auto* target = c.form_as<RE::TESObjectREFR>("target")) {
						terms.target = target->GetHandle();
					}
					if (spell != heard) {
						logs::info("cast {}: swapped for {}", key, api::display_key(spell));
					}
					channel = spell->GetCastingType() == RE::MagicSystem::CastingType::kConcentration;
					if (channel) {
						terms.duration = 1.0f;  // a concentration effect lasts as long as its stream: the burst length
						reason = start_channel(player, spell, terms, &spent, static_cast<float>(c.number("burstSeconds")));
					} else {
						// "count": the same cast several times over, each charged (100 at most in one go)
						const auto count = std::clamp(static_cast<int>(c.number("count", 1.0)), 1, 100);
						for (int i = 0; i < count; ++i) {
							float      one = 0.0f;
							const auto failed = cast_as_player(player, spell, 1.0f, true, terms, &one);
							if (!failed.empty()) {
								if (i == 0) {
									reason = failed;
								}
								break;
							}
							spent += one;
						}
					}
				}
			}
			if (!spell) {
				spell = heard;
			}
			const auto ms = std::chrono::duration<float, std::milli>(Clock::now() - c.at).count();
			logs::info("cast {} \"{}\" {:.1f} ms after {}{}{}", key, text, ms, c.flag("source") ? "a script asked" : "hearing", handled ? " - handled by a hook" : "", reason.empty() ? "" : " - failed: " + reason);
			if (!modifiers.empty() || !charges.empty()) {
				logs::info("cast {}: modifiers [{}] recitations [{}] -> magnitude x{:.2f}, duration x{:.2f}, cost x{:.2f}", key, modifiers, charges, terms.magnitude, terms.duration, terms.cost);
			}
			if (reason.empty() && !charges.empty() && !c.flag("keepRecitations")) {
				api::spend_recitations(heard);  // spent only by a cast that went off, unless a hook keeps them
			}
			c.put_form("spell", spell);
			c.put_text("key", api::display_key(spell));
			c.put_int("success", reason.empty());
			c.put_text("failure", reason);
			c.put_float("magickaSpent", spent);
			c.put_int("concentration", channel && reason.empty());
			c.put_float("latencyMs", ms);
			api::post_cast(a_context);
			send("VoiceCasting_Cast", reason + "|" + key + "|" + text, ms);
		}

		// main thread: a known spell by its key, from the recogniser or from a script. Every voice cast
		// comes through here. The "precast" hooks may change anything about it (the spell, its
		// target, strength, cost, how many times it is cast), cancel it or take it over; a Papyrus
		// mod holding casts gets the same say; the "postcast" hooks hear how it went.
		void cast_key(const std::string& a_key, const std::string& a_text, Clock::time_point a_heardAt, bool a_fromPapyrus, const std::string& a_modifiers = {})
		{
			auto* heard = spell_for(a_key);
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!heard || !player) {
				send("VoiceCasting_Cast", "unknown spell|" + a_key + "|" + a_text, 0.0f);
				return;
			}
			auto  context = std::make_shared<api::Context>();
			auto& c = *context;
			c.event = VoiceCastingAPI::Event::kPreCast;
			c.at = a_heardAt;
			c.put_form("spell", heard, true);
			c.put_form("requested", heard);
			c.put_form("target", nullptr, true);
			c.put_text("key", api::display_key(heard));
			c.put_text("requestedKey", a_key);
			c.put_text("heard", a_text);
			c.put_text("incantation", incant::lower(table::display(heard)));
			c.put_int("source", a_fromPapyrus ? 1 : 0);
			c.put_float("cost", 1.0, true);
			c.put_float("costOverride", -1.0, true);
			c.put_float("baseCost", heard->CalculateMagickaCost(player) * setting(0x806, 1.0f));
			c.put_float("experience", 1.0, true);
			c.put_float("magnitude", 1.0, true);
			c.put_float("duration", 1.0, true);
			c.put_float("area", 1.0, true);
			c.put_float("range", 1.0, true);
			c.put_int("count", 1, true);
			c.put_float("burstSeconds", std::clamp(setting(0x809, 5.0f), 0.5f, 30.0f), true);
			c.put_int("cancel", 0, true);
			c.put_text("reason", "", true);
			c.put_int("handled", 0, true);
			c.put_text("modifiers", a_modifiers);
			c.put_text("recitations", "");
			c.put_int("keepRecitations", 0, true);
			if (!api::is_registered(heard)) {
				// deregistered (the Grimoire, or a mod): no hook is asked
				c.put_int("cancel", 1);
				c.put_text("reason", "not voice-cast");
				finish_cast(context);
				return;
			}
			c.put_text("recitations", api::recitation_charges(heard));  // what the player read aloud for it beforehand
			api::pre_cast(c);
			if (!c.flag("cancel") && api::holding()) {
				// a Papyrus mod wants its say: parked until it calls ReleaseCast, or the hold time
				const auto id = api::park(context);
				api::send_event("VoiceCasting_PreCast", c.text("key"), static_cast<float>(id), heard);
				return;
			}
			finish_cast(context);
		}

		// main thread, the task right after the recogniser settled a phrase
		void cast_now(const std::string& a_key, const std::string& a_text, Clock::time_point a_heardAt, const std::string& a_modifiers = {})
		{
			if (!g_listening) {
				return;
			}
			auto* ui = RE::UI::GetSingleton();
			if (ui && ui->GameIsPaused()) {
				return;
			}
			auto*      spell = spell_for(a_key);
			const bool native = spell && spell->GetSpellType() == RE::MagicSystem::SpellType::kSpell && setting(0x80E, 0.0f) == 0.0f;
			if (!native) {
				// powers and dry runs keep to the Papyrus path
				send("VoiceCasting_Heard", a_key + "|" + a_text, 1.0f);
				return;
			}
			cast_key(a_key, a_text, a_heardAt, false, a_modifiers);
		}

		// VC_ShowHeard: 'Heard "ka me ro" -> Sparks' on screen for every phrase the recogniser settles
		std::string name_of(const RE::SpellItem* a_spell, const std::string& a_fallback)
		{
			return a_spell && a_spell->GetName() && *a_spell->GetName() ? a_spell->GetName() : a_fallback;
		}

		void notify_heard(const std::string& a_text, const std::string& a_target, float a_confidence, bool a_unsure)
		{
			if (!g_listening || setting(0x816, 1.0f) == 0.0f) {
				return;
			}
			const auto line = std::format("Heard \"{}\" -> {} ({:.0f}%{})", a_text, a_target, a_confidence * 100.0f, a_unsure ? ", unsure" : "");
			// Debug.Notification's engine function (not in this CommonLibSSE-NG)
			using notify_t = void(const char* a_text, const char* a_sound, bool a_cancelIfQueued);
			static REL::Relocation<notify_t*> notify{ RELOCATION_ID(52050, 52933) };
			notify(line.c_str(), nullptr, true);
		}

		void show_heard(const std::string& a_key, const std::string& a_text, float a_confidence, bool a_unsure)
		{
			std::string target = "no spell";
			if (a_key == "stop") {
				target = "stop";
			} else if (!a_key.empty()) {
				target = name_of(spell_for(a_key), a_key);
			}
			notify_heard(a_text, target, a_confidence, a_unsure);
		}

		// main thread: incantation syllables that are none of the listed phrases. Looked up in the
		// whole table: a spell the player knows casts (the list can lag behind a newly learned one),
		// anything else is only reported.
		void heard_unlisted(const std::string& a_text, float a_confidence, Clock::time_point a_heardAt, const std::string& a_modifiers = {})
		{
			const auto key = table::key_for(a_text);
			auto*      spell = key.empty() ? nullptr : spell_for(key);
			auto*      player = RE::PlayerCharacter::GetSingleton();
			if (!spell) {
				logs::info("unlisted incantation \"{}\": no spell has it", a_text);
				notify_heard(a_text, "unknown incantation", a_confidence, false);
				return;
			}
			if (!player || !player->HasSpell(spell)) {
				logs::info("unlisted incantation \"{}\": {} ({}), not known", a_text, name_of(spell, key), key);
				notify_heard(a_text, name_of(spell, key) + ", not a spell you know", a_confidence, false);
				return;
			}
			// with concentration spells off (VC_Concentration) they are no candidates at all: the
			// phrase list leaves them out, and so does this lookup
			if (spell->GetCastingType() == RE::MagicSystem::CastingType::kConcentration && setting(0x817, 1.0f) == 0.0f) {
				logs::info("unlisted incantation \"{}\": {} is a concentration spell (off)", a_text, name_of(spell, key));
				notify_heard(a_text, "no spell (concentration spells are off)", a_confidence, false);
				return;
			}
			const bool unsure = a_confidence < g_minConfidence;
			logs::info("unlisted incantation \"{}\": {} ({}){}", a_text, name_of(spell, key), key, unsure ? ", unsure" : "");
			notify_heard(a_text, name_of(spell, key), a_confidence, unsure);
			if (!unsure) {
				cast_now(key, a_text, a_heardAt, a_modifiers);
			}
		}

		void route(const recog::Heard& a_heard, Clock::time_point heardAt, const std::string& mods);

		// main thread: the "heard" hooks see everything the recogniser settles on, speech that is no
		// spell included. False: a hook cancelled it, or named another spell (cast here).
		bool heard_hooks(const recog::Heard& a_heard, Clock::time_point a_heardAt, const std::string& a_mods)
		{
			RE::SpellItem* spell = nullptr;
			std::string    kind = "speech";
			if (a_heard.key == "stop") {
				kind = "stop";
			} else if (!a_heard.key.empty()) {
				spell = spell_for(a_heard.key);
				kind = "spell";
			} else if (a_heard.syllables) {
				const auto key = table::key_for(a_heard.text);
				spell = key.empty() ? nullptr : spell_for(key);
				kind = "incantation";
			}
			api::Context c;
			c.event = VoiceCastingAPI::Event::kHeard;
			c.put_text("heard", a_heard.text);
			c.put_text("kind", kind);
			c.put_float("confidence", a_heard.confidence);
			c.put_int("early", a_heard.kind == recog::Kind::kEarly);
			c.put_int("nearest", a_heard.nearest);
			c.put_text("modifiers", a_mods);
			c.put_form("spell", spell, true);
			c.put_int("cancel", 0, true);
			api::run_hooks(VoiceCastingAPI::Event::kHeard, c, "cancel");
			if (c.flag("cancel")) {
				return false;
			}
			if (auto* chosen = c.form_as<RE::SpellItem>("spell"); chosen != spell) {
				if (chosen) {
					cast_now(api::display_key(chosen), a_heard.text, a_heardAt, a_mods);
				}
				return false;
			}
			return true;
		}

		void on_heard(const recog::Heard& a_heard)
		{
			const auto  heardAt = Clock::now();
			const char* kind = a_heard.kind == recog::Kind::kEarly ? "early" : a_heard.kind == recog::Kind::kAfterEarly ? "after" : "final";
			std::string mods;  // the API's modifier words heard around it, by id: "wide,long"
			for (const auto& id : a_heard.modifiers) {
				mods += (mods.empty() ? "" : ",") + id;
			}
			logs::info("recogniser: {} \"{}\"{} ({:.2f}, {:.0f} ms after its last sound) -> {}", kind, a_heard.text, mods.empty() ? "" : " + " + mods, a_heard.confidence, a_heard.lag_ms,
				a_heard.key.empty() ? "-" : a_heard.key);
			if (!a_heard.recitation.empty()) {
				// part of a passage read aloud (the API's recitations): progress, never a cast
				if (a_heard.kind == recog::Kind::kFinal) {
					SKSE::GetTaskInterface()->AddTask([id = a_heard.recitation, chunks = a_heard.chunks] {
						const auto line = api::recited(id, chunks);
						if (!line.empty() && g_listening && setting(0x816, 1.0f) != 0.0f) {
							using notify_t = void(const char* a_text, const char* a_sound, bool a_cancelIfQueued);
							static REL::Relocation<notify_t*> notify{ RELOCATION_ID(52050, 52933) };
							notify(line.c_str(), nullptr, true);
						}
					});
				}
				return;
			}
			if (a_heard.key.starts_with("cmd:")) {
				// one of a mod's command phrases (the API): its hooks and Papyrus event, never a cast
				// only a finished result, and as sure as the MCM's Command certainty asks (0.8 unless
				// changed): offline, the phrase itself scored 0.92 and near misses 0.68 to 0.78
				const bool unsure = a_heard.confidence < g_commandConfidence;
				if (a_heard.kind == recog::Kind::kFinal && unsure) {
					logs::info("command {}: {:.2f} is under the command certainty {:.2f}; ignored", a_heard.key.substr(4), a_heard.confidence, g_commandConfidence.load());
				}
				if (a_heard.kind == recog::Kind::kFinal && !unsure) {
					SKSE::GetTaskInterface()->AddTask([id = a_heard.key.substr(4), text = a_heard.text, conf = a_heard.confidence] {
						notify_heard(text, "command " + id, conf, false);
						api::command_heard(id, text, conf);
					});
				}
				return;
			}
			if (a_heard.kind != recog::Kind::kAfterEarly && a_heard.kind != recog::Kind::kCapture && api::has_hooks(VoiceCastingAPI::Event::kHeard)) {
				// the "heard" hooks first, on the main thread: they may cancel it or name the spell
				SKSE::GetTaskInterface()->AddTask([heard = a_heard, heardAt, mods] {
					if (heard_hooks(heard, heardAt, mods)) {
						route(heard, heardAt, mods);
					}
				});
				return;
			}
			route(a_heard, heardAt, mods);
		}
	}

	namespace
	{
		// what was heard, acted on as Voice Casting would by itself (any thread: it only queues tasks)
		void route(const recog::Heard& a_heard, Clock::time_point heardAt, const std::string& mods)
		{
			if (a_heard.syllables && a_heard.kind == recog::Kind::kFinal) {
				SKSE::GetTaskInterface()->AddTask([text = a_heard.text, conf = a_heard.confidence, heardAt, mods] { heard_unlisted(text, conf, heardAt, mods); });
				return;
			}
			if (a_heard.kind == recog::Kind::kCapture) {
				// bind mode: "chant|zu ra ki ba" or "words|by winter's teeth", numArg the confidence
				const auto str = std::string(a_heard.syllables ? "chant|" : "words|") + a_heard.text;
				SKSE::GetTaskInterface()->AddTask([str, conf = a_heard.confidence] { send("VoiceCasting_Captured", str, conf); });
				return;
			}
			if (a_heard.kind != recog::Kind::kAfterEarly && !a_heard.text.empty()) {
				const bool unsure = a_heard.kind == recog::Kind::kFinal && !a_heard.key.empty() && a_heard.confidence < g_minConfidence;
				SKSE::GetTaskInterface()->AddTask([key = a_heard.key, text = a_heard.text, conf = a_heard.confidence, unsure] {
					show_heard(key, text, conf, unsure);
				});
			}
			if (a_heard.kind == recog::Kind::kAfterEarly || a_heard.key.empty()) {
				return;  // already cast, or ordinary speech (the grammar's decoy)
			}
			if (a_heard.kind == recog::Kind::kFinal && a_heard.confidence < g_minConfidence) {
				SKSE::GetTaskInterface()->AddTask([str = a_heard.key + "|" + a_heard.text, conf = a_heard.confidence] {
					send("VoiceCasting_Heard", str, conf);
				});
				return;
			}
			if (a_heard.key == "stop") {
				SKSE::GetTaskInterface()->AddTask([str = a_heard.key + "|" + a_heard.text] {
					stop_channel("stop word");
					send("VoiceCasting_Heard", str, 1.0f);
				});
				return;
			}
			SKSE::GetTaskInterface()->AddTask([key = a_heard.key, text = a_heard.text, heardAt, mods] { cast_now(key, text, heardAt, mods); });
		}
	}

	// Which spells the player has, from each source, as one number. By the spells themselves, not how
	// many: mods that upgrade a spell swap it for another and leave the count the same.
	std::uint32_t spell_signature()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return 0;
		}
		std::uint32_t sig = 2166136261u;  // FNV-1a over the form ids, in order
		const auto    mix = [&](const RE::SpellItem* a_spell) {
			// only castable spells: mods add and remove abilities on the player all the time, and
			// each change here costs Papyrus a full reread of the spell list
			if (a_spell && a_spell->GetSpellType() != RE::MagicSystem::SpellType::kSpell) {
				return;
			}
			const auto id = a_spell ? a_spell->GetFormID() : 0;
			for (int shift = 0; shift < 32; shift += 8) {
				sig = (sig ^ ((id >> shift) & 0xFF)) * 16777619u;
			}
		};
		for (const auto* spell : player->GetActorRuntimeData().addedSpells) {
			mix(spell);
		}
		mix(nullptr);
		if (auto* npc = player->GetActorBase(); npc && npc->actorEffects) {
			for (std::uint32_t i = 0; i < npc->actorEffects->numSpells; ++i) {
				mix(npc->actorEffects->spells[i]);
			}
		}
		mix(nullptr);
		if (auto* race = player->GetRace(); race && race->actorEffects) {
			for (std::uint32_t i = 0; i < race->actorEffects->numSpells; ++i) {
				mix(race->actorEffects->spells[i]);
			}
		}
		return sig ? sig : 1;
	}

	namespace
	{
		// The game's own "spell learned" event (spell tomes, trainers, quest and script grants that
		// show the message) tells Papyrus to reread the spell list; nothing polls for changes. Spells
		// added silently are picked up by the MCM's "Update my spells", and are castable meanwhile
		// anyway: a heard incantation no phrase matches is looked up in the whole table.
		class SpellsLearnedSink : public RE::BSTEventSink<RE::SpellsLearned::Event>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::SpellsLearned::Event*, RE::BSTEventSource<RE::SpellsLearned::Event>*) override
			{
				// a spell tome can fire this more than once; Papyrus folds rereads together
				SKSE::GetTaskInterface()->AddTask([] { send("VoiceCasting_SpellsChanged", "", 0.0f); });
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		void watch_spells()
		{
			static SpellsLearnedSink sink;
			if (auto* source = RE::SpellsLearned::GetEventSource()) {
				source->AddEventSink(&sink);
				logs::info("spells: listening for spells learned");
			} else {
				logs::warn("spells: no spells-learned event; use the MCM's Update my spells");
			}
		}

		void ensure_started()
		{
			static std::once_flag once;
			std::call_once(once, [] {
				recog::start(on_heard, [](const std::string& a_line) { logs::info("{}", a_line); });
				watch_spells();
				watch_casts();
				new std::thread(tick_channels);  // lives as long as the game
			});
		}
	}

	void cast_key(const std::string& a_key, const std::string& a_text)
	{
		ensure_started();
		SKSE::GetTaskInterface()->AddTask([a_key, a_text, at = Clock::now()] { cast_key(a_key, a_text, at, true); });
	}

	void stop_channel()
	{
		SKSE::GetTaskInterface()->AddTask([] { stop_channel("stopped"); });
	}

	bool is_channeling()
	{
		return g_bursting;
	}

	bool is_listening()
	{
		return g_listening;
	}

	void set_command_confidence(float a_confidence)
	{
		// a missing setting reads as 0 from MCM Helper: the default then
		g_commandConfidence = std::isfinite(a_confidence) && a_confidence > 0.0f ? std::clamp(a_confidence, 0.05f, 1.0f) : 0.8f;
	}

	void release_cast(std::int32_t a_id)
	{
		SKSE::GetTaskInterface()->AddTask([a_id] {
			if (const auto context = api::take(a_id)) {
				finish_cast(context);
			}
		});
	}

	namespace
	{
		std::vector<recog::Phrase> g_spellPhrases;  // from set_vocabulary
		std::vector<recog::Phrase> g_boundPhrases;  // from set_bindings
		std::mutex                 g_phraseLock;

		// "zu ra ki ba": only syllables, so it is listened for as a chant (its own pronunciation)
		bool is_chant(const std::string& a_text)
		{
			std::size_t start = 0;
			bool        any = false;
			while (start <= a_text.size()) {
				auto end = a_text.find(' ', start);
				if (end == std::string::npos) {
					end = a_text.size();
				}
				const auto word = a_text.substr(start, end - start);
				if (!word.empty()) {
					any = true;
					if (word.size() != 2 || std::string_view("bdfghklmnprstvwyz").find(word[0]) == std::string_view::npos ||
						std::string_view("aeiou").find(word[1]) == std::string_view::npos) {
						return false;
					}
				}
				start = end + 1;
			}
			return any;
		}

		// the recogniser's phrase list: stop words, the known spells' phrases, then bound phrases
		void publish()
		{
			std::vector<recog::Phrase> phrases;
			for (const auto* word : { "stop", "cease", "enough", "release" }) {
				phrases.push_back({ "stop", word, false });
			}
			{
				// a deregistered spell is not listened for at all: not its incantation, its name or
				// the player's own phrases for it
				std::scoped_lock lock(g_phraseLock);
				for (const auto* list : { &g_spellPhrases, &g_boundPhrases }) {
					for (const auto& phrase : *list) {
						if (api::is_registered(incant::lower(phrase.key))) {
							phrases.push_back(phrase);
						}
					}
				}
			}
			// mods' command phrases (the API): heard as themselves, key "cmd:<id>"
			for (const auto& [id, words] : api::commands()) {
				phrases.push_back({ "cmd:" + id, words, false });
			}
			std::string said;
			for (std::size_t i = 4; i < phrases.size(); ++i) {  // past the stop words
				said += (said.empty() ? "" : ", ") + phrases[i].text;
			}
			logs::info("vocabulary: {}", said.empty() ? "(no spells)" : said);
			recog::set_phrases(std::move(phrases));
		}
	}

	void refresh_phrases()
	{
		publish();
	}

	void set_vocabulary(const std::vector<std::string>& a_keys, const std::vector<std::string>& a_codes, const std::vector<std::string>& a_names)
	{
		ensure_started();
		std::vector<recog::Phrase>                  phrases;
		std::unordered_map<std::string, RE::FormID> spellOf;
		for (std::size_t i = 0; i < a_keys.size(); ++i) {
			if (a_keys[i].empty()) {
				continue;
			}
			spellOf.emplace(a_keys[i], resolve(a_keys[i]));
			if (i < a_codes.size() && !a_codes[i].empty()) {
				phrases.push_back({ a_keys[i], a_codes[i], true });
			}
			if (i < a_names.size() && !a_names[i].empty()) {
				phrases.push_back({ a_keys[i], a_names[i], false });
			}
		}
		{
			std::scoped_lock lock(g_lock);
			g_spellOf = std::move(spellOf);
		}
		{
			std::scoped_lock lock(g_phraseLock);
			g_spellPhrases = std::move(phrases);
		}
		publish();
	}

	void set_bindings(const std::vector<std::string>& a_keys, const std::vector<std::string>& a_phrases)
	{
		ensure_started();
		std::vector<recog::Phrase> phrases;
		for (std::size_t i = 0; i < a_keys.size() && i < a_phrases.size(); ++i) {
			if (!a_keys[i].empty() && !a_phrases[i].empty()) {
				const bool chant = is_chant(a_phrases[i]);
				phrases.push_back({ a_keys[i], a_phrases[i], chant, chant });
			}
		}
		{
			std::scoped_lock lock(g_phraseLock);
			g_boundPhrases = std::move(phrases);
		}
		publish();
	}

	void capture(int a_mode)
	{
		ensure_started();
		recog::capture(static_cast<recog::Capture>(std::clamp(a_mode, 0, 2)));
	}

	void set_options(int a_fire, float a_minConfidence, float a_tolerance)
	{
		ensure_started();
		recog::Options options;
		options.fire = static_cast<recog::Fire>(std::clamp(a_fire, 0, 2));
		options.any_incantation = setting(0x818, 1.0f) != 0.0f;  // VC_AnyIncantation
		// MCM "Match tolerance" (0 to 2); Papyrus passes a negative value when the setting is missing
		options.fuzzy_tolerance = a_tolerance < 0.0f ? 1.0f : std::clamp(a_tolerance, 0.0f, 2.0f);
		logs::info("recogniser options: fire {}, match tolerance {:.2f}", a_fire, options.fuzzy_tolerance);
		{
			std::scoped_lock lock(g_optionsLock);
			g_options = options;
		}
		g_minConfidence = a_minConfidence;
		refresh_options();
	}

	void refresh_options()
	{
		// no ensure_started: a plugin may register modifiers while the game loads, and the
		// recogniser keeps these options until it starts
		recog::Options options;
		{
			std::scoped_lock lock(g_optionsLock);
			options = g_options;
		}
		options.modifiers = api::modifiers();  // the API's modifier words and recitations, current at every hand-over
		for (auto& [id, chunks] : api::recitations()) {
			options.recitations.push_back({ id, std::move(chunks) });
		}
		options.wait_for_end = api::reading_now() || api::wait_requested();
		g_waiting = options.wait_for_end;
		recog::set_options(options);
	}

	void set_listening(bool a_listening)
	{
		ensure_started();
		const bool was = g_listening.exchange(a_listening);
		recog::set_listening(a_listening);
		if (was && !a_listening) {
			stop_channel();  // cast mode ended
		}
		if (was != a_listening) {
			SKSE::GetTaskInterface()->AddTask([a_listening] {
				api::Context context;
				context.event = VoiceCastingAPI::Event::kListening;
				context.put_int("on", a_listening);
				api::run_hooks(VoiceCastingAPI::Event::kListening, context);
				api::send_event("VoiceCasting_Listening", "", a_listening ? 1.0f : 0.0f, nullptr);
			});
		}
	}

	// For other mods' scripts that cast a second spell on a voice-cast spell's behalf (a script
	// effect that casts at each target, a sentry that fires later): the second spell as a copy with
	// the same magnitude, duration and area multipliers as a_cast, when a_cast is one of the shaped
	// copies; a_other itself when a_cast was a plain cast or is no spell of ours.
	RE::SpellItem* shaped_like(RE::SpellItem* a_cast, RE::SpellItem* a_other)
	{
		if (!a_cast || !a_other) {
			return a_other;
		}
		std::array<int, 3> steps{};
		{
			std::scoped_lock lock(g_shapeLock);
			const auto       it = g_shapes.find(a_cast->GetFormID());
			if (it == g_shapes.end()) {
				return a_other;
			}
			steps = it->second;
		}
		return shaped(a_other, static_cast<float>(steps[0]) / 100.0f, static_cast<float>(steps[1]) / 100.0f, static_cast<float>(steps[2]) / 100.0f);
	}

	RE::SpellItem* shaped_copy(RE::SpellItem* a_spell, float a_magnitude, float a_duration, float a_area)
	{
		if (!a_spell) {
			return nullptr;
		}
		const auto positive = [](float a_value) { return a_value > 0.0f ? a_value : 1.0f; };
		return shaped(a_spell, positive(a_magnitude), positive(a_duration), positive(a_area));
	}
}
