#include "runes.h"

#include "api.h"
#include "listen.h"
#include "page.h"

#include <cmath>
#include <cstdlib>
#include <random>
#include <set>

namespace runes
{
	namespace
	{
		using json = nlohmann::json;
		using Clock = std::chrono::steady_clock;

		constexpr auto kFile = "Data/SKSE/Plugins/VoiceCasting/Runes.json";
		constexpr auto kOwner = "Voice Casting";
		constexpr auto kPage = "Spell Runes";
		constexpr auto kPhraseQuiet = 4s;  // no guess for this long: the phrase was dropped

		// ---- the mishaps ----
		struct Mishap
		{
			std::string           id;
			std::string           name;
			double                weight = 0.0;  // the default, until the player sets it
			VoiceCastingAPI::Hook hook = nullptr;
			void*                 user = nullptr;
			bool                  builtin = false;
			std::string           help;
		};

		std::vector<Mishap> builtins()
		{
			return {
				{ "fizzle", "Fizzle", 40.0, nullptr, nullptr, true, "Nothing happens: the spell is lost." },
				{ "drain", "Magicka drain", 20.0, nullptr, nullptr, true, "The spell is lost and part of its cost is drained anyway (Magicka drained, below)." },
				{ "backlash", "Backlash", 15.0, nullptr, nullptr, true,
					"The broken words burn you: health lost, as a share of the spell's cost (Backlash, below). Never lethal." },
				{ "stagger", "Stagger", 10.0, nullptr, nullptr, true, "The spell's force knocks you off balance." },
				{ "wild", "Wild cast", 10.0, nullptr, nullptr, true, "Another spell you know, of the same school, goes off instead, at no cost." },
				{ "misdirect", "Misdirected", 5.0, nullptr, nullptr, true,
					"The spell goes off, but at you (aimed and touch spells; others fizzle). The hostile ones hurt." },
				{ "tonguetied", "Tongue-tied", 10.0, nullptr, nullptr, true, "You cannot voice-cast at all for a few seconds (Tongue-tied for, below)." },
			};
		}

		// ---- Runes.json ----
		constexpr int kSettingsVersion = 3;  // 0.18.0: the scripts are Metamagic's lettering list (old numbers moved)  // 0.15.0: new defaults (on, breakable, weaker words, a shared pool)

		struct Settings
		{
			bool          enabled = true;
			int           script = 2;  // 0.18.0, Metamagic's lettering: 0 Normal, 1 Bold, 2 Dragon, 3 Daedric, 4 Falmer, 5 Dwemer,
			                           // 6 Mage, 7 Handwritten, 8 Book; 9 a font of your own
			int           layout = 0;  // 0.15.0: 0 a circle around you, 1 a line over your head
			double        radius = 70.0;      // the circle's, game units
			double        ringHeight = 90.0;  // over your feet
			double        spin = 20.0;        // degrees a second
			int           slots = 10;         // runes a full turn holds
			bool          ghosts = true;
			bool          keep = true;        // 0.16.0: words read or held for a cast stay up until it is cast
			bool          sit = true;         // 0.17.0: a phrase may stop part way and be finished by the next
			double        sitFor = 6.0;       // seconds it waits
			std::uint32_t color = 0xE8F4FF;   // spoken words
			std::uint32_t ghost = 0x9AA3AD;   // words still to come
			std::uint32_t broken = 0xFF5A3C;  // a breaking rune
			double        scale = 1.0;
			double        opacity = 0.9;
			double        height = 30.0;  // game units above the head
			double        fx = 0.5;       // where they hang in first person, fractions of the screen
			double        fy = 0.3;
			double        hold = 1.5;  // seconds the finished phrase stays

			bool   damage = true;
			int    measure = 0;  // 0 health lost, 1 hits taken, 2 both
			bool   incoming = false;  // 0.15.0: a hit's damage before armor and blocking
			double hitDamage = 10.0;
			double multiplier = 1.0;
			double base = 5.0;      // a word's toughness: base + perSkill x skill (0 or less: words break as they are said)
			double perSkill = 0.25;
			int    skill = 0;       // 0 best magic school, 1 the five schools' average, 2 none, 3 their sum,
			                        // 4..8 Alteration, Conjuration, Destruction, Illusion, Restoration (0.15.0)
			int    target = 5;      // 0 the newest word, 1 the oldest, 2 a random one, 3 split, 4 every word, 5 shared pool,
			                        // 6 where you are hit (0.15.0)
			bool   carry = false;   // what breaks a word goes on to the next
			bool   leftovers = true;
			bool   mishapCast = false;     // 0.18.0: a broken word sets off a mishap, and the spell still goes off
			bool   mishapOnBreak = false;  // 0.18.0: the mishap comes as a word breaks
			bool   finishedBreak = false;  // 0.18.0: a finished spell's runes can still be broken (a mishap)
			std::map<std::string, double> weights;  // by mishap id (unset: its default)
			double drain = 50.0;     // % of the cost
			double backlash = 25.0;  // % of the cost, as health
			double tied = 4.0;       // seconds
			bool   notify = true;
		};

		struct Word
		{
			std::string text;
			double      hp = 0.0;
			double      max = 0.0;
			bool        broken = false;
		};

		std::mutex          g_lock;
		Settings            g_set;
		std::vector<Mishap> g_mishaps = builtins();  // built-ins first, then the registered ones
		std::vector<Word>   g_words;                  // the phrase being said
		bool                g_active = false;
		bool                g_waitAfter = false;  // an early result: the guesses until its after-early are the same phrase
		Clock::time_point   g_lastGuess{};
		Clock::time_point   g_endedAt{};
		double              g_pool = 0.0;        // the shared pool's damage so far
		float               g_lastHealth = -1.0f;
		double              g_skill = 0.0;  // the player's, as the settings measure it (main thread keeps it current)
		Clock::time_point   g_tiedUntil{};
		std::string         g_lastPos;
		std::mt19937        g_random{ std::random_device{}() };
		std::map<std::string, std::pair<double, double>> g_severity;  // 0.14.0: mishap id -> the severities it may happen at
		std::map<std::string, std::string>               g_descriptions;  // 0.15.0: mishap id -> its description
		double            g_absorbed = 0.0;   // 0.15.0: damage armor and blocking took from hits, this phrase
		double            g_hitAngle = 0.0;   // 0.15.0: where the last hit came from, degrees clockwise from your front
		Clock::time_point g_hitAt{};
		Clock::time_point g_phraseStart{};    // the circle turns from here
		// 0.16.0/0.17.0: runes kept up until they are used, before the phrase's on the circle
		enum class KeptKind
		{
			kLine,      // a recitation's line read
			kModifier,  // modifier words held for the next cast
			kPart,      // a phrase stopped part way, waiting to be finished
		};
		struct Kept
		{
			KeptKind          kind;
			std::string       id;  // the recitation's or the modifier's
			int               chunk = -1;
			std::vector<Word> words;
			Clock::time_point until = (Clock::time_point::max)();
			bool              dead = false;  // broke: shown broken a moment, then gone
			Clock::time_point deadAt{};
		};
		std::vector<Kept>     g_kept;
		std::vector<Word>     g_lastEnded;   // the last phrase's runes, wounds and all (a line or modifiers kept from it)
		std::set<std::string> g_brokenMods;  // held modifiers whose runes broke
		api::Context        g_lastMishap;                          // 0.14.0: the last "mishap" event's values

		// 0.14.0: how bad a failed cast is, 0 to 2: how much magicka went in, how hard the spell
		// was (and how far beyond the caster), and how much of it broke
		double severity_of(double a_magicka, double a_difficulty, double a_skill, int a_broken, int a_total)
		{
			const double share = a_total > 0 ? static_cast<double>(a_broken) / a_total : 1.0;
			const double s = 0.4 * (std::min)(a_magicka / 200.0, 1.5) + 0.35 * a_difficulty / 100.0 + 0.25 * share +
			                 0.5 * (std::max)(0.0, a_difficulty - a_skill) / 100.0;
			return std::clamp(s, 0.0, 2.0);
		}
		std::atomic<bool>   g_ticking{ false };

		std::string hex(std::uint32_t a_color) { return std::format("#{:06X}", a_color & 0xFFFFFF); }

		std::uint32_t parse_color(const json& a_value, std::uint32_t a_fallback)
		{
			if (!a_value.is_string()) {
				return a_fallback;
			}
			auto text = a_value.get<std::string>();
			if (!text.empty() && text[0] == '#') {
				text.erase(0, 1);
			}
			char*      end = nullptr;
			const auto n = std::strtoul(text.c_str(), &end, 16);
			return end && *end == '\0' && !text.empty() ? static_cast<std::uint32_t>(n & 0xFFFFFF) : a_fallback;
		}

