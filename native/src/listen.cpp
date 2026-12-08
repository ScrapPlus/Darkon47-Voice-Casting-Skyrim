#include "listen.h"

#include "api.h"
#include "incant.h"
#include "predict.h"
#include "recog.h"
#include "runes.h"
#include "table.h"
#include "train.h"

#include <set>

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

		// The MCM's settings that live in MCM Helper's file, handed over by Papyrus (set_option)
		struct Settings
		{
			std::atomic<bool> listenPaused = false;     // keep listening while the game is paused (menus, the console)
			std::atomic<bool> listenUnfocused = false;  // ... and while another window is in front
			std::atomic<bool> shouts = true;            // shouts answer the voice
			std::atomic<bool> dragonWords = true;       // by their words of power: "fus ro dah"
			std::atomic<bool> englishWords = false;     // by the words' meanings: "force balance push"
			std::atomic<bool> shoutNames = false;       // by the shout's name: "unrelenting force"
			std::atomic<bool> shoutCooldown = true;     // a voiced shout waits for, and starts, the shout cooldown
			std::atomic<bool> powers = false;           // powers and lesser powers answer to their names
			std::atomic<bool> powerCooldown = true;     // a greater power once a day, as by hand
			std::atomic<bool> linkedCasts = true;       // spells a shaped spell's scripts cast are shaped alike
		};
		Settings g_set;

		// paused: the game is paused or not in front, so nothing is listened for (tick thread)
		std::atomic<bool> g_paused = false;

		// what a key names: a spell ("Plugin.esp|0x012FCD"), a power ("power:Plugin.esp|0x..."), or
		// a shout at one of its three strengths ("shout:Plugin.esp|0x...#2"; no "#": the strongest
		// the player has unlocked)
		enum class What
		{
			kSpell,
			kLesserPower,
			kPower,
			kShout,
		};
		struct Named
		{
			RE::SpellItem* spell = nullptr;  // what is cast (a shout's spell for that strength)
			What           kind = What::kSpell;
			RE::TESShout*  shout = nullptr;
			int            level = 0;        // 1 to 3
			float          recovery = 0.0f;  // the shout's cooldown at that strength, seconds
			std::string    name;
		};
		Named named(const std::string& a_key);

		// modifier words said by themselves, kept for the next cast (the API's SetModifierHold)
		struct Pending
		{
			std::vector<std::string> ids;
			std::chrono::steady_clock::time_point until{};
		};
		std::mutex g_pendingLock;
		Pending    g_pending;

		// what the recogniser said about itself, for the MCM's status box
		std::mutex  g_statusLock;
		std::string g_engine, g_microphone, g_problem, g_lastHeard;
		std::size_t g_phraseCount = 0;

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

		// Linked casts. A spell's script effects often cast helper spells of their own (a prayer whose
		// script strikes each undead nearby with a hidden spell). Those never pass through a voice
		// cast, so a shaped cast would leave them as they are. For two seconds after a shaped voice
		// cast, any spell from the same plugin that the player doesn't know and that is cast from
		// the player's instant caster (where Papyrus's Spell.Cast goes) is shaped the same way.
		struct Family
		{
			RE::FormID                            spell = 0;
			const RE::TESFile*                    file = nullptr;
			float                                 magnitude = 1.0f, duration = 1.0f, area = 1.0f;
			std::chrono::steady_clock::time_point until{};
		};
		std::mutex        g_familyLock;
		Family            g_family;
		std::atomic<bool> g_ownCast = false;  // Voice Casting's own CastSpellImmediate is running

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
			// usually the main thread; a linked cast may come from a script's thread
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
				g_ownCast = true;
				caster->CastSpellImmediate(cast, false, target, 1.0f, false, 0.0f, a_player);
				g_ownCast = false;
				for (const auto& [projectile, range] : ranges) {
					projectile->data.range = range;
				}
				// what this spell's scripts cast in the next moments is shaped alike (see Family)
				if (g_set.linkedCasts && (a_terms.magnitude != 1.0f || a_terms.duration != 1.0f || a_terms.area != 1.0f)) {
					std::scoped_lock lock(g_familyLock);
					g_family = { a_spell->GetFormID(), a_spell->GetFile(0), a_terms.magnitude, a_terms.duration, a_terms.area, Clock::now() + 2s };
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

		// The rest of a multi-cast ("count"), one every a_interval seconds on the main thread, each
		// charged as the first was. Waits out a paused game (a menu) instead of casting into it; stops at
		// the first that fails (out of magicka) or when the player is dead.
		void repeat_later(RE::SpellItem* a_spell, Terms a_terms, int a_left, float a_interval)
		{
			const auto spellId = a_spell->GetFormID();
			std::thread([spellId, a_terms, a_left, a_interval] {
				auto stop = std::make_shared<std::atomic<bool>>(false);
				for (int n = 1; n <= a_left && !*stop; ++n) {
					std::this_thread::sleep_for(std::chrono::duration<float>(a_interval));
					while (auto* ui = RE::UI::GetSingleton()) {
						if (!ui->GameIsPaused()) {
							break;
						}
						std::this_thread::sleep_for(100ms);
					}
					SKSE::GetTaskInterface()->AddTask([spellId, a_terms, n, a_left, stop] {
						auto* player = RE::PlayerCharacter::GetSingleton();
						auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(spellId);
						if (*stop || !player || !spell || player->IsDead()) {
							*stop = true;
							return;
						}
						if (const auto failed = cast_as_player(player, spell, 1.0f, true, a_terms); !failed.empty()) {
							logs::info("multi-cast {}: repeat {} of {} failed ({}); the rest dropped", spell->GetName(), n, a_left, failed);
							*stop = true;
						}
					});
				}
			}).detach();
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

		// Debug.Notification's engine function (not in this CommonLibSSE-NG); main thread
		void notify_plain(const std::string& a_line)
		{
			using notify_t = void(const char* a_text, const char* a_sound, bool a_cancelIfQueued);
			static REL::Relocation<notify_t*> notify{ RELOCATION_ID(52050, 52933) };
			notify(a_line.c_str(), nullptr, true);
		}

		// the modifier words said ahead of this cast, then the ones said with it; the kept ones are
		// used up (main thread)
		std::string with_pending(const std::string& a_modifiers)
		{
			std::string out;
			bool        had = false;
			{
				std::scoped_lock lock(g_pendingLock);
				had = !g_pending.ids.empty();
				if (had && Clock::now() <= g_pending.until) {
					for (const auto& id : g_pending.ids) {
						if (runes::modifier_broken(id)) {
							logs::info("cast: the held modifier {} broke; not applied", id);
							continue;  // 0.17.0: its rune broke while it was held
						}
						out += (out.empty() ? "" : ",") + id;
					}
				}
				g_pending = {};
			}
			if (had) {
				runes::modifiers_used();  // 0.16.0: their runes go
			}
			if (!a_modifiers.empty()) {
				out += (out.empty() ? "" : ",") + a_modifiers;
			}
			return out;
		}

		// Nothing is listened for while the game is paused (a menu, the console) or another window
		// is in front: what is said then is said to someone else. Bind mode's capture opens the
		// microphone by itself (recog), so it is not affected.
		bool should_pause()
		{
			if (!g_set.listenPaused) {
				if (auto* ui = RE::UI::GetSingleton(); ui && ui->GameIsPaused()) {
					return true;
				}
			}
			if (!g_set.listenUnfocused) {
				if (const auto front = ::GetForegroundWindow()) {
					DWORD process = 0;
					::GetWindowThreadProcessId(front, &process);
					if (process != ::GetCurrentProcessId()) {
						return true;
					}
				}
			}
			return false;
		}

		void refresh_extras(bool a_always);

		void update_pause()
		{
			const bool paused = should_pause();
			if (paused == g_paused.exchange(paused)) {
				return;
			}
			predict::state(g_listening, paused);
			if (g_listening) {
				recog::set_listening(!paused);
				logs::info("recogniser: {}", paused ? "not listening while the game is paused or behind another window" : "listening again");
			}
			if (!paused) {
				// a menu may have changed what the player can say (a word unlocked, a power gained)
				SKSE::GetTaskInterface()->AddTask([] {
					refresh_extras(false);
					send("VoiceCasting_Resumed", "", 0.0f);
				});
			}
		}

		void tick_channels()
		{
			for (int n = 0;; ++n) {
				std::this_thread::sleep_for(50ms);
				update_pause();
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
				predict::recitations();  // 0.12.2: the overlay's reading progress, when it changed
				for (auto& quiet : api::poll_quiet()) {
					SKSE::GetTaskInterface()->AddTask([quiet] { api::announce_quiet(quiet); });
				}
				// casts a Papyrus mod held past the hold time go ahead as they are
				for (const auto id : api::overdue()) {
					release_cast(id);
				}
			}
		}

		// the spell a key names: from the known spells, else looked up (keys from the table are
		// lowercase); for a power or shout key, the spell that is cast
		RE::SpellItem* spell_for(const std::string& a_key)
		{
			if (a_key.starts_with("shout:") || a_key.starts_with("power:")) {
				return named(a_key).spell;
			}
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
			const auto kind = c.text("kind");
			const bool isShout = kind == "shout";
			const bool isPower = kind == "power" || kind == "lesser power";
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
			// a shout waits for the Voice to recover, a greater power for the next day, as by hand
			if (reason.empty() && !handled && isShout && g_set.shoutCooldown && player->GetVoiceRecoveryTime() > 0.0f) {
				reason = std::format("your Voice has not recovered ({:.0f} s)", std::ceil(player->GetVoiceRecoveryTime()));
			}
			if (reason.empty() && !handled && kind == "power" && g_set.powerCooldown && player->IsInCastPowerList(heard)) {
				reason = "already used today";
			}
			if (reason.empty() && !handled) {
				if (!spell || (!isShout && !isPower && spell->GetSpellType() != RE::MagicSystem::SpellType::kSpell)) {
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
					if (isShout || isPower) {
						// no magicka and no skill: a shout pays with its cooldown (below), a power with its day
						terms.costOverride = 0.0f;
						terms.experience = 0.0f;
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
						// "count": the same cast several times over, each charged (100 at most in one go). The
						// first goes now; the rest follow one by one, "countInterval" seconds apart, so they
						// read as separate casts instead of one stacked burst (0: all at once, as before 0.10.3)
						const auto count = std::clamp(static_cast<int>(c.number("count", 1.0)), 1, 100);
						auto       interval = static_cast<float>(c.number("countInterval", 0.4));
						interval = std::isfinite(interval) ? std::clamp(interval, 0.0f, 5.0f) : 0.4f;
						for (int i = 0; i < count; ++i) {
							if (i > 0 && interval > 0.0f) {
								repeat_later(spell, terms, count - 1, interval);
								break;
							}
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
			if (reason.empty() && !handled && isShout && g_set.shoutCooldown) {
				// the shout's own recovery time, as the game would set it: longer or shorter by what
				// shortens shouts for this character, and by the cast's cost multiplier (a shaped shout
				// takes longer to recover from)
				auto* process = player->GetActorRuntimeData().currentProcess;
				float recovery = static_cast<float>(c.number("recovery")) * player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kShoutRecoveryMult) * terms.cost;
				if (process && process->high && std::isfinite(recovery) && recovery > 0.0f) {
					process->high->voiceRecoveryTime = recovery;
				}
			}
			if (reason.empty() && !handled && kind == "power" && g_set.powerCooldown) {
				player->AddCastPower(heard);
			}
			if (!reason.empty() && (isShout || isPower)) {
				// Papyrus's messages only know spells: say why it failed here
				notify_plain(std::format("{}: {}", c.text("name"), reason));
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
			const auto what = named(a_key);
			auto*      heard = what.spell;
			auto*      player = RE::PlayerCharacter::GetSingleton();
			if (!heard || !player) {
				send("VoiceCasting_Cast", "unknown spell|" + a_key + "|" + a_text, 0.0f);
				return;
			}
			const bool extra = what.kind != What::kSpell;
			auto  context = std::make_shared<api::Context>();
			auto& c = *context;
			c.event = VoiceCastingAPI::Event::kPreCast;
			c.at = a_heardAt;
			c.put_text("kind", what.kind == What::kShout ? "shout" : what.kind == What::kPower ? "power" : what.kind == What::kLesserPower ? "lesser power" : "spell");
			c.put_text("name", what.name);
			c.put_form("shout", what.shout);
			c.put_int("shoutLevel", what.level);
			c.put_float("recovery", what.recovery, true);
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
			c.put_float("baseCost", extra ? 0.0f : heard->CalculateMagickaCost(player) * setting(0x806, 1.0f));
			c.put_float("experience", 1.0, true);
			c.put_float("magnitude", 1.0, true);
			c.put_float("duration", 1.0, true);
			c.put_float("area", 1.0, true);
			c.put_float("range", 1.0, true);
			c.put_int("count", 1, true);
			c.put_float("countInterval", 0.4, true);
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
			if (runes::tongue_tied()) {
				// 0.13.0: a spell-rune mishap
				notify_plain("You are tongue-tied.");
				return;
			}
			if (std::string why; api::cast_blocked(why)) {
				// 0.14.0: a mod blocks casting (gagged, defeated, ...)
				notify_plain(why.empty() ? std::string("You cannot cast right now.") : why);
				return;
			}
			const auto what = named(a_key);
			const bool dry = setting(0x80E, 0.0f) != 0.0f;
			if (what.kind != What::kSpell) {
				// a shout or a power: all of it happens here (Papyrus's lists hold spells only)
				if (!what.spell) {
					return;
				}
				if (dry) {
					notify_plain(std::format("[dry run] {}", what.name));
					return;
				}
				cast_key(a_key, a_text, a_heardAt, false, with_pending(a_modifiers));
				return;
			}
			auto*      spell = what.spell;
			const bool native = spell && spell->GetSpellType() == RE::MagicSystem::SpellType::kSpell && !dry;
			if (!native) {
				// dry runs keep to the Papyrus path
				send("VoiceCasting_Heard", a_key + "|" + a_text, 1.0f);
				return;
			}
			cast_key(a_key, a_text, a_heardAt, false, with_pending(a_modifiers));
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

		// main thread: the "modifiers" hooks and the Papyrus event, for words heard before their cast
		void modifiers_heard(const std::string& a_ids, const std::string& a_text, bool a_pending)
		{
			if (!g_listening || g_paused) {
				return;
			}
			std::string all = a_ids;
			if (a_pending) {
				// everything kept so far, for a full display
				std::scoped_lock lock(g_pendingLock);
				all.clear();
				for (const auto& id : g_pending.ids) {
					all += (all.empty() ? "" : ",") + id;
				}
			}
			api::Context c;
			c.event = VoiceCastingAPI::Event::kModifiers;
			c.put_text("modifiers", all);
			c.put_text("heard", a_text);
			c.put_int("pending", a_pending);
			api::run_hooks(VoiceCastingAPI::Event::kModifiers, c);
			api::send_event("VoiceCasting_Modifiers", all, a_pending ? 1.0f : 0.0f, nullptr);
		}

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

		// 0.13.0, spell runes: lowercase words, letters and apostrophes only, one space between
		std::string plain(const std::string& a_text)
		{
			std::string out;
			bool        gap = false;
			for (const char ch : a_text) {
				const auto c = static_cast<unsigned char>(ch);
				if (std::isalpha(c) || ch == '\'') {
					if (gap && !out.empty()) {
						out.push_back(' ');
					}
					gap = false;
					out.push_back(static_cast<char>(std::tolower(c)));
				} else if (std::isspace(c) || ch == '-') {
					gap = true;
				}
			}
			return out;
		}

		std::string squashed(std::string a_text)
		{
			std::erase(a_text, ' ');
			return a_text;
		}

		std::string joined(const std::vector<std::string>& a_words)
		{
			std::string out;
			for (const auto& w : a_words) {
				out += (out.empty() ? "" : " ") + w;
			}
			return out;
		}

		// every word whose rune broke: the result's own and the ones it left out (modifier words)
		std::set<std::string> broken_words(const runes::Ending& a_end)
		{
			std::set<std::string> out(a_end.lost.begin(), a_end.lost.end());
			for (std::size_t i = 0; i < a_end.words.size(); ++i) {
				if (a_end.broken[i]) {
					out.insert(a_end.words[i]);
				}
			}
			return out;
		}

		// the modifier ids none of whose words broke
		std::vector<std::string> whole_modifiers(const std::vector<std::string>& a_ids, const runes::Ending& a_end)
		{
			if (a_ids.empty()) {
				return {};
			}
			const auto               broken = broken_words(a_end);
			const auto               all = api::modifiers();
			std::vector<std::string> out;
			for (const auto& id : a_ids) {
				bool whole = true;
				for (const auto& [mid, words] : all) {
					if (mid != id) {
						continue;
					}
					const auto said = plain(words);
					std::size_t start = 0;
					while (start <= said.size()) {
						const auto end = said.find(' ', start);
						if (broken.contains(said.substr(start, end == std::string::npos ? std::string::npos : end - start))) {
							whole = false;
						}
						if (end == std::string::npos) {
							break;
						}
						start = end + 1;
					}
				}
				if (whole) {
					out.push_back(id);
				} else {
					logs::info("runes: the modifier {} broke", id);
				}
			}
			return out;
		}

		// the key of a phrase the player can cast that is exactly these words, or ""
		std::string leftover_key(const std::string& a_words)
		{
			const auto want = squashed(a_words);
			for (const auto& s : spoken()) {
				const auto text = plain(s.text);
				if (text == a_words || (!s.words && squashed(text) == want)) {
					return s.key;
				}
			}
			// incantations heard as syllables: the whole table, for a spell the player knows
			const auto key = table::key_for(a_words);
			auto*      spell = key.empty() ? nullptr : spell_for(key);
			auto*      player = RE::PlayerCharacter::GetSingleton();
			return spell && player && player->HasSpell(spell) ? key : std::string{};
		}

		// main thread: the "heard" hooks, then acted on as usual
		void heard_go(const recog::Heard& a_heard, Clock::time_point a_heardAt, const std::string& a_mods)
		{
			if (api::has_hooks(VoiceCastingAPI::Event::kHeard) && !heard_hooks(a_heard, a_heardAt, a_mods)) {
				return;
			}
			route(a_heard, a_heardAt, a_mods);
		}

		// 0.13.0, spell runes: words of this phrase broke (runes.cpp). What is left is cast when it is a
		// phrase of its own (maybe another spell's); else a mishap. Main thread.
		void broken_phrase(recog::Heard a_heard, Clock::time_point a_heardAt, const runes::Ending& a_end)
		{
			const auto meant = a_heard.modifiers;  // 0.14.0: what was intended, for the mishap's severity
			a_heard.modifiers = whole_modifiers(a_heard.modifiers, a_end);
			std::string mods;
			for (const auto& id : a_heard.modifiers) {
				mods += (mods.empty() ? "" : ",") + id;
			}
			std::vector<std::string> left, lost(a_end.lost.begin(), a_end.lost.end());
			for (std::size_t i = 0; i < a_end.words.size(); ++i) {
				(a_end.broken[i] ? lost : left).push_back(a_end.words[i]);
			}
			const bool ownBroken = left.size() < a_end.words.size();
			// 0.18.0: the mishap settings: a mishap even when the spell goes off, and one at the break
			// (runes.cpp) instead of at the end
			const bool castAnyway = runes::mishap_and_cast();
			const bool atBreak = runes::mishap_on_break();
			RE::SpellItem* intended = nullptr;
			if (a_heard.syllables) {
				const auto k = table::key_for(a_heard.text);
				intended = k.empty() ? nullptr : spell_for(k);
			} else if (!a_heard.key.empty()) {
				intended = named(a_heard.key).spell;
			}
			const auto original = a_heard;
			// a mishap after the cast (queued behind it, so a tongue-tied mishap doesn't stop it)
			auto mishapAfter = [&](const std::string& a_left) {
				if (atBreak) {
					return;  // it came at the break
				}
				int total = static_cast<int>(a_end.words.size());
				for (const auto& [mid, words] : api::modifiers()) {
					if (std::ranges::find(meant, mid) != meant.end()) {
						total += static_cast<int>(std::ranges::count(plain(words), ' ')) + 1;
					}
				}
				total = (std::max)(total, static_cast<int>(lost.size()));
				SKSE::GetTaskInterface()->AddTask([intended, key = original.key, text = original.text, a_left, broken = joined(lost), meant, n = static_cast<int>(lost.size()), total] {
					runes::mishap(intended, key, text, a_left, broken, meant, n, total);
				});
			};
			if (!ownBroken) {
				// only modifier words broke: the spell goes ahead without them
				heard_go(a_heard, a_heardAt, mods);
				if (castAnyway) {
					mishapAfter(joined(left));
				}
				return;
			}
			if (a_heard.kind == recog::Kind::kFinal && a_heard.confidence < g_minConfidence) {
				logs::info("runes: \"{}\" was unsure as well as broken; ignored", a_heard.text);
				return;
			}
			const auto leftText = joined(left);
			const auto key = left.empty() || !runes::leftovers_cast() ? std::string{} : leftover_key(leftText);
			if (!key.empty() && key != "stop") {
				logs::info("runes: \"{}\" broke to \"{}\", which is {}", a_heard.text, leftText, key);
				a_heard.key = key;
				a_heard.text = leftText;
				a_heard.syllables = false;
				a_heard.nearest = false;
				heard_go(a_heard, a_heardAt, mods);
				if (castAnyway) {
					mishapAfter(leftText);
				}
				return;
			}
			if (castAnyway && (intended || (!a_heard.key.empty() && a_heard.key != "stop"))) {
				// 0.18.0: what was said is a phrase: it still goes off, with a mishap
				logs::info("runes: \"{}\" broke, but goes off anyway (with a mishap)", a_heard.text);
				heard_go(a_heard, a_heardAt, mods);
				mishapAfter(leftText);
				return;
			}
			if (atBreak) {
				logs::info("runes: \"{}\" broke and fails; its mishap came at the break", a_heard.text);
				return;
			}
			// every word of the phrase: the spell's, and the meant modifiers' (some of which may have broken)
			int total = static_cast<int>(a_end.words.size());
			for (const auto& [mid, words] : api::modifiers()) {
				if (std::ranges::find(meant, mid) != meant.end()) {
					total += static_cast<int>(std::ranges::count(plain(words), ' ')) + 1;
				}
			}
			total = (std::max)(total, static_cast<int>(lost.size()));
			runes::mishap(intended, a_heard.key, a_heard.text, leftText, joined(lost), meant, static_cast<int>(lost.size()), total);
		}

		void on_heard(const recog::Heard& a_heard)
		{
			const auto  heardAt = Clock::now();
			const char* kind = a_heard.kind == recog::Kind::kEarly ? "early" : a_heard.kind == recog::Kind::kAfterEarly ? "after" : "final";
			std::string mods;  // the API's modifier words heard around it, by id: "wide,long"
			for (const auto& id : a_heard.modifiers) {
				mods += (mods.empty() ? "" : ",") + id;
			}
			if (a_heard.kind == recog::Kind::kTrial) {
				// training (train.cpp): heard and judged, never cast
				logs::info("recogniser: trial \"{}\" ({:.2f}){} -> {}", a_heard.text, a_heard.confidence, a_heard.adapted ? ", Windows adapted" : "",
					a_heard.timed_out ? "nothing said" : a_heard.key.empty() ? "-" : a_heard.key);
				training::on_trial(a_heard);
				return;
			}
			if (a_heard.kind == recog::Kind::kGuess) {
				// 0.12.0: the words so far, for the prediction overlay only
				predict::guess(a_heard.text);
				runes::guess(a_heard.text);
				return;
			}
			if (a_heard.sat) {
				// 0.17.0: a phrase stopped part way: it waits, runes and all, for the next to finish it
				const float secs = runes::sit_seconds();
				logs::info("recogniser: \"{}\" sits, for up to {:.0f} s", a_heard.text, secs);
				predict::sit(a_heard.text, secs);
				runes::hold_part(secs);
				return;
			}
			if (a_heard.dropped_part || a_heard.joined) {
				runes::drop_part();  // something else was said (or it was finished without its runes taken up)
			}
			if (a_heard.kind != recog::Kind::kAfterEarly && a_heard.kind != recog::Kind::kCapture && a_heard.recitation.empty()) {
				// the phrase is over (cast, or matched nothing): the overlay shows where it ended
				predict::heard(a_heard.text, a_heard.key);
			}
			if (a_heard.kind == recog::Kind::kHint) {
				// modifier words at the start of a phrase still being said: shown before the spell is
				// cast (the "modifiers" event; Metamagic draws them on the subtitle line)
				SKSE::GetTaskInterface()->AddTask([mods, text = a_heard.text] { modifiers_heard(mods, text, false); });
				return;
			}
			// 0.13.0: the spell runes' phrase is over; some of its words may have been broken
			runes::Ending ending;
			if (a_heard.kind == recog::Kind::kFinal || a_heard.kind == recog::Kind::kEarly) {
				ending = runes::finish(a_heard.text, a_heard.kind == recog::Kind::kEarly);
			} else if (a_heard.kind == recog::Kind::kAfterEarly) {
				runes::after_early();
			}
			logs::info("recogniser: {} \"{}\"{} ({:.2f}, {:.0f} ms after its last sound) -> {}", kind, a_heard.text, mods.empty() ? "" : " + " + mods, a_heard.confidence, a_heard.lag_ms,
				a_heard.key.empty() ? "-" : a_heard.key);
			if (a_heard.kind != recog::Kind::kAfterEarly) {
				std::scoped_lock lock(g_statusLock);
				g_lastHeard = std::format("\"{}\" ({:.0f}%)", a_heard.text, a_heard.confidence * 100.0f);
			}
			if (a_heard.modifiers_only) {
				// modifier words by themselves: kept for the next cast, for as long as a mod asked
				if (a_heard.kind == recog::Kind::kFinal && a_heard.confidence >= g_minConfidence) {
					const float hold = api::modifier_hold();
					const auto  ids = ending.any ? whole_modifiers(a_heard.modifiers, ending) : a_heard.modifiers;
					if (hold > 0.0f && !ids.empty()) {
						{
							std::scoped_lock lock(g_pendingLock);
							for (const auto& id : ids) {
								g_pending.ids.push_back(id);
							}
							g_pending.until = Clock::now() + std::chrono::milliseconds(static_cast<int>(hold * 1000.0f));
						}
						runes::hold_modifiers(ids, hold);  // 0.16.0: their runes stay up until the cast
						SKSE::GetTaskInterface()->AddTask([mods, text = a_heard.text] { modifiers_heard(mods, text, true); });
					}
				}
				return;
			}
			if (!a_heard.recitation.empty()) {
				// part of a passage read aloud (the API's recitations): progress, never a cast
				if (a_heard.kind == recog::Kind::kFinal) {
					SKSE::GetTaskInterface()->AddTask([id = a_heard.recitation, heardChunks = a_heard.chunks, ending] {
						auto chunks = heardChunks;
						if (ending.any) {
							// 0.13.0, spell runes: a chunk with a broken word is not read
							std::vector<std::string> texts;
							for (auto& [rid, list] : api::recitations()) {
								if (rid == id) {
									texts = std::move(list);
								}
							}
							chunks.clear();
							std::size_t at = 0;
							for (const int c : heardChunks) {
								const auto  words = c >= 0 && c < static_cast<int>(texts.size()) ? plain(texts[c]) : std::string{};
								const auto  count = words.empty() ? std::size_t{ 0 } : static_cast<std::size_t>(std::ranges::count(words, ' ')) + 1;
								bool        whole = true;
								for (std::size_t k = at; k < at + count && k < ending.broken.size(); ++k) {
									whole = whole && !ending.broken[k];
								}
								at += count;
								if (whole) {
									chunks.push_back(c);
								}
							}
							logs::info("runes: {} of {} chunks of {} survived", chunks.size(), heardChunks.size(), id);
							if (chunks.empty()) {
								return;
							}
						}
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
				if (a_heard.kind == recog::Kind::kFinal && !unsure && a_heard.key == "cmd:" + std::string(predict::kOpenerId)) {
					predict::reveal();  // 0.16.0: the opener shows what can be said
					return;
				}
				if (a_heard.kind == recog::Kind::kFinal && !unsure) {
					SKSE::GetTaskInterface()->AddTask([id = a_heard.key.substr(4), text = a_heard.text, conf = a_heard.confidence] {
						notify_heard(text, "command " + id, conf, false);
						api::command_heard(id, text, conf);
					});
				}
				return;
			}
			if (ending.any && a_heard.key != "stop" && (!a_heard.key.empty() || a_heard.syllables)) {
				SKSE::GetTaskInterface()->AddTask([heard = a_heard, heardAt, ending] { broken_phrase(heard, heardAt, ending); });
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
			// a shout or power said in one word ("tiid", "clairvoyance") needs the higher command certainty:
			// noise and half-heard speech are forced onto short phrases
			const bool  oneWord = a_heard.text.find(' ') == std::string::npos && (a_heard.key == "stop" || a_heard.key.starts_with("shout:") || a_heard.key.starts_with("power:"));
			const float needed = oneWord ? (std::max)(g_minConfidence.load(), g_commandConfidence.load()) : g_minConfidence.load();
			// a short word under its bar is taken for room noise: logged, never shown or passed on (Papyrus
			// would judge it by the lower cast certainty, and "heard stop" popups from noise are the
			// complaint this answers)
			if (a_heard.key == "stop" && !g_bursting && a_heard.kind != recog::Kind::kAfterEarly) {
				// a stop word only ends a concentration spell (every channel is the DLL's burst):
				// with none going, it is not shown or passed on
				logs::info("stop \"{}\" ({:.2f}): nothing to stop; ignored", a_heard.text, a_heard.confidence);
				return;
			}
			if (oneWord && a_heard.kind == recog::Kind::kFinal && a_heard.confidence < needed) {
				logs::info("{} \"{}\": one word at {:.2f}, under the short-command certainty {:.2f}; taken for noise", a_heard.key, a_heard.text, a_heard.confidence, needed);
				return;
			}
			if (a_heard.kind != recog::Kind::kAfterEarly && !a_heard.text.empty()) {
				const bool unsure = a_heard.kind == recog::Kind::kFinal && !a_heard.key.empty() && a_heard.confidence < needed;
				SKSE::GetTaskInterface()->AddTask([key = a_heard.key, text = a_heard.text, conf = a_heard.confidence, unsure] {
					show_heard(key, text, conf, unsure);
				});
			}
			if (a_heard.kind == recog::Kind::kAfterEarly || a_heard.key.empty()) {
				return;  // already cast, or ordinary speech (the grammar's decoy)
			}
			if (a_heard.kind == recog::Kind::kFinal && a_heard.confidence < needed) {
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
				SKSE::GetTaskInterface()->AddTask([] {
					refresh_extras(false);
					send("VoiceCasting_SpellsChanged", "", 0.0f);
				});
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
				recog::start(on_heard, [](const std::string& a_line) {
					logs::info("{}", a_line);
					// what it says about itself, for the MCM's status box
					std::scoped_lock lock(g_statusLock);
					if (a_line.starts_with("recogniser: engine ")) {
						g_engine = a_line.substr(19);
					} else if (a_line.starts_with("recogniser: microphone ") && a_line.find("buffer") == std::string::npos && a_line.find("open") == std::string::npos &&
							   a_line.find("closed") == std::string::npos) {
						g_microphone = a_line.substr(23);
					} else if (a_line.find("not available") != std::string::npos || a_line.find("no audio input") != std::string::npos || a_line.find("did not load") != std::string::npos ||
							   a_line.find("no recognition context") != std::string::npos) {
						g_problem = a_line.substr(a_line.find(':') + 2);
					}
				});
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
		std::vector<recog::Phrase> g_extraPhrases;  // shouts and powers (refresh_extras)
		std::vector<std::string>   g_extraLines;    // the same for the MCM: "key|name|kind|phrase; phrase"
		std::uint64_t              g_extraSignature = 0;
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
				// one ordinary word: room noise is easily forced onto it, so it waits for the finished
				// result and needs the command certainty (below, on_heard)
				phrases.push_back({ "stop", word, false, false, false, true });
			}
			{
				// a deregistered spell is not listened for at all: not its incantation, its name or
				// the player's own phrases for it
				std::scoped_lock lock(g_phraseLock);
				for (const auto* list : { &g_spellPhrases, &g_boundPhrases, &g_extraPhrases }) {
					for (const auto& phrase : *list) {
						// shouts and powers switched off as a group take the player's phrases for them too
						// and with "only chosen" on, the ones not chosen (0.12.0)
						if ((!g_set.shouts && phrase.key.starts_with("shout:")) || (!g_set.powers && phrase.key.starts_with("power:")) || api::held_back(phrase.key)) {
							continue;
						}
						// a spell's name, taken off by the player (its incantation and their phrases stay)
						if (list == &g_spellPhrases && !phrase.chanted && api::name_off(incant::lower(phrase.key))) {
							continue;
						}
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
			// 0.12.0: the prediction overlay's tree, from the same list (one main-thread rebuild at a time)
			static std::atomic<bool> treeQueued = false;
			if (!treeQueued.exchange(true)) {
				if (auto* tasks = SKSE::GetTaskInterface()) {
					tasks->AddTask([] {
						treeQueued = false;
						std::vector<std::string> mods;
						for (const auto& [id, words] : api::modifiers()) {
							mods.push_back(words);
						}
						predict::set_vocabulary(spoken(), std::move(mods));
					});
				} else {
					treeQueued = false;
				}
			}
			{
				std::scoped_lock lock(g_statusLock);
				g_phraseCount = phrases.size();
			}
			recog::set_phrases(std::move(phrases));
		}

		// "Skyrim.esm|0x013E07" for any form from a plugin ("" for one made in game)
		std::string form_key(const RE::TESForm* a_form)
		{
			const auto* file = a_form ? a_form->GetFile(0) : nullptr;
			if (!file) {
				return {};
			}
			return std::format("{}|0x{:06X}", file->GetFilename(), a_form->GetFormID() & (file->IsLight() ? 0xFFF : 0xFFFFFF));
		}

		RE::TESForm* form_from_key(const std::string& a_key)
		{
			const auto id = resolve(a_key);
			return id ? RE::TESForm::LookupByID(id) : nullptr;
		}

		// how many of a shout's words the player can use: each word known and unlocked (a dragon soul
		// spent on it), in order
		int unlocked_words(const RE::TESShout* a_shout)
		{
			int n = 0;
			for (const auto& variation : a_shout->variations) {
				const auto* word = variation.word;
				if (!word || !variation.spell || !(word->GetFormFlags() & RE::TESForm::RecordFlags::kUnlocked)) {
					break;
				}
				++n;
			}
			return n;
		}

		Named named(const std::string& a_key)
		{
			Named out;
			if (a_key.starts_with("shout:")) {
				auto       rest = a_key.substr(6);
				int        level = 0;
				const auto hash = rest.rfind('#');
				if (hash != std::string::npos) {
					level = std::atoi(rest.c_str() + hash + 1);
					rest = rest.substr(0, hash);
				}
				auto* shout = form_from_key(rest);
				out.shout = shout ? shout->As<RE::TESShout>() : nullptr;
				if (!out.shout) {
					return out;
				}
				const int usable = unlocked_words(out.shout);
				level = level <= 0 ? usable : (std::min)(level, usable);
				if (level <= 0) {
					return out;
				}
				const auto& variation = out.shout->variations[level - 1];
				out.kind = What::kShout;
				out.level = level;
				out.spell = variation.spell;
				out.recovery = variation.recoveryTime;
				out.name = out.shout->GetName() && *out.shout->GetName() ? out.shout->GetName() : "a shout";
				for (int i = 0; i < level; ++i) {
					const auto* word = out.shout->variations[i].word;
					out.name += i == 0 ? " (" : " ";
					out.name += word && word->GetName() ? word->GetName() : "?";
				}
				out.name += ")";
				return out;
			}
			const bool power = a_key.starts_with("power:");
			RE::FormID id = 0;
			if (!power) {
				std::scoped_lock lock(g_lock);
				if (const auto it = g_spellOf.find(a_key); it != g_spellOf.end()) {
					id = it->second;
				}
			}
			if (!id) {
				id = resolve(power ? a_key.substr(6) : a_key);
			}
			out.spell = id ? RE::TESForm::LookupByID<RE::SpellItem>(id) : nullptr;
			if (out.spell) {
				const auto type = out.spell->GetSpellType();
				out.kind = type == RE::MagicSystem::SpellType::kPower ? What::kPower : type == RE::MagicSystem::SpellType::kLesserPower ? What::kLesserPower : What::kSpell;
				out.name = out.spell->GetName() ? out.spell->GetName() : "";
			}
			return out;
		}

		// the player's shouts and powers, as the phrases they answer to (main thread). Rebuilt when
		// what the player has, or the settings, changed since last time (a_always: anyway).
		void refresh_extras(bool a_always)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return;
			}
			std::vector<RE::TESShout*>  shouts;
			std::vector<RE::SpellItem*> powers;
			const auto                  add_list = [&](RE::TESSpellList::SpellData* a_list) {
                if (!a_list) {
                    return;
                }
                for (std::uint32_t i = 0; i < a_list->numShouts; ++i) {
                    if (auto* shout = a_list->shouts[i]; shout && std::ranges::find(shouts, shout) == shouts.end()) {
                        shouts.push_back(shout);
                    }
                }
                for (std::uint32_t i = 0; i < a_list->numSpells; ++i) {
                    if (auto* spell = a_list->spells[i]; spell && std::ranges::find(powers, spell) == powers.end()) {
                        powers.push_back(spell);
                    }
                }
			};
			if (auto* npc = player->GetActorBase()) {
				add_list(npc->actorEffects);
			}
			if (auto* race = player->GetRace()) {
				add_list(race->actorEffects);
			}
			for (auto* spell : player->GetActorRuntimeData().addedSpells) {
				if (spell && std::ranges::find(powers, spell) == powers.end()) {
					powers.push_back(spell);
				}
			}
			std::erase_if(powers, [](const RE::SpellItem* s) {
				const auto type = s->GetSpellType();
				if (type != RE::MagicSystem::SpellType::kPower && type != RE::MagicSystem::SpellType::kLesserPower) {
					return true;
				}
				// Voice Casting's own Voice of the Arcane: saying its name would only pause listening
				const auto* file = s->GetFile(0);
				return !s->GetName() || !*s->GetName() || (file && std::string_view(file->GetFilename()) == "VoiceCasting.esp");
			});

			// what all of that comes to, so nothing is rebuilt when nothing changed
			std::uint64_t sig = 1469598103934665603ull;
			const auto    mix = [&](std::uint64_t a_value) { sig = (sig ^ a_value) * 1099511628211ull; };
			mix(g_set.shouts);
			mix(g_set.dragonWords);
			mix(g_set.englishWords);
			mix(g_set.shoutNames);
			mix(g_set.powers);
			for (const auto* shout : shouts) {
				mix(shout->GetFormID());
				mix(static_cast<std::uint64_t>(unlocked_words(shout)));
			}
			for (const auto* power : powers) {
				mix(power->GetFormID());
			}
			for (const auto* shout : shouts) {
				mix(api::is_registered(incant::lower("shout:" + form_key(shout))));
			}
			for (const auto* power : powers) {
				mix(api::is_registered(incant::lower("power:" + form_key(power))));
			}
			// 0.12.0: chosen ones, and whether only those answer
			for (const auto* shout : shouts) {
				mix(api::held_back("shout:" + form_key(shout)) | (api::chosen("shout:" + form_key(shout)) << 1));
			}
			for (const auto* power : powers) {
				mix(api::held_back("power:" + form_key(power)) | (api::chosen("power:" + form_key(power)) << 1));
			}
			if (!a_always && sig == g_extraSignature) {
				return;
			}
			g_extraSignature = sig;

			std::vector<recog::Phrase> phrases;
			std::vector<std::string>   lines;
			const auto                 clean = [](const std::string& a_text) {
				// the recogniser's words: plain letters, apostrophes and spaces. Accented letters become
				// plain ones ("Dáh" -> "Dah"), whether the name is UTF-8 or the game's Windows-1252; a
				// mod's renamed word would otherwise lose its vowel ("D", 0.10.3)
				// each letter's plain form ('\0': none): U+00C0..00FF, then U+0100..017F (macrons and the like)
				static constexpr char kLatin1[] = "AAAAAAACEEEEIIII" "DNOOOOO\0OUUUUYTs" "aaaaaaaceeeeiiii" "dnooooo\0ouuuuyty";
				static constexpr char kExtA[] = "AaAaAaCcCcCcCcDd" "DdEeEeEeEeEeGgGg" "GgGgHhHhIiIiIiIi" "IiIiJjKkkLlLlLlL"
				                                "lLlNnNnNnnNnOoOo" "OoOoRrRrRrSsSsSs" "SsTtTtTtUuUuUuUu" "UuUuWwYyYZzZzZzs";
				const auto plain = [](unsigned a_code) {
					const char c = a_code >= 0xC0 && a_code <= 0xFF ? kLatin1[a_code - 0xC0] : a_code >= 0x100 && a_code <= 0x17F ? kExtA[a_code - 0x100] : '\0';
					return c ? c : ' ';
				};
				const auto byte = [&](std::size_t a_at) { return static_cast<unsigned char>(a_text[a_at]); };
				const auto cont = [&](std::size_t a_at) { return a_at < a_text.size() && (byte(a_at) & 0xC0) == 0x80; };
				std::string out;
				for (std::size_t i = 0; i < a_text.size(); ++i) {
					const auto c = byte(i);
					if (c < 0x80) {
						out += std::isalpha(c) || c == '\'' ? static_cast<char>(c) : ' ';
					} else if (c >= 0xC2 && c <= 0xDF && cont(i + 1)) {
						out += plain(((c & 0x1Fu) << 6) | (byte(++i) & 0x3Fu));  // a two-byte UTF-8 letter
					} else if (c >= 0xE0 && cont(i + 1)) {
						while (cont(i + 1)) {
							++i;  // a longer UTF-8 character: no plain letter
						}
						out += ' ';
					} else {
						out += c >= 0xC0 ? plain(c) : ' ';  // Windows-1252, the game's own encoding
					}
				}
				return out;
			};
			for (auto* shout : shouts) {
				const int usable = unlocked_words(shout);
				const auto key = form_key(shout);
				if (usable <= 0 || key.empty()) {
					continue;
				}
				std::string said;
				if (g_set.shouts && api::is_registered(incant::lower("shout:" + key)) && !api::held_back("shout:" + key)) {
					std::string dragon, english;
					for (int level = 1; level <= usable; ++level) {
						const auto* word = shout->variations[level - 1].word;
						dragon += (dragon.empty() ? "" : " ") + clean(word->GetName() ? word->GetName() : "");
						english += (english.empty() ? "" : " ") + clean(word->translation.c_str());
						const auto levelKey = std::format("shout:{}#{}", key, level);
						if (g_set.dragonWords) {
							// "fus" alone may be the start of "fus ro": the recogniser lets a running guess
							// through only for the longest, so every strength is heard as said
							// one word ("tiid") is short enough for noise to be forced onto it: it waits
							// for the finished result, and its certainty must reach the command bar
							phrases.push_back({ levelKey, dragon, false, false, true, level == 1 });
							said += (said.empty() ? "" : "; ") + dragon;
						}
						if (g_set.englishWords && !english.empty()) {
							phrases.push_back({ levelKey, english, false, false, false, true });
							said += (said.empty() ? "" : "; ") + english;
						}
					}
					if (g_set.shoutNames && shout->GetName() && *shout->GetName()) {
						// the shout's name: the strongest the player has
						phrases.push_back({ "shout:" + key, clean(shout->GetName()), false, false, false, true });
						said += (said.empty() ? "" : "; ") + std::string(shout->GetName());
					}
				}
				lines.push_back(std::format("shout:{}|{}|shout|{}|{}", key, shout->GetName() ? shout->GetName() : "", api::player_off(incant::lower("shout:" + key)) ? "vc_off" : "vc_on", said));
			}
			for (auto* power : powers) {
				const auto key = form_key(power);
				if (key.empty()) {
					continue;
				}
				std::string said;
				if (g_set.powers && api::is_registered(incant::lower("power:" + key)) && !api::held_back("power:" + key)) {
					phrases.push_back({ "power:" + key, clean(power->GetName()), false, false, false, true });
					said = power->GetName();
				}
				const bool lesser = power->GetSpellType() == RE::MagicSystem::SpellType::kLesserPower;
				lines.push_back(std::format("power:{}|{}|{}|{}|{}", key, power->GetName(), lesser ? "lesser power" : "power", api::player_off(incant::lower("power:" + key)) ? "vc_off" : "vc_on", said));
			}
			{
				std::scoped_lock lock(g_phraseLock);
				g_extraPhrases = std::move(phrases);
				g_extraLines = std::move(lines);
			}
			publish();
		}

		// Linked casts (see Family): the player's instant caster is how Papyrus's Spell.Cast casts
		struct CastHook
		{
			static void thunk(RE::MagicCaster* a_this, RE::MagicItem* a_spell, bool a_noHitEffectArt, RE::TESObjectREFR* a_target, float a_effectiveness, bool a_hostileOnly, float a_magnitudeOverride,
				RE::Actor* a_blame)
			{
				if (!g_ownCast && a_spell && a_this) {
					if (auto* spell = a_spell->As<RE::SpellItem>()) {
						Family family;
						{
							std::scoped_lock lock(g_familyLock);
							family = g_family;
						}
						auto* player = RE::PlayerCharacter::GetSingleton();
						if (family.spell && Clock::now() <= family.until && player && a_this->GetCasterAsActor() == player && spell->GetFormID() != family.spell && family.file &&
							spell->GetFile(0) == family.file && !player->HasSpell(spell)) {
							auto* copy = shaped(spell, family.magnitude, family.duration, family.area);
							if (copy != spell) {
								logs::info("linked cast: {} ({:08X}), cast by the shaped spell's scripts, is shaped alike", spell->GetName(), spell->GetFormID());
								a_spell = copy;
							}
						}
					}
				}
				func(a_this, a_spell, a_noHitEffectArt, a_target, a_effectiveness, a_hostileOnly, a_magnitudeOverride, a_blame);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	void install_hooks()
	{
		REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE_ActorMagicCaster[0] };
		CastHook::func = vtable.write_vfunc(1, CastHook::thunk);
		logs::info("linked casts: watching the player's instant caster");
	}

	void set_setting(const std::string& a_name, float a_value)
	{
		const bool on = a_value != 0.0f;
		const auto name = incant::lower(a_name);
		std::atomic<bool>* flag = name == "listenpaused" ? &g_set.listenPaused :
		                          name == "listenunfocused" ? &g_set.listenUnfocused :
		                          name == "shouts" ? &g_set.shouts :
		                          name == "dragonwords" ? &g_set.dragonWords :
		                          name == "englishwords" ? &g_set.englishWords :
		                          name == "shoutnames" ? &g_set.shoutNames :
		                          name == "shoutcooldown" ? &g_set.shoutCooldown :
		                          name == "powers" ? &g_set.powers :
		                          name == "powercooldown" ? &g_set.powerCooldown :
		                          name == "linkedcasts" ? &g_set.linkedCasts :
		                                                  nullptr;
		if (!flag) {
			logs::warn("setting \"{}\" is unknown", a_name);
			return;
		}
		if (flag->exchange(on) != on) {
			logs::info("setting {} = {}", a_name, on);
			const bool group = flag == &g_set.shouts || flag == &g_set.powers;
			SKSE::GetTaskInterface()->AddTask([group] {
				refresh_extras(group);  // a group's bound phrases follow it (publish)
			});
		}
	}

	std::vector<Spoken> spoken()
	{
		refresh_extras(false);
		std::vector<Spoken> out;
		std::scoped_lock    lock(g_phraseLock);
		// the shouts' and powers' names, from their lines: "shout:Skyrim.esm|0x013e07|Unrelenting Force|..."
		std::unordered_map<std::string, std::string> extraNames;
		for (const auto& line : g_extraLines) {
			const auto a = line.find('|');
			const auto b = a == std::string::npos ? a : line.find('|', a + 1);
			const auto c = b == std::string::npos ? b : line.find('|', b + 1);
			if (c != std::string::npos) {
				extraNames[incant::lower(line.substr(0, b))] = line.substr(b + 1, c - b - 1);
			}
		}
		for (const auto* list : { &g_spellPhrases, &g_boundPhrases, &g_extraPhrases }) {
			for (const auto& phrase : *list) {
				const auto key = incant::lower(phrase.key);
				// as publish() does: what is not listened for is not trained
				if ((!g_set.shouts && key.starts_with("shout:")) || (!g_set.powers && key.starts_with("power:")) || api::held_back(key) || !api::is_registered(key)) {
					continue;
				}
				if (list == &g_spellPhrases && !phrase.chanted && api::name_off(key)) {
					continue;
				}
				Spoken s;
				s.key = phrase.key;
				s.text = phrase.text;
				s.kind = list == &g_boundPhrases ? "phrase" : list == &g_spellPhrases ? (phrase.chanted ? "incantation" : "name") : key.starts_with("shout:") ? "shout" : "power";
				s.words = !phrase.chanted && !phrase.dragon;
				if (const auto it = extraNames.find(key); it != extraNames.end()) {
					s.label = it->second;
				} else if (auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(resolve(phrase.key))) {
					s.label = name_of(spell, phrase.key);
				} else {
					s.label = phrase.key;
				}
				out.push_back(std::move(s));
			}
		}
		return out;
	}

	std::string label_of(const std::string& a_key)
	{
		if (a_key.empty()) {
			return {};
		}
		if (a_key == "stop") {
			return "the stop word";
		}
		for (const auto& s : spoken()) {
			if (incant::lower(s.key) == incant::lower(a_key)) {
				return s.label;
			}
		}
		auto* spell = RE::TESForm::LookupByID<RE::SpellItem>(resolve(a_key));
		return spell ? name_of(spell, a_key) : a_key;
	}

	void trial(bool a_on, const std::string& a_feedback, unsigned a_timeout_ms)
	{
		ensure_started();
		recog::trial(a_on, a_feedback, a_timeout_ms);
	}

	std::vector<std::string> extra_lines()
	{
		refresh_extras(false);
		std::scoped_lock lock(g_phraseLock);
		return g_extraLines;
	}

	std::string status()
	{
		std::scoped_lock lock(g_statusLock);
		std::string      out;
		out += "Recogniser: " + (g_engine.empty() ? std::string("not started yet") : g_engine) + "\n";
		out += "Microphone: " + (g_microphone.empty() ? std::string("not opened yet") : g_microphone) + "\n";
		if (!g_problem.empty()) {
			out += "Problem: " + g_problem + "\n";
		}
		out += std::format("Cast mode: {}\n", g_listening ? (g_paused ? "on, waiting (game paused or in the background)" : "on, listening") : "off (the microphone is closed)");
		out += std::format("Phrases listened for: {}\n", g_phraseCount);
		out += "Last heard: " + (g_lastHeard.empty() ? std::string("nothing yet") : g_lastHeard);
		return out;
	}

	void refresh_phrases()
	{
		publish();
		// shouts and powers too: one switched off or on changes their phrases (refresh_extras sees it)
		if (auto* tasks = SKSE::GetTaskInterface()) {
			tasks->AddTask([] { refresh_extras(false); });
		}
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
		// shouts and powers ride along with every spell list (cast mode starting, a spell learned)
		SKSE::GetTaskInterface()->AddTask([] { refresh_extras(false); });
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
		options.modifier_alone = api::modifier_hold() > 0.0f;
		options.sit_ms = static_cast<int>(runes::sit_seconds() * 1000.0f);  // 0.17.0
		g_waiting = options.wait_for_end;
		recog::set_options(options);
	}

	void set_listening(bool a_listening)
	{
		ensure_started();
		const bool was = g_listening.exchange(a_listening);
		g_paused = should_pause();
		predict::state(a_listening, g_paused);
		recog::set_listening(a_listening && !g_paused);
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