		json settings_json(const Settings& s)
		{
			json weights = json::object();
			for (const auto& [id, w] : s.weights) {
				weights[id] = w;
			}
			return { { "version", kSettingsVersion }, { "enabled", s.enabled }, { "script", s.script }, { "layout", s.layout }, { "radius", s.radius },
				{ "ringHeight", s.ringHeight }, { "spin", s.spin }, { "slots", s.slots }, { "incoming", s.incoming }, { "ghosts", s.ghosts }, { "keep", s.keep }, { "sit", s.sit }, { "sitFor", s.sitFor }, { "color", hex(s.color) }, { "ghost", hex(s.ghost) }, { "broken", hex(s.broken) },
				{ "scale", s.scale }, { "opacity", s.opacity }, { "height", s.height }, { "fx", s.fx }, { "fy", s.fy }, { "hold", s.hold }, { "damage", s.damage },
				{ "measure", s.measure }, { "hitDamage", s.hitDamage }, { "multiplier", s.multiplier }, { "base", s.base }, { "perSkill", s.perSkill }, { "skill", s.skill },
				{ "target", s.target }, { "carry", s.carry }, { "leftovers", s.leftovers }, { "mishapCast", s.mishapCast }, { "mishapOnBreak", s.mishapOnBreak }, { "finishedBreak", s.finishedBreak }, { "weights", weights }, { "drain", s.drain }, { "backlash", s.backlash },
				{ "tied", s.tied }, { "notify", s.notify } };
		}

		void clamp(Settings& s)
		{
			s.script = std::clamp(s.script, 0, 9);
			s.layout = std::clamp(s.layout, 0, 1);
			s.radius = std::clamp(s.radius, 20.0, 300.0);
			s.ringHeight = std::clamp(s.ringHeight, 0.0, 250.0);
			s.spin = std::clamp(s.spin, -180.0, 180.0);
			s.slots = std::clamp(s.slots, 3, 24);
			s.sitFor = std::clamp(s.sitFor, 1.0, 60.0);
			s.scale = std::clamp(s.scale, 0.4, 3.0);
			s.opacity = std::clamp(s.opacity, 0.2, 1.0);
			s.height = std::clamp(s.height, -40.0, 120.0);
			s.fx = std::clamp(s.fx, 0.02, 0.98);
			s.fy = std::clamp(s.fy, 0.02, 0.98);
			s.hold = std::clamp(s.hold, 0.0, 10.0);
			s.measure = std::clamp(s.measure, 0, 2);
			s.hitDamage = std::clamp(s.hitDamage, 0.0, 500.0);
			s.multiplier = std::clamp(s.multiplier, 0.0, 10.0);
			s.base = std::clamp(s.base, -1000.0, 1000.0);
			s.perSkill = std::clamp(s.perSkill, 0.0, 20.0);
			s.skill = std::clamp(s.skill, 0, 8);
			s.target = std::clamp(s.target, 0, 6);
			for (auto& [id, w] : s.weights) {
				w = std::clamp(w, 0.0, 100.0);
			}
			s.drain = std::clamp(s.drain, 0.0, 200.0);
			s.backlash = std::clamp(s.backlash, 0.0, 200.0);
			s.tied = std::clamp(s.tied, 0.0, 60.0);
		}

		Settings read_file()
		{
			Settings      s;
			std::ifstream in(kFile);
			if (!in) {
				return s;
			}
			try {
				const auto j = json::parse(in, nullptr, true, true);
				s.enabled = j.value("enabled", s.enabled);
				s.script = j.value("script", s.script);
				s.layout = j.value("layout", s.layout);
				s.radius = j.value("radius", s.radius);
				s.ringHeight = j.value("ringHeight", s.ringHeight);
				s.spin = j.value("spin", s.spin);
				s.slots = j.value("slots", s.slots);
				s.incoming = j.value("incoming", s.incoming);
				s.ghosts = j.value("ghosts", s.ghosts);
				s.keep = j.value("keep", s.keep);
				s.sit = j.value("sit", s.sit);
				s.sitFor = j.value("sitFor", s.sitFor);
				s.color = parse_color(j.value("color", json{}), s.color);
				s.ghost = parse_color(j.value("ghost", json{}), s.ghost);
				s.broken = parse_color(j.value("broken", json{}), s.broken);
				s.scale = j.value("scale", s.scale);
				s.opacity = j.value("opacity", s.opacity);
				s.height = j.value("height", s.height);
				s.fx = j.value("fx", s.fx);
				s.fy = j.value("fy", s.fy);
				s.hold = j.value("hold", s.hold);
				s.damage = j.value("damage", s.damage);
				s.measure = j.value("measure", s.measure);
				s.hitDamage = j.value("hitDamage", s.hitDamage);
				s.multiplier = j.value("multiplier", s.multiplier);
				s.base = j.value("base", s.base);
				s.perSkill = j.value("perSkill", s.perSkill);
				s.skill = j.value("skill", s.skill);
				s.target = j.value("target", s.target);
				s.carry = j.value("carry", s.carry);
				s.leftovers = j.value("leftovers", s.leftovers);
				s.mishapCast = j.value("mishapCast", s.mishapCast);
				s.mishapOnBreak = j.value("mishapOnBreak", s.mishapOnBreak);
				s.finishedBreak = j.value("finishedBreak", s.finishedBreak);
				if (const auto w = j.find("weights"); w != j.end() && w->is_object()) {
					for (const auto& [id, value] : w->items()) {
						if (value.is_number()) {
							s.weights[id] = value.get<double>();
						}
					}
				}
				s.drain = j.value("drain", s.drain);
				s.backlash = j.value("backlash", s.backlash);
				s.tied = j.value("tied", s.tied);
				s.notify = j.value("notify", s.notify);
				if (j.value("version", 1) < 3) {
					// 0.18.0: plain 0, claw marks 1, mage 2, own font 3, Oblivion 4 -> Metamagic's order
					constexpr int kOld[] = { 0, 2, 6, 9, 3 };
					const int     old = j.value("script", 1);
					s.script = old >= 0 && old < 5 ? kOld[old] : 2;
				}
				if (j.value("version", 1) < 2) {
					// 0.15.0: a file from 0.13/0.14 holds every setting, the old defaults too; those
					// that are still the old defaults take the new ones
					if (!j.value("enabled", false)) s.enabled = true;
					if (!j.value("damage", false)) s.damage = true;
					if (j.value("target", 0) == 0) s.target = 5;
					if (j.value("base", 25.0) == 25.0) s.base = 5.0;
					if (j.value("perSkill", 0.75) == 0.75) s.perSkill = 0.25;
				}
			} catch (const std::exception& e) {
				logs::warn("runes: {} could not be read ({}); using the defaults", kFile, e.what());
			}
			clamp(s);
			return s;
		}

		void write_file(const Settings& s)
		{
			std::error_code ec;
			std::filesystem::create_directories(std::filesystem::path(kFile).parent_path(), ec);
			std::ofstream out(kFile, std::ios::trunc);
			if (!out) {
				logs::warn("runes: {} could not be written", kFile);
				return;
			}
			out << settings_json(s).dump(1, '\t') << "\n";
		}

		Settings current()
		{
			std::scoped_lock lock(g_lock);
			return g_set;
		}

		double weight_of(const Settings& s, const Mishap& m)
		{
			const auto it = s.weights.find(m.id);
			return it != s.weights.end() ? it->second : m.weight;
		}

		// ---- to the overlay ----
		void send_settings()
		{
			json s;
			{
				std::scoped_lock lock(g_lock);
				s = settings_json(g_set);
			}
			page::overlay({ { "kind", "vc_rune_settings" }, { "s", std::move(s) } });
		}

		// under g_lock: the kept runes (k), then the phrase's when a_phrase
		json word_json(const Word& w, bool a_kept)
		{
			json j{ { "t", w.text }, { "h", w.max > 0.0 ? std::clamp(w.hp / w.max, 0.0, 1.0) : 1.0 }, { "b", w.broken } };
			if (a_kept) {
				j["k"] = 1;
			}
			return j;
		}
		json words_json(bool a_phrase = true)
		{
			json words = json::array();
			for (const auto& k : g_kept) {
				for (const auto& w : k.words) {
					words.push_back(word_json(w, true));
				}
			}
			if (a_phrase) {
				for (const auto& w : g_words) {
					words.push_back(word_json(w, false));
				}
			}
			return words;
		}
		// 0.18.0: a finished phrase's runes, still on screen, that can still be hurt
		bool finished_up()
		{
			return !g_active && g_set.finishedBreak && !g_words.empty() && Clock::now() - g_endedAt < std::chrono::duration<double>(g_set.hold);
		}
		// every rune that can be hurt, in the overlay's order
		std::vector<Word*> all_words()
		{
			std::vector<Word*> out;
			for (auto& k : g_kept) {
				for (auto& w : k.words) {
					out.push_back(&w);
				}
			}
			if (g_active || finished_up()) {
				for (auto& w : g_words) {
					out.push_back(&w);
				}
			}
			return out;
		}
		bool anything_up() { return g_active || !g_kept.empty() || finished_up(); }

		// a kept group's words, taking the wounds of the last phrase's runes where the words match
		std::vector<Word> kept_words(const std::vector<std::string>& a_texts, double a_tough)
		{
			std::vector<Word> out;
			std::size_t       from = 0;
			for (const auto& t : a_texts) {
				Word w{ t, (std::max)(a_tough, 0.0), (std::max)(a_tough, 0.0), false };
				for (std::size_t i = from; i < g_lastEnded.size(); ++i) {
					if (g_lastEnded[i].text == t) {
						w = g_lastEnded[i];
						from = i + 1;
						break;
					}
				}
				out.push_back(std::move(w));
			}
			return out;
		}
		void send_kept()
		{
			json words;
			{
				std::scoped_lock lock(g_lock);
				words = words_json(false);
			}
			page::overlay({ { "kind", "vc_rune_kept" }, { "words", std::move(words) } });
		}

		void changed(const Settings& a_new)
		{
			{
				std::scoped_lock lock(g_lock);
				g_set = a_new;
			}
			write_file(a_new);
			page::runes_wanted(a_new.enabled);
			hearing::refresh_options();  // 0.17.0: "Let a phrase sit" is the recogniser's
			send_settings();
		}

		// ---- words: plain lowercase words, as the overlay splits them ----
		std::vector<std::string> plain_words(const std::string& a_text)
		{
			std::vector<std::string> out;
			std::string              word;
			for (const char ch : a_text) {
				const auto c = static_cast<unsigned char>(ch);
				if (std::isalpha(c) || ch == '\'') {
					word.push_back(static_cast<char>(std::tolower(c)));
				} else if (std::isspace(c) || ch == '-') {
					if (!word.empty()) {
						out.push_back(std::move(word));
						word.clear();
					}
				}
			}
			if (!word.empty()) {
				out.push_back(std::move(word));
			}
			return out;
		}

		double toughness(const Settings& s) { return s.base + s.perSkill * g_skill; }

		// 0.15.0: the circle. Rune k sits at angle(k) degrees, clockwise from your front.
		double ring_turn(const Settings& s)
		{
			const double t = std::chrono::duration<double>(Clock::now() - g_phraseStart).count();
			return std::fmod(s.spin * t, 360.0);
		}
		double angle_gap(double a, double b)
		{
			double d = std::fmod(std::fabs(a - b), 360.0);
			return d > 180.0 ? 360.0 - d : d;
		}

		// under g_lock: the damage lands; true when a rune broke
		bool hurt(double a_amount, std::vector<int>& a_broke)
		{
			const auto& s = g_set;
			if (!anything_up() || !s.enabled || !s.damage || a_amount <= 0.0) {
				return false;
			}
			// 0.17.0: the kept runes too, first on the circle
			auto             all = all_words();
			std::vector<int> alive;
			for (int i = 0; i < static_cast<int>(all.size()); ++i) {
				if (!all[i]->broken) {
					alive.push_back(i);
				}
			}
			if (alive.empty()) {
				return false;
			}
			auto hit = [&](int a_index, double a_dmg) {
				auto& w = *all[a_index];
				w.hp -= a_dmg;
				if (w.hp <= 0.0 && !w.broken) {
					w.broken = true;
					a_broke.push_back(a_index);
				}
			};
			auto pick = [&]() -> int {
				if (alive.empty()) {
					return -1;
				}
				if (s.target == 1) {
					return alive.front();
				}
				if (s.target == 2) {
					return alive[std::uniform_int_distribution<std::size_t>(0, alive.size() - 1)(g_random)];
				}
				if (s.target == 6 && Clock::now() - g_hitAt < 800ms) {
					// 0.15.0: the rune nearest where the hit came from
					const double turn = ring_turn(s), step0 = 360.0 / s.slots;
					const double step = all.size() * step0 > 360.0 ? 360.0 / all.size() : step0;  // as the overlay closes them up
					int          best = alive.back();
					double       gap = 1e9;
					for (const int i : alive) {
						const double g = angle_gap(turn + step * i, g_hitAngle);
						if (g < gap) {
							gap = g;
							best = i;
						}
					}
					return best;
				}
				return alive.back();  // the newest
			};
			double amount = a_amount;
			switch (s.target) {
			case 3:  // split between them
				for (const int i : alive) {
					hit(i, amount / static_cast<double>(alive.size()));
				}
				break;
			case 4:  // every word takes all of it
				for (const int i : alive) {
					hit(i, amount);
				}
				break;
			case 5:  // a shared pool: when it fills, a random word shatters
				g_pool += amount;
				while (!alive.empty()) {
					const double need = (std::max)(toughness(s), 0.0);
					if (g_pool < need || (need <= 0.0 && g_pool <= 0.0)) {
						break;
					}
					g_pool -= need;
					const auto at = std::uniform_int_distribution<std::size_t>(0, alive.size() - 1)(g_random);
					const int  i = alive[at];
					all[i]->hp = 0.0;
					all[i]->broken = true;
					a_broke.push_back(i);
					alive.erase(alive.begin() + static_cast<std::ptrdiff_t>(at));
				}
				for (const int i : alive) {
					// the pool shows on every rune
					all[i]->hp = (std::max)(0.0, all[i]->max - g_pool);
				}
				break;
			default:  // one word (newest, oldest or random), the rest carrying on when asked
				while (amount > 0.0) {
					const int i = pick();
					if (i < 0) {
						break;
					}
					const double had = all[i]->hp;
					hit(i, amount);
					if (!s.carry || !all[i]->broken) {
						break;
					}
					amount -= (std::max)(had, 0.0);
					std::erase(alive, i);
				}
				break;
			}
			return !a_broke.empty();
		}

		void damage(double a_amount, const char* a_why)
		{
			std::vector<int>                         broke;
			json                                     words;
			std::vector<std::pair<std::string, int>> unread;
			bool                                     phrase, finished = false;
			std::string                              brokeText, heardText;  // 0.18.0: for a mishap now
			int                                      wordsTotal = 0;
			{
				std::scoped_lock lock(g_lock);
				if (!anything_up() || !g_set.enabled || !g_set.damage) {
					return;
				}
				finished = finished_up();
				std::size_t keptCount = 0;
				for (const auto& k : g_kept) {
					keptCount += k.words.size();
				}
				const auto all = all_words();
				hurt(a_amount * g_set.multiplier, broke);
				// 0.18.0: a mishap now: as a word breaks, or a finished spell's rune broke
				bool now = false;
				for (const int i : broke) {
					const bool mine = static_cast<std::size_t>(i) >= keptCount;
					if (g_set.mishapOnBreak || (mine && finished)) {
						now = true;
						brokeText += (brokeText.empty() ? "" : " ") + all[i]->text;
					}
				}
				if (now) {
					for (const auto* w : all) {
						heardText += (heardText.empty() ? "" : " ") + w->text;
					}
					wordsTotal = static_cast<int>(all.size());
				}
				// 0.17.0: a kept rune that broke loses what it holds (a part waiting keeps its broken
				// word: the phrase it finishes is broken)
				for (auto& k : g_kept) {
					if (k.dead || k.kind == KeptKind::kPart || std::ranges::none_of(k.words, [](const Word& w) { return w.broken; })) {
						continue;
					}
					k.dead = true;
					k.deadAt = Clock::now();
					if (k.kind == KeptKind::kLine) {
						unread.emplace_back(k.id, k.chunk);
					} else {
						g_brokenMods.insert(k.id);
						logs::info("runes: the held modifier {} broke", k.id);
					}
				}
				phrase = g_active || finished;
				words = words_json(phrase);
			}
			if (!brokeText.empty()) {
				// a mishap of its own, after this (main thread); measured by a novice spell's cost, as no
				// spell is known yet (or any more)
				const int n = static_cast<int>(std::ranges::count(brokeText, ' ')) + 1;
				SKSE::GetTaskInterface()->AddTask([heardText, brokeText, n, wordsTotal] {
					mishap(nullptr, {}, heardText, {}, brokeText, {}, n, (std::max)(wordsTotal, n), 25.0);
				});
			}
			for (const int i : broke) {
				logs::info("runes: word {} broke ({}, {:.1f} damage)", i + 1, a_why, a_amount);
			}
			for (const auto& [id, chunk] : unread) {
				logs::info("runes: line {} of {} broke; it is no longer read", chunk + 1, id);
				api::unread_chunk(id, chunk);
			}
			page::overlay({ { "kind", finished ? "vc_rune_hurt" : phrase ? "vc_rune_words" : "vc_rune_kept" }, { "words", std::move(words) }, { "broke", broke } });
		}

		// ---- the game side (main thread) ----
		double player_skill(int a_how)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player || a_how == 2) {
				return 0.0;
			}
			auto*                                 av = player->AsActorValueOwner();
			constexpr std::array<RE::ActorValue, 5> schools{ RE::ActorValue::kAlteration, RE::ActorValue::kConjuration, RE::ActorValue::kDestruction,
				RE::ActorValue::kIllusion, RE::ActorValue::kRestoration };
			if (a_how >= 4 && a_how <= 8) {
				return av->GetActorValue(schools[a_how - 4]);  // 0.15.0: one school of your choice
			}
			double best = 0.0, sum = 0.0;
			for (const auto school : schools) {
				const double v = av->GetActorValue(school);
				best = (std::max)(best, v);
				sum += v;
			}
			return a_how == 1 ? sum / 5.0 : a_how == 3 ? sum : best;
		}

		bool first_person()
		{
			auto* camera = RE::PlayerCamera::GetSingleton();
			return camera && camera->IsInFirstPerson();
		}

		// where the runes hang: over the head, on screen ("" while that is behind the camera or in first person)
		std::string screen_position(double a_height)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* camera = RE::Main::WorldRootCamera();
			if (!player || !camera || first_person()) {
				return {};
			}
			auto* root = player->Get3D(false);
			if (!root) {
				return {};
			}
			RE::NiPoint3 at = root->world.translate;
			at.z += 120.0f;
			if (auto* head = root->GetObjectByName("NPC Head [Head]")) {
				at = head->world.translate;
			}
			at.z += static_cast<float>(a_height);
			float x = 0.0f, y = 0.0f, z = 0.0f;
			if (!camera->WorldPtToScreenPt3(at, x, y, z, 1e-5f) || z < 0.0f || x < -0.2f || x > 1.2f || y < -0.2f || y > 1.2f) {
				return {};
			}
			return std::format("{:.3f},{:.3f}", x, 1.0f - y);
		}

		// 0.15.0: the circle around the player, on screen: every 15 degrees (clockwise from their
		// front) a point [x, y, size] or 0 where it is off screen; and its middle
		json ring_points(const Settings& s)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			auto* camera = RE::Main::WorldRootCamera();
			auto* root = player ? player->Get3D(false) : nullptr;
			if (!root || !camera) {
				return {};
			}
			const RE::NiPoint3 eye = camera->world.translate;
			RE::NiPoint3       middle = player->GetPosition();
			middle.z += static_cast<float>(s.ringHeight);
			const double heading = player->GetAngleZ();
			const double reach = (std::max)(1.0f, eye.GetDistance(middle));
			json         pts = json::array();
			for (int i = 0; i < 24; ++i) {
				const double a = heading + (i * 15.0) * std::numbers::pi / 180.0;
				RE::NiPoint3 at = middle;
				at.x += static_cast<float>(std::sin(a) * s.radius);
				at.y += static_cast<float>(std::cos(a) * s.radius);
				float x = 0.0f, y = 0.0f, z = 0.0f;
				if (!camera->WorldPtToScreenPt3(at, x, y, z, 1e-5f) || z < 0.0f) {
					pts.push_back(0);
					continue;
				}
				const double size = std::clamp(reach / (std::max)(1.0f, eye.GetDistance(at)), 0.4, 2.5);
				pts.push_back({ std::round(x * 1000.0) / 1000.0, std::round((1.0 - y) * 1000.0) / 1000.0, std::round(size * 100.0) / 100.0 });
			}
			json  out{ { "pts", std::move(pts) } };
			float x = 0.0f, y = 0.0f, z = 0.0f;
			if (camera->WorldPtToScreenPt3(middle, x, y, z, 1e-5f) && z >= 0.0f) {
				out["c"] = { x, 1.0f - y };
			}
			return out;
		}

		void tick()
		{
			const auto s = current();
			if (!s.enabled) {
				return;
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return;
			}
			const auto now = Clock::now();
			const float health = player->AsActorValueOwner()->GetActorValue(RE::ActorValue::kHealth);
			bool        active, ended = false, keptChanged = false;
			double      lost = 0.0, absorbed = 0.0;
			{
				std::scoped_lock lock(g_lock);
				// 0.17.0: kept runes that lapsed or broke a moment ago go
				const auto before = g_kept.size();
				std::erase_if(g_kept, [&](const Kept& k) { return now >= k.until || (k.dead && now - k.deadAt > 1s) || !s.keep && k.kind != KeptKind::kPart; });
				keptChanged = g_kept.size() != before;
				g_skill = player_skill(s.skill);
				if (g_active && now - g_lastGuess > kPhraseQuiet) {
					// trailed off: nothing was settled
					g_active = false;
					g_waitAfter = false;
					g_endedAt = now;
					ended = true;
				}
				if (g_waitAfter && now - g_lastGuess > kPhraseQuiet) {
					g_waitAfter = false;
				}
				if (anything_up() && g_lastHealth >= 0.0f && health < g_lastHealth) {
					lost = g_lastHealth - health;
				}
				absorbed = std::exchange(g_absorbed, 0.0);
				g_lastHealth = anything_up() ? health : -1.0f;
				active = anything_up() || now - g_endedAt < std::chrono::duration<double>(s.hold + 1.0);  // 0.16.0: kept runes too
			}
			if (ended) {
				json words;
				{
					std::scoped_lock lock(g_lock);
					words = words_json(false);
				}
				page::overlay({ { "kind", "vc_rune_end" }, { "words", std::move(words) }, { "kept", true } });
			} else if (keptChanged) {
				send_kept();
			}
			if (s.measure != 1) {
				// 0.15.0: with "armor doesn't help", what armor and blocking took from hits as well
				const double taken = lost + (s.incoming ? absorbed : 0.0);
				if (taken > 0.0) {
					damage(taken, "health");
				}
			}
			if (!active) {
				return;
			}
			if (s.layout == 0) {
				// the circle turns and follows the camera: sent every tick
				json ring = ring_points(s);
				double turn;
				{
					std::scoped_lock lock(g_lock);
					turn = ring_turn(s);
					g_lastPos.clear();
				}
				ring["kind"] = "vc_rune_ring";
				ring["on"] = ring.contains("pts");
				ring["turn"] = std::round(turn * 10.0) / 10.0;
				ring["step"] = 360.0 / s.slots;
				page::overlay(std::move(ring));
				return;
			}
			auto pos = screen_position(s.height);
			{
				std::scoped_lock lock(g_lock);
				if (pos == g_lastPos) {
					return;
				}
				g_lastPos = pos;
			}
			json message{ { "kind", "vc_rune_pos" }, { "on", !pos.empty() } };
			if (!pos.empty()) {
				const auto comma = pos.find(',');
				message["x"] = std::strtod(pos.substr(0, comma).c_str(), nullptr);
				message["y"] = std::strtod(pos.substr(comma + 1).c_str(), nullptr);
			}
			page::overlay(std::move(message));
		}

		void start_ticking()
		{
			if (g_ticking.exchange(true)) {
				return;
			}
			std::thread([] {
				for (;;) {
					std::this_thread::sleep_for(33ms);
					if (current().enabled) {
						SKSE::GetTaskInterface()->AddTask([] { tick(); });
					}
				}
			}).detach();
		}

		class HitSink : public RE::BSTEventSink<RE::TESHitEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent* a_event, RE::BSTEventSource<RE::TESHitEvent>*) override
			{
				if (!a_event || !a_event->target || a_event->target.get() != RE::PlayerCharacter::GetSingleton()) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto s = current();
				if (auto* player = RE::PlayerCharacter::GetSingleton(); player && a_event->cause && a_event->cause.get() != player) {
					// 0.15.0: where it came from, clockwise from the player's front
					const auto   from = a_event->cause->GetPosition() - player->GetPosition();
					const double world = std::atan2(from.x, from.y);
					double       a = std::fmod((world - player->GetAngleZ()) * 180.0 / std::numbers::pi, 360.0);
					if (a < 0.0) {
						a += 360.0;
					}
					std::scoped_lock lock(g_lock);
					g_hitAngle = a;
					g_hitAt = Clock::now();
				}
				if (s.enabled && s.damage && s.measure != 0) {
					damage(s.hitDamage, "hit");
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		HitSink g_hits;

		// ---- 0.15.0: a hit's damage before armor and blocking ----
		// The game's hit-data builder (AE id 44014) takes a hit's damage in totalDamage and leaves the
		// final amount there, armor and blocking taken off. What it took off the player's hits counts
		// as damage to the runes when "Armor doesn't protect the runes" is on.
		using PopulateHit_t = void (*)(RE::HitData*, std::uint64_t);
		PopulateHit_t g_populateHit = nullptr;

		void populate_hit(RE::HitData* a_hit, std::uint64_t a_arg)
		{
			const float before = a_hit ? a_hit->totalDamage : 0.0f;
			g_populateHit(a_hit, a_arg);
			if (!a_hit) {
				return;
			}
			const auto target = a_hit->target.get();
			if (!target || target.get() != RE::PlayerCharacter::GetSingleton()) {
				return;
			}
			const float taken = before - a_hit->totalDamage;
			if (taken > 0.0f && std::isfinite(taken)) {
				std::scoped_lock lock(g_lock);
				if (anything_up() && g_set.incoming) {
					g_absorbed += taken;
				}
			}
		}

		// an entry detour: the first five bytes move to a gateway that jumps back. Another mod's
		// detour already there (a jmp) is kept: the gateway goes on to it.
		void install_hit_hook()
		{
			const std::uintptr_t target = REL::ID(44014).address();
			const auto*          code = reinterpret_cast<const std::uint8_t*>(target);
			constexpr std::array<std::uint8_t, 5> prologue{ 0x48, 0x8B, 0xC4, 0x55, 0x56 };
			auto&       trampoline = SKSE::GetTrampoline();
			auto*       gate = static_cast<std::uint8_t*>(trampoline.allocate(5 + 14));
			std::uint64_t next = 0;
			if (std::memcmp(code, prologue.data(), 5) == 0) {
				std::memcpy(gate, prologue.data(), 5);
				next = target + 5;
			} else if (code[0] == 0xE9) {
				std::int32_t rel = 0;
				std::memcpy(&rel, code + 1, 4);
				std::memset(gate, 0x90, 5);
				next = target + 5 + static_cast<std::int64_t>(rel);
			} else {
				logs::warn("runes: unexpected code at the hit-data builder; \"armor doesn't protect the runes\" won't work");
				return;
			}
			const std::uint8_t jmp[6] = { 0xFF, 0x25, 0, 0, 0, 0 };  // jmp [rip+0]
			std::memcpy(gate + 5, jmp, 6);
			std::memcpy(gate + 11, &next, 8);
			trampoline.write_branch<5>(target, reinterpret_cast<std::uintptr_t>(&populate_hit));
			g_populateHit = reinterpret_cast<PopulateHit_t>(gate);
			logs::info("runes: hit hook installed");
		}

		// ---- carrying a mishap out ----
		void notify(const std::string& a_text)
		{
			if (current().notify) {
				api::show(a_text, "notification", 0.0f);
			}
		}

		RE::ActorValue school_of(RE::SpellItem* a_spell)
		{
			auto* effect = a_spell ? a_spell->GetCostliestEffectItem() : nullptr;
			return effect && effect->baseEffect ? effect->baseEffect->GetMagickSkill() : RE::ActorValue::kNone;
		}

		RE::SpellItem* wild_spell(RE::SpellItem* a_intended)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return nullptr;
			}
			const auto                  school = school_of(a_intended);
			std::vector<RE::SpellItem*> same, any;
			for (auto* spell : player->GetActorRuntimeData().addedSpells) {
				if (!spell || spell == a_intended || spell->GetSpellType() != RE::MagicSystem::SpellType::kSpell ||
					spell->GetCastingType() == RE::MagicSystem::CastingType::kConcentration) {
					continue;
				}
				any.push_back(spell);
				if (school != RE::ActorValue::kNone && school_of(spell) == school) {
					same.push_back(spell);
				}
			}
			auto& from = same.empty() ? any : same;
			if (from.empty()) {
				return nullptr;
			}
			return from[std::uniform_int_distribution<std::size_t>(0, from.size() - 1)(g_random)];
		}

		bool carry_out(const std::string& a_id, RE::SpellItem* a_spell, double a_cost)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return false;
			}
			const auto s = current();
			auto*      av = player->AsActorValueOwner();
			if (a_id == "fizzle") {
				notify("Your words break apart. The spell fizzles.");
			} else if (a_id == "drain") {
				const double amount = a_cost * s.drain / 100.0;
				if (amount > 0.0) {
					av->DamageActorValue(RE::ActorValue::kMagicka, static_cast<float>(amount));
				}
				notify(std::format("Your words break apart. The spell drains {:.0f} magicka.", amount));
			} else if (a_id == "backlash") {
				const double health = av->GetActorValue(RE::ActorValue::kHealth);
				const double amount = (std::min)(a_cost * s.backlash / 100.0, (std::max)(0.0, health - 1.0));
				if (amount > 0.0) {
					av->DamageActorValue(RE::ActorValue::kHealth, static_cast<float>(amount));
				}
				notify("Your words break apart. The spell lashes back.");
			} else if (a_id == "stagger") {
				player->SetGraphVariableFloat("staggerMagnitude", 0.5f);
				player->NotifyAnimationGraph("staggerStart");
				notify("Your words break apart. The spell's force staggers you.");
			} else if (a_id == "wild") {
				auto* other = wild_spell(a_spell);
				auto* caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
				if (!other || !caster) {
					notify("Your words break apart. The spell fizzles.");
				} else {
					caster->CastSpellImmediate(other, false, nullptr, 1.0f, false, 0.0f, player);
					notify(std::format("Your words break apart. {} goes off instead.", other->GetName()));
				}
			} else if (a_id == "misdirect") {
				auto*      caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
				const auto delivery = a_spell ? a_spell->GetDelivery() : RE::MagicSystem::Delivery::kSelf;
				const bool turns = delivery == RE::MagicSystem::Delivery::kAimed || delivery == RE::MagicSystem::Delivery::kTouch ||
				                   delivery == RE::MagicSystem::Delivery::kTargetActor || delivery == RE::MagicSystem::Delivery::kTargetLocation;
				if (!caster || !turns || a_spell->GetSpellType() != RE::MagicSystem::SpellType::kSpell) {
					notify("Your words break apart. The spell fizzles.");
				} else {
					caster->CastSpellImmediate(a_spell, false, player, 1.0f, false, 0.0f, nullptr);
					notify(std::format("Your words break apart. {} turns on you.", a_spell->GetName()));
				}
			} else if (a_id == "tonguetied") {
				{
					std::scoped_lock lock(g_lock);
					g_tiedUntil = Clock::now() + std::chrono::milliseconds(static_cast<int>(s.tied * 1000.0));
				}
				notify(std::format("Your words break apart. You are tongue-tied for {:g} seconds.", s.tied));
			} else {
				return false;
			}
			return true;
		}

		// ---- the "Spell Runes" settings page ----
		void row(VoiceCastingAPI::Context* a_page, const char* a_type, const std::string& a_id, const std::string& a_label, const std::string& a_value = {},
			const std::string& a_extra = {}, const std::string& a_help = {})
		{
			api::menu_option(a_page, { a_type, a_id, a_label, a_value, a_extra, a_help });
		}

		std::string on(bool a_value) { return a_value ? "1" : "0"; }
		std::string num(double a_value) { return std::format("{:g}", a_value); }

		void runes_page(VoiceCastingAPI::Context* a_context, void*)
		{
			const auto action = a_context->text("action");
			auto       s = current();
			if (action == "build") {
				auto* c = a_context;
				row(c, "header", "h1", "Spell runes");
				if (!page::has_host()) {
					row(c, "info", "nohost", "Needs Magelight UI or Prisma UI", "not installed", {},
						"The runes are drawn by Magelight UI or Prisma UI (whichever is installed). Without either, these settings are kept but nothing is shown.");
				}
				row(c, "toggle", "enabled", "Show the words as runes", on(s.enabled), {},
					"Each word you say hangs in the air over you as a rune while you speak, with the words that can still come shown faintly ahead.");
				row(c, "menu", "script", "Script", std::to_string(s.script),
					"Normal|Bold|Dragon script|Daedric script|Falmer script|Dwemer script|Mage script|Handwritten|Book|A font of your own",
					"How each letter is drawn: the same choices as Metamagic's lettering. Dragon, Daedric, Falmer, Dwemer and Mage are drawn here in the spirit of the game's alphabets; Handwritten and Book use Windows' fonts. Any of them uses a font file of its own name when there is one (dragon.ttf, daedric.ttf, falmer.ttf ... or custom.ttf for A font of your own; .otf, .woff, .woff2 too) in the fonts folder beside overlay.html (Magelight/VoiceCasting/fonts or PrismaUI/views/VoiceCasting/fonts).");
				row(c, "menu", "layout", "The runes form", std::to_string(s.layout), "A circle around you|A line over your head",
					"A circle around you: each word takes its place on a slowly turning ring around you as you say it. A line over your head: the words in a row above you (or at a fixed place in first person).");
				row(c, "slider", "radius", "Circle: size", num(s.radius), "20,300,5,{0}", "The circle's radius, in game units (you are about 30 across).");
				row(c, "slider", "ringHeight", "Circle: height", num(s.ringHeight), "0,250,5,{0}", "How far over your feet the circle hangs (your chest is about 90).");
				row(c, "slider", "spin", "Circle: turning", num(s.spin), "-180,180,5,{0} deg/s", "How fast the circle turns, in degrees a second; negative turns the other way, 0 holds still.");
				row(c, "slider", "slots", "Circle: runes in a turn", num(s.slots), "3,24,1,{0}", "How many runes fit around the circle before they overlap.");
				row(c, "toggle", "ghosts", "Show the words still to come", on(s.ghosts), {},
					"A recitation's next words, and a spell's once only one phrase can still follow what you said, in the faint colour.");
				row(c, "slider", "hold", "Keep the finished words for", num(s.hold), "0,10,0.5,{1} s");
				row(c, "toggle", "keep", "Keep words up until they are used", on(s.keep), {},
					"The lines of a recitation you have read, and Metamagic words said on their own, stay up as runes (before the words you say next) until the spell that uses them is cast, or they lapse. They are hurt like the words you are saying: a line whose rune breaks is no longer read, and a Metamagic word whose rune breaks is lost.");
				row(c, "toggle", "sit", "Let a phrase sit part way", on(s.sit), {},
					"Stop part way through a phrase (\"Psyche\" of \"Psyche Blast\" and \"Psyche Hammer\", or an incantation's first syllables) and its runes wait; finish it with the next thing you say (\"Blast\"). A rune that breaks while it waits breaks the spell. Works without the runes too.");
				row(c, "slider", "sitFor", "A phrase sits for", num(s.sitFor), "1,60,1,{0} s", "How long a phrase stopped part way waits to be finished.");
				row(c, "header", "h2", "Look");
				row(c, "color", "color", "Spoken words", std::to_string(s.color));
				row(c, "color", "ghost", "Words still to come", std::to_string(s.ghost));
				row(c, "color", "broken", "A breaking rune", std::to_string(s.broken));
				row(c, "slider", "scale", "Size", num(s.scale), "0.4,3,0.05,{2}x");
				row(c, "slider", "opacity", "Opacity", num(s.opacity), "0.2,1,0.05,{2}");
				row(c, "slider", "height", "Height over your head", num(s.height), "-40,120,5,{0}", "In game units (a head is about 25).");
				row(c, "slider", "fx", "First person: from the left", num(std::round(s.fx * 100.0)), "2,98,1,{0}%", "Where the runes hang in first person, where your head is off screen.");
				row(c, "slider", "fy", "First person: from the top", num(std::round(s.fy * 100.0)), "2,98,1,{0}%");

				row(c, "column", "col", "");
				row(c, "header", "h3", "Damage to the words");
				row(c, "toggle", "damage", "Words can be broken", on(s.damage), {},
					"Damage you take while speaking lands on the runes. A broken word is gone from the cast: what is left may still be a phrase, or nothing (a mishap).");
				row(c, "menu", "measure", "Damage is", std::to_string(s.measure), "The health you lose|A fixed amount per hit|Both",
					"The health you lose: as much as the hit took from you. A fixed amount per hit: every hit the same (Damage per hit). Both: the two added.");
				row(c, "slider", "hitDamage", "Damage per hit", num(s.hitDamage), "0,100,1,{0}");
				row(c, "toggle", "incoming", "Armor doesn't protect the runes", on(s.incoming), {},
					"On: a weapon or arrow hit counts at its full strength, before armor and blocking take their share; your armor still protects you. Spells count as the health they take either way.");
				row(c, "slider", "multiplier", "Damage multiplier", num(s.multiplier), "0,5,0.05,{2}x");
				row(c, "slider", "base", "A word's toughness", num(s.base), "-100,200,1,{0}",
					"How much damage a word takes before it breaks, before skill. 0 or less (with skill too): words break as soon as they are said, so voice casting only works once your skill is high enough.");
				row(c, "slider", "perSkill", "Toughness per skill point", num(s.perSkill), "0,5,0.05,{2}");
				row(c, "menu", "skill", "Skill", std::to_string(s.skill),
					"Your best magic school|The five schools' average|None|The five schools added up|Alteration|Conjuration|Destruction|Illusion|Restoration",
					std::format("Toughness = base + per point x skill. Now: {:.0f}.", toughness(s)));
				row(c, "menu", "target", "Which word takes it", std::to_string(s.target),
					"The word being said|The oldest word left|A random word|Split between them|Every word, in full|A shared pool|Where you are hit",
					"The word being said: the newest. Split: shared out evenly. Every word, in full: each takes the whole hit. A shared pool: damage adds up, and each time it reaches a word's toughness, a random word shatters. Where you are hit: the rune of the circle nearest the side the hit came from (the newest word for hits from nowhere).");
				row(c, "toggle", "carry", "What breaks a word goes on", on(s.carry), {},
					"The damage left over after a word breaks hits the next one (the word being said, the oldest or a random word).");
				row(c, "toggle", "leftovers", "Leftover words may cast another spell", on(s.leftovers), {},
					"When the words left are another phrase you can cast (\"ka ri la\" with \"ri\" broken is \"ka la\"), that spell is cast. Off: any broken word ends in a mishap.");
				row(c, "toggle", "mishapCast", "A broken word sets off a mishap, and the spell still goes off", on(s.mishapCast), {},
					"Off (default): a cast with broken words goes off only when what is left is a phrase, with no mishap; a mishap comes only when it fails. On: any broken word sets off a mishap, and the spell still goes off when it can (what is left, or else what you said, when that is a phrase).");
				row(c, "toggle", "mishapOnBreak", "A mishap as each word breaks", on(s.mishapOnBreak), {},
					"On: a mishap comes the moment a rune breaks (the words you are saying, and the kept ones), not when the phrase ends; the phrase's end then sets off none of its own.");
				row(c, "toggle", "finishedBreak", "A finished spell's runes can still break", on(s.finishedBreak), {},
					"On: the runes of a phrase you finished can still be hit while they stay on screen (Keep the finished words for); one that breaks sets off a mishap, though the spell has gone off.");

				row(c, "header", "h4", "Mishaps");
				row(c, "info", "mi", "When a broken cast fails", "", {}, "One of these, chosen by weight (0: never).");
				std::vector<Mishap> list;
				{
					std::scoped_lock lock(g_lock);
					list = g_mishaps;
				}
				std::map<std::string, std::string> descriptions;
				{
					std::scoped_lock lock(g_lock);
					descriptions = g_descriptions;
				}
				for (const auto& m : list) {
					const auto d = descriptions.find(m.id);
					const auto help = d != descriptions.end() && !d->second.empty() ? d->second : !m.help.empty() ? m.help : m.name + " (added by another mod).";
					row(c, "slider", "w:" + m.id, m.name, num(weight_of(s, m)), "0,100,1,{0}", help);
				}
				row(c, "slider", "drain", "Magicka drained", num(s.drain), "0,200,5,{0}% of the cost");
				row(c, "slider", "backlash", "Backlash", num(s.backlash), "0,200,5,{0}% of the cost");
				row(c, "slider", "tied", "Tongue-tied for", num(s.tied), "0,30,0.5,{1} s");
				row(c, "toggle", "notify", "Say what happened", on(s.notify), {}, "A notification when a mishap happens.");
				row(c, "button", "reset", "Back to the defaults", "Reset", "Put every setting on this page back as it came?");
				return;
			}
			const auto option = a_context->text("option");
			const auto value = a_context->text("value");
			const auto number = std::strtod(value.c_str(), nullptr);
			const bool flag = number != 0.0;
			if (action == "select") {
				if (option == "reset") {
					changed(Settings{});
				}
				return;
			}
			if (option == "enabled") s.enabled = flag;
			else if (option == "script") s.script = static_cast<int>(number);
			else if (option == "layout") s.layout = static_cast<int>(number);
			else if (option == "radius") s.radius = number;
			else if (option == "ringHeight") s.ringHeight = number;
			else if (option == "spin") s.spin = number;
			else if (option == "slots") s.slots = static_cast<int>(number);
			else if (option == "incoming") s.incoming = flag;
			else if (option == "ghosts") s.ghosts = flag;
			else if (option == "keep") s.keep = flag;
			else if (option == "sit") s.sit = flag;
			else if (option == "sitFor") s.sitFor = number;
			else if (option == "hold") s.hold = number;
			else if (option == "color") s.color = static_cast<std::uint32_t>(number);
			else if (option == "ghost") s.ghost = static_cast<std::uint32_t>(number);
			else if (option == "broken") s.broken = static_cast<std::uint32_t>(number);
			else if (option == "scale") s.scale = number;
			else if (option == "opacity") s.opacity = number;
			else if (option == "height") s.height = number;
			else if (option == "fx") s.fx = number / 100.0;
			else if (option == "fy") s.fy = number / 100.0;
			else if (option == "damage") s.damage = flag;
			else if (option == "measure") s.measure = static_cast<int>(number);
			else if (option == "hitDamage") s.hitDamage = number;
			else if (option == "multiplier") s.multiplier = number;
			else if (option == "base") s.base = number;
			else if (option == "perSkill") s.perSkill = number;
			else if (option == "skill") s.skill = static_cast<int>(number);
			else if (option == "target") s.target = static_cast<int>(number);
			else if (option == "carry") s.carry = flag;
			else if (option == "leftovers") s.leftovers = flag;
			else if (option == "mishapCast") s.mishapCast = flag;
			else if (option == "mishapOnBreak") s.mishapOnBreak = flag;
			else if (option == "finishedBreak") s.finishedBreak = flag;
			else if (option.starts_with("w:")) s.weights[option.substr(2)] = number;
			else if (option == "drain") s.drain = number;
			else if (option == "backlash") s.backlash = number;
			else if (option == "tied") s.tied = number;
			else if (option == "notify") s.notify = flag;
			else return;
			clamp(s);
			changed(s);
		}
	}

	void on_data_loaded()
	{
		{
			std::scoped_lock lock(g_lock);
			g_set = read_file();
		}
		page::runes_wanted(current().enabled);
		api::add_menu_page(kOwner, kPage, &runes_page, nullptr);
		if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
			events->AddEventSink<RE::TESHitEvent>(&g_hits);
		}
		install_hit_hook();
		start_ticking();
		logs::info("runes: {}, damage {}", current().enabled ? "on" : "off", current().damage ? "on" : "off");
	}

	void resend()
	{
		send_settings();
	}

	void guess(const std::string& a_text)
	{
		json             words;
		std::vector<int> brokeNow;
		{
			std::scoped_lock lock(g_lock);
			if (!g_set.enabled) {
				return;
			}
			const auto now = Clock::now();
			if (g_waitAfter && now - g_lastGuess < kPhraseQuiet) {
				g_lastGuess = now;
				return;  // the rest of a phrase already cast early
			}
			g_waitAfter = false;
			const auto said = plain_words(a_text);
			if (said.empty()) {
				return;
			}
			if (!g_active) {
				g_active = true;
				g_words.clear();
				// 0.17.0: a part that was waiting, finished now: its runes, wounds and all, begin the phrase
				for (auto it = g_kept.begin(); it != g_kept.end(); ++it) {
					if (it->kind != KeptKind::kPart || it->words.size() > said.size()) {
						continue;
					}
					bool fits = true;
					for (std::size_t i = 0; i < it->words.size(); ++i) {
						fits = fits && it->words[i].text == said[i];
					}
					if (fits) {
						g_words = std::move(it->words);
						g_kept.erase(it);
					}
					break;
				}
				if (g_kept.empty() && g_words.empty()) {
					g_pool = 0.0;  // with runes kept, their pool goes on
					g_phraseStart = now;
				}
				g_absorbed = 0.0;
				g_lastHealth = -1.0f;
			}
			g_lastGuess = now;
			const double tough = toughness(g_set);
			const bool   brittle = g_set.damage && tough <= 0.0;  // 0.15.0: too weak to hold: they break as said
			bool         same = said.size() == g_words.size();
			for (std::size_t i = 0; i < said.size(); ++i) {
				if (i < g_words.size()) {
					if (g_words[i].text != said[i]) {
						g_words[i].text = said[i];  // the recogniser changed its mind: the rune keeps its wounds
						same = false;
					}
				} else {
					g_words.push_back({ said[i], (std::max)(tough, 0.0), (std::max)(tough, 0.0), brittle });
					if (brittle) {
						brokeNow.push_back(static_cast<int>(i));
					}
				}
			}
			if (g_words.size() > said.size()) {
				g_words.resize(said.size());
			}
			if (same) {
				return;
			}
			words = words_json();
		}
		page::overlay({ { "kind", "vc_rune_words" }, { "words", std::move(words) }, { "broke", brokeNow } });
	}

	Ending finish(const std::string& a_text, bool a_early)
	{
		Ending end;
		end.words = plain_words(a_text);
		end.broken.assign(end.words.size(), false);
		json shown = json::array();
		{
			std::scoped_lock lock(g_lock);
			if (!g_set.enabled) {
				return end;
			}
			const bool had = g_active;
			g_active = false;
			g_waitAfter = a_early;
			g_endedAt = Clock::now();
			g_lastGuess = g_endedAt;
			g_lastHealth = -1.0f;
			if (had && g_set.damage) {
				// the final words, matched to the runes in order (the runes also hold any modifier
				// words, which the result's text leaves out)
				std::vector<int> runeOf(end.words.size(), -1);
				std::vector<bool> used(g_words.size(), false);
				std::size_t       from = 0, matched = 0;
				for (std::size_t i = 0; i < end.words.size(); ++i) {
					for (std::size_t k = from; k < g_words.size(); ++k) {
						if (g_words[k].text == end.words[i]) {
							runeOf[i] = static_cast<int>(k);
							used[k] = true;
							from = k + 1;
							++matched;
							break;
						}
					}
				}
				if (matched < end.words.size() && g_words.size() == end.words.size()) {
					// heard differently at the end ("car ee la" -> "ka ri la"): word for word
					std::fill(used.begin(), used.end(), false);
					for (std::size_t i = 0; i < end.words.size(); ++i) {
						runeOf[i] = static_cast<int>(i);
						used[i] = true;
					}
				}
				for (std::size_t i = 0; i < end.words.size(); ++i) {
					if (runeOf[i] >= 0 && g_words[runeOf[i]].broken) {
						end.broken[i] = true;
						end.any = true;
					}
				}
				for (std::size_t k = 0; k < g_words.size(); ++k) {
					if (!used[k] && g_words[k].broken) {
						end.lost.push_back(g_words[k].text);
						end.any = true;
					}
				}
			}
			if (had) {
				shown = words_json();
				g_lastEnded = g_words;  // 0.16.0: a line or modifiers kept from it keep its wounds
			}
		}
		if (shown.empty()) {
			for (const auto& w : end.words) {
				shown.push_back({ { "t", w }, { "h", 1.0 }, { "b", false } });
			}
		}
		page::overlay({ { "kind", "vc_rune_end" }, { "words", std::move(shown) } });
		return end;
	}

	void after_early()
	{
		std::scoped_lock lock(g_lock);
		g_waitAfter = false;
	}

	void hold_modifiers(const std::vector<std::string>& a_ids, float a_seconds)
	{
		const auto words = api::modifiers();
		{
			std::scoped_lock lock(g_lock);
			if (!g_set.enabled || !g_set.keep) {
				return;
			}
			const double tough = toughness(g_set);
			const auto   until = Clock::now() + std::chrono::milliseconds(static_cast<int>((std::max)(a_seconds, 0.0f) * 1000.0f));
			for (auto& k : g_kept) {
				if (k.kind == KeptKind::kModifier) {
					k.until = until;  // the hold starts again for all of them, as listen's does
				}
			}
			for (const auto& id : a_ids) {
				for (const auto& [mid, text] : words) {
					if (mid == id) {
						g_kept.push_back({ KeptKind::kModifier, id, -1, kept_words(plain_words(text), tough), until });
					}
				}
			}
		}
		send_kept();
	}

	void modifiers_used()
	{
		{
			std::scoped_lock lock(g_lock);
			g_brokenMods.clear();
			if (std::erase_if(g_kept, [](const Kept& k) { return k.kind == KeptKind::kModifier; }) == 0) {
				return;
			}
		}
		send_kept();
	}

	bool modifier_broken(const std::string& a_id)
	{
		std::scoped_lock lock(g_lock);
		return g_brokenMods.contains(a_id);
	}

	void recitations_held(const std::vector<ReadLines>& a_recs)
	{
		bool changed = false;
		{
			std::scoped_lock lock(g_lock);
			if (!g_set.enabled || !g_set.keep) {
				return;
			}
			const double tough = toughness(g_set);
			// lines no longer read go (spent, reset, or broken a moment ago and now unread)
			changed = std::erase_if(g_kept, [&](const Kept& k) {
				if (k.kind != KeptKind::kLine || k.dead) {
					return false;
				}
				for (const auto& r : a_recs) {
					if (r.id == k.id) {
						return std::ranges::find(r.heard, k.chunk) == r.heard.end();
					}
				}
				return true;
			}) > 0;
			for (const auto& r : a_recs) {
				auto heard = r.heard;
				std::ranges::sort(heard);
				for (const int c : heard) {
					if (c < 0 || c >= static_cast<int>(r.chunks.size()) ||
						std::ranges::any_of(g_kept, [&](const Kept& k) { return k.kind == KeptKind::kLine && k.id == r.id && k.chunk == c; })) {
						continue;
					}
					// before the modifiers and the waiting part, after the lines already kept
					auto at = std::ranges::find_if(g_kept, [](const Kept& k) { return k.kind != KeptKind::kLine; });
					g_kept.insert(at, Kept{ KeptKind::kLine, r.id, c, kept_words(plain_words(r.chunks[c]), tough) });
					changed = true;
				}
			}
		}
		if (changed) {
			send_kept();
		}
	}

	void hold_part(float a_seconds)
	{
		json words;
		{
			std::scoped_lock lock(g_lock);
			if (!g_set.enabled || g_words.empty()) {
				return;
			}
			std::erase_if(g_kept, [](const Kept& k) { return k.kind == KeptKind::kPart; });
			const auto until = Clock::now() + std::chrono::milliseconds(static_cast<int>((std::max)(a_seconds, 0.5f) * 1000.0f));
			g_kept.push_back({ KeptKind::kPart, {}, -1, std::move(g_words), until });
			g_words.clear();
			g_active = false;
			g_waitAfter = false;
			g_endedAt = Clock::now();
			words = words_json(false);
		}
		page::overlay({ { "kind", "vc_rune_end" }, { "words", std::move(words) }, { "kept", true } });
	}

	void drop_part()
	{
		{
			std::scoped_lock lock(g_lock);
			if (std::erase_if(g_kept, [](const Kept& k) { return k.kind == KeptKind::kPart; }) == 0) {
				return;
			}
		}
		send_kept();
	}

	float sit_seconds()
	{
		std::scoped_lock lock(g_lock);
		return g_set.sit ? static_cast<float>(g_set.sitFor) : 0.0f;
	}

	bool mishap_and_cast()
	{
		std::scoped_lock lock(g_lock);
		return g_set.mishapCast;
	}

	bool mishap_on_break()
	{
		std::scoped_lock lock(g_lock);
		return g_set.mishapOnBreak;
	}

	bool leftovers_cast()
	{
		std::scoped_lock lock(g_lock);
		return g_set.leftovers;
	}

	bool tongue_tied()
	{
		std::scoped_lock lock(g_lock);
		return Clock::now() < g_tiedUntil;
	}

	void mishap(RE::SpellItem* a_intended, const std::string& a_key, const std::string& a_heard, const std::string& a_left, const std::string& a_broken,
		const std::vector<std::string>& a_modifiers, int a_wordsBroken, int a_wordsTotal, double a_cost)
	{
		auto*      player = RE::PlayerCharacter::GetSingleton();
		const auto s = current();
		std::vector<Mishap> list;
		double              skill;
		std::map<std::string, std::pair<double, double>> ranges;
		{
			std::scoped_lock lock(g_lock);
			list = g_mishaps;
			skill = g_skill;
			ranges = g_severity;
		}
		const double cost = a_intended && player ? a_intended->CalculateMagickaCost(player) : (std::max)(a_cost, 0.0);
		// 0.14.0: what was intended, measured
		std::string mods;
		double      magicka = cost;
		for (const auto& m : a_modifiers) {
			mods += (mods.empty() ? "" : ",") + m;
			magicka *= api::modifier_cost(m);
		}
		double difficulty = 0.0;
		if (a_intended) {
			const auto* item = a_intended->GetCostliestEffectItem();
			if (item && item->baseEffect) {
				difficulty = static_cast<double>(item->baseEffect->data.minimumSkill);
			}
		}
		difficulty += 15.0 * static_cast<double>(a_modifiers.size());
		{
			api::Context measure;
			measure.event = VoiceCastingAPI::Event::kMishapMeasure;
			measure.put_float("magicka", magicka, true);
			measure.put_float("difficulty", difficulty, true);
			measure.put_form("spell", a_intended);
			measure.put_text("key", a_key);
			measure.put_text("modifiers", mods);
			measure.put_int("wordsBroken", a_wordsBroken);
			measure.put_int("wordsTotal", a_wordsTotal);
			measure.put_float("skill", skill);
			measure.put_float("cost", cost);
			api::run_hooks(VoiceCastingAPI::Event::kMishapMeasure, measure);
			magicka = (std::max)(0.0, measure.number("magicka", magicka));
			difficulty = (std::max)(0.0, measure.number("difficulty", difficulty));
		}
		const double severity = severity_of(magicka, difficulty, skill, a_wordsBroken, a_wordsTotal);
		const auto   allowed = [&](const Mishap& m) {
			const auto r = ranges.find(m.id);
			return r == ranges.end() || (severity >= r->second.first && severity <= r->second.second);
		};
		// chosen by weight, among those allowed at this severity
		double total = 0.0;
		for (const auto& m : list) {
			total += allowed(m) ? weight_of(s, m) : 0.0;
		}
		std::string id = "fizzle";
		if (total > 0.0) {
			double roll;
			{
				std::scoped_lock lock(g_lock);
				roll = std::uniform_real_distribution<double>(0.0, total)(g_random);
			}
			for (const auto& m : list) {
				const double w = allowed(m) ? weight_of(s, m) : 0.0;
				if (w > 0.0 && roll < w) {
					id = m.id;
					break;
				}
				roll -= w;
			}
		}
		// the "mishap" hooks may pick another or cancel it
		api::Context context;
		context.event = VoiceCastingAPI::Event::kMishap;
		context.put_text("mishap", id, true);
		context.put_int("cancel", 0, true);
		context.put_form("spell", a_intended);
		context.put_text("key", a_key);
		context.put_text("heard", a_heard);
		context.put_text("left", a_left);
		context.put_text("broken", a_broken);
		context.put_float("cost", cost);
		context.put_float("skill", skill);
		context.put_float("magicka", magicka);
		context.put_float("difficulty", difficulty);
		context.put_float("severity", severity);
		context.put_int("wordsBroken", a_wordsBroken);
		context.put_int("wordsTotal", a_wordsTotal);
		context.put_text("modifiers", mods);
		api::run_hooks(VoiceCastingAPI::Event::kMishap, context, "cancel");
		if (context.flag("cancel")) {
			logs::info("runes: the {} mishap was cancelled by a hook", id);
			return;
		}
		id = context.text("mishap");
		const auto it = std::ranges::find(list, id, &Mishap::id);
		if (it == list.end()) {
			logs::info("runes: no mishap \"{}\"; it fizzles", id);
			id = "fizzle";
		}
		const auto name = it == list.end() ? std::string("Fizzle") : it->name;
		{
			std::scoped_lock lock(g_lock);
			g_lastMishap = context;
			g_lastMishap.put_text("mishap", id);
			g_lastMishap.freeze();
		}
		logs::info("runes: \"{}\" lost \"{}\" ({}): {}", a_heard, a_broken, a_intended ? a_intended->GetName() : a_key, id);
		logs::info("runes: magicka {:.0f}, difficulty {:.0f}, severity {:.2f}", magicka, difficulty, severity);
		page::overlay({ { "kind", "vc_rune_mishap" }, { "id", id }, { "name", name } });
		if (it != list.end() && !it->builtin) {
			if (it->hook) {
				api::Context own;
				own.event = VoiceCastingAPI::Event::kMishap;
				own.values = context.values;
				own.freeze();
				it->hook(&own, it->user);
			} else {
				// a Papyrus mod's: "id|key|left|broken|magicka|difficulty|severity|wordsBroken|wordsTotal|modifiers|skill"
				// (0.14.0 added all after broken), numArg the cost, sender the spell
				api::send_event("VoiceCasting_Mishap",
					std::format("{}|{}|{}|{}|{:.1f}|{:.1f}|{:.3f}|{}|{}|{}|{:.1f}", id, a_key, a_left, a_broken, magicka, difficulty, severity, a_wordsBroken,
						a_wordsTotal, mods, skill),
					static_cast<float>(cost), a_intended);
			}
			return;
		}
		carry_out(id, a_intended, cost);
	}

	std::string register_mishap(const std::string& a_id, const std::string& a_name, float a_weight, VoiceCastingAPI::Hook a_hook, void* a_user)
	{
		const auto id = incant::lower(a_id);
		if (id.empty() || id.find_first_of("|,=: ") != std::string::npos) {
			return "the id is empty or holds | , = : or a space";
		}
		std::scoped_lock lock(g_lock);
		for (auto& m : g_mishaps) {
			if (m.id == id) {
				if (m.builtin) {
					return "that id is one of Voice Casting's own";
				}
				m.name = a_name.empty() ? a_id : a_name;
				m.weight = std::clamp(static_cast<double>(a_weight), 0.0, 100.0);
				m.hook = a_hook;
				m.user = a_user;
				return {};
			}
		}
		g_mishaps.push_back({ id, a_name.empty() ? a_id : a_name, std::clamp(static_cast<double>(a_weight), 0.0, 100.0), a_hook, a_user, false, {} });
		logs::info("runes: mishap \"{}\" added (weight {:g})", id, a_weight);
		return {};
	}

	bool set_mishap_description(const std::string& a_id, const std::string& a_text)
	{
		const auto id = incant::lower(a_id);
		if (id.empty()) {
			return false;
		}
		std::scoped_lock lock(g_lock);
		if (a_text.empty()) {
			g_descriptions.erase(id);
		} else {
			g_descriptions[id] = a_text;
		}
		return true;
	}

	bool set_mishap_severity(const std::string& a_id, float a_min, float a_max)
	{
		const auto id = incant::lower(a_id);
		if (id.empty() || !std::isfinite(a_min) || !std::isfinite(a_max)) {
			return false;
		}
		const double     lo = std::clamp(static_cast<double>((std::min)(a_min, a_max)), 0.0, 2.0);
		const double     hi = std::clamp(static_cast<double>((std::max)(a_min, a_max)), 0.0, 2.0);
		std::scoped_lock lock(g_lock);
		if (lo <= 0.0 && hi >= 2.0) {
			g_severity.erase(id);
		} else {
			g_severity[id] = { lo, hi };
		}
		return true;
	}

	double last_mishap_number(const std::string& a_name)
	{
		std::scoped_lock lock(g_lock);
		return g_lastMishap.number(a_name);
	}

	std::string last_mishap_text(const std::string& a_name)
	{
		std::scoped_lock lock(g_lock);
		return g_lastMishap.text(a_name);
	}

	bool unregister_mishap(const std::string& a_id)
	{
		const auto       id = incant::lower(a_id);
		std::scoped_lock lock(g_lock);
		return std::erase_if(g_mishaps, [&](const Mishap& m) { return !m.builtin && m.id == id; }) > 0;
	}
}
