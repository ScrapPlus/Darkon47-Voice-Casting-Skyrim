#include "predict.h"

#include "api.h"
#include "page.h"
#include "runes.h"

#include <cmath>
#include <cstdlib>

namespace predict
{
	namespace
	{
		using json = nlohmann::json;

		constexpr auto kFile = "Data/SKSE/Plugins/VoiceCasting/Predictor.json";
		constexpr auto kOwner = "Voice Casting";
		constexpr auto kPredictPage = "Spell Prediction";
		constexpr auto kChosenPage = "Chosen Shouts and Powers";

		// ---- Predictor.json ----
		struct Settings
		{
			bool          enabled = false;
			int           show = 0;       // 0 while cast mode is on, 1 only while a phrase is being said, 2 always (not paused)
			int           depth = 3;      // syllables or words ahead
			int           branches = 6;   // at each step; the rest as "+N more"
			double        hold = 2.0;     // seconds the finished phrase stays shown
			bool          incantations = true;
			bool          names = true;
			bool          phrases = true;  // the player's own
			bool          shouts = true;
			bool          powers = true;
			bool          recitations = true;  // 0.12.2: passages read aloud (the API's recitations)
			bool          metamagic = true;    // 0.12.2: modifier words (Metamagic's and other add-ons')
			std::uint32_t color = 0x8FD8FF;   // next syllables and words
			std::uint32_t result = 0xFFD27F;  // the spell a finished phrase casts
			std::uint32_t heard = 0xFFFFFF;   // what has been said so far
			std::uint32_t meta = 0xC9A0FF;    // 0.12.2: modifier words
			std::uint32_t recite = 0xA8E6A1;  // 0.12.2: recitations
			double        scale = 1.0;
			double        opacity = 0.9;
			double        x = 0.34;  // top left corner, fractions of the screen (beside the subtitle line)
			double        y = 0.66;
			bool          opener = true;                    // 0.16.0: a phrase that shows what can be said
			std::string   openerWords = "show me the words";
			double        reveal = 8.0;                     // seconds it shows it (or until the next phrase ends)
		};

		std::mutex g_lock;
		Settings   g_set;
		json       g_vocab = json::array();  // [{t, c, l, k}]
		json       g_mods = json::array();
		json       g_recs = json::array();  // 0.12.2: [{id, chunks, heard}]
		bool       g_listening = false;
		bool       g_paused = false;
		std::string g_lastGuess;

		std::string hex(std::uint32_t a_color) { return std::format("#{:06X}", a_color & 0xFFFFFF); }

		json settings_json(const Settings& s)
		{
			return { { "enabled", s.enabled }, { "show", s.show }, { "depth", s.depth }, { "branches", s.branches }, { "hold", s.hold }, { "incantations", s.incantations },
				{ "names", s.names }, { "phrases", s.phrases }, { "shouts", s.shouts }, { "powers", s.powers }, { "recitations", s.recitations }, { "metamagic", s.metamagic },
				{ "color", hex(s.color) }, { "result", hex(s.result) }, { "heard", hex(s.heard) }, { "meta", hex(s.meta) }, { "recite", hex(s.recite) }, { "scale", s.scale }, { "opacity", s.opacity }, { "x", s.x }, { "y", s.y },
				{ "opener", s.opener }, { "openerWords", s.openerWords }, { "reveal", s.reveal } };
		}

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

		void clamp(Settings& s)
		{
			s.show = std::clamp(s.show, 0, 2);
			s.depth = std::clamp(s.depth, 1, 8);
			s.branches = std::clamp(s.branches, 2, 16);
			s.hold = std::clamp(s.hold, 0.0, 10.0);
			s.scale = std::clamp(s.scale, 0.5, 2.5);
			s.opacity = std::clamp(s.opacity, 0.2, 1.0);
			s.x = std::clamp(s.x, 0.0, 0.98);
			s.y = std::clamp(s.y, 0.0, 0.98);
			s.reveal = std::clamp(s.reveal, 2.0, 60.0);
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
				s.show = j.value("show", s.show);
				s.depth = j.value("depth", s.depth);
				s.branches = j.value("branches", s.branches);
				s.hold = j.value("hold", s.hold);
				s.incantations = j.value("incantations", s.incantations);
				s.names = j.value("names", s.names);
				s.phrases = j.value("phrases", s.phrases);
				s.shouts = j.value("shouts", s.shouts);
				s.powers = j.value("powers", s.powers);
				s.recitations = j.value("recitations", s.recitations);
				s.metamagic = j.value("metamagic", s.metamagic);
				s.meta = parse_color(j.value("meta", json{}), s.meta);
				s.recite = parse_color(j.value("recite", json{}), s.recite);
				s.color = parse_color(j.value("color", json{}), s.color);
				s.result = parse_color(j.value("result", json{}), s.result);
				s.heard = parse_color(j.value("heard", json{}), s.heard);
				s.scale = j.value("scale", s.scale);
				s.opacity = j.value("opacity", s.opacity);
				s.x = j.value("x", s.x);
				s.y = j.value("y", s.y);
				s.opener = j.value("opener", s.opener);
				s.openerWords = j.value("openerWords", s.openerWords);
				s.reveal = j.value("reveal", s.reveal);
			} catch (const std::exception& e) {
				logs::warn("predict: {} could not be read ({}); using the defaults", kFile, e.what());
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
				logs::warn("predict: {} could not be written", kFile);
				return;
			}
			out << settings_json(s).dump(1, '\t') << "\n";
		}

		// ---- to the overlay ----
		void send_settings()
		{
			json s;
			{
				std::scoped_lock lock(g_lock);
				s = settings_json(g_set);
			}
			page::overlay({ { "kind", "vc_predict_settings" }, { "s", std::move(s) } });
		}

		void send_state()
		{
			bool listening, paused;
			{
				std::scoped_lock lock(g_lock);
				listening = g_listening;
				paused = g_paused;
			}
			page::overlay({ { "kind", "vc_predict_state" }, { "listening", listening }, { "paused", paused } });
		}

		// 0.16.0: the opener phrase, registered as a command while it is wanted ("" when it took)
		std::string apply_opener(const Settings& s)
		{
			if (!s.enabled || !s.opener) {
				api::unregister_command(kOpenerId);
				return {};
			}
			auto why = api::register_command(kOpenerId, s.openerWords);
			if (!why.empty()) {
				api::unregister_command(kOpenerId);
				logs::warn("predict: the opener \"{}\" can't be used: {}", s.openerWords, why);
			}
			return why;
		}

		void changed(const Settings& a_new)
		{
			{
				std::scoped_lock lock(g_lock);
				g_set = a_new;
			}
			apply_opener(a_new);
			write_file(a_new);
			page::overlay_wanted(a_new.enabled);
			send_settings();
		}

		Settings current()
		{
			std::scoped_lock lock(g_lock);
			return g_set;
		}

		// ---- the "Spell Prediction" settings page ----
		void row(VoiceCastingAPI::Context* a_page, const char* a_type, const char* a_id, const std::string& a_label, const std::string& a_value = {}, const std::string& a_extra = {},
			const std::string& a_help = {})
		{
			api::menu_option(a_page, { a_type, a_id, a_label, a_value, a_extra, a_help });
		}

		std::string on(bool a_value) { return a_value ? "1" : "0"; }
		std::string num(double a_value) { return std::format("{:g}", a_value); }

		void predict_page(VoiceCastingAPI::Context* a_context, void*)
		{
			const auto action = a_context->text("action");
			auto       s = current();
			if (action == "build") {
				auto* c = a_context;
				row(c, "header", "h1", "Prediction overlay");
				if (!page::has_host()) {
					row(c, "info", "nohost", "Needs Magelight UI or Prisma UI", "not installed",
						{}, "The overlay is drawn by Magelight UI or Prisma UI (whichever is installed). Without either, these settings are kept but nothing is shown.");
				}
				row(c, "toggle", "enabled", "Show what can come next", on(s.enabled), {},
					"A small tree beside the subtitle line: the syllables and words that can follow what you have said so far, from the spells, shouts and powers you can voice-cast now, and the spell each one ends in. It follows you as you speak.");
				row(c, "menu", "show", "Show it", std::to_string(s.show), "While cast mode is on|Only while you speak|Always",
					"While cast mode is on (default): from the first syllable list onwards, whenever you are being listened to. Only while you speak: only once something has been heard. Always: also outside cast mode (never while the game is paused).");
				row(c, "slider", "depth", "Steps ahead", num(s.depth), "1,8,1,{0}",
					"How many syllables or words ahead the tree reaches. A branch that leads to one spell only is shown to its end however deep it is.");
				row(c, "slider", "branches", "Branches at each step", num(s.branches), "2,16,1,{0}",
					"At most this many continuations at each step, the ones that lead to the most spells first; the rest are counted as \"+N more\".");
				row(c, "slider", "hold", "Show the finished spell for", num(s.hold), "0,10,0.5,{1} s",
					"After a phrase ends, the path you said and what it cast stay on screen this long.");
				row(c, "header", "ho", "Opener");
				row(c, "toggle", "opener", "An opener shows what you can say", on(s.opener), {},
					"Say the opener phrase and the overlay comes up, at the start: the first syllables and words of your spells, shouts and powers, the Metamagic words, and the first (or next) line of each recitation. Handy with \"Only while you speak\".");
				row(c, "input", "openerWords", "The opener", s.openerWords, {},
					"The phrase, a few words. It is heard like a mod's command phrase, as sure as the MCM's Command certainty asks.");
				row(c, "slider", "reveal", "Show it for", num(s.reveal), "2,60,1,{0} s", "How long it stays up after the opener, or until the next phrase you say is over.");
				row(c, "header", "h2", "What it shows");
				row(c, "toggle", "incantations", "Incantations", on(s.incantations), {}, "The spells' incantations, a syllable at a time.");
				row(c, "toggle", "names", "Spell names", on(s.names), {}, "The spells' names, a word at a time.");
				row(c, "toggle", "phrases", "Your own phrases", on(s.phrases), {}, "Phrases you bound to spells, shouts and powers.");
				row(c, "toggle", "shouts", "Shouts", on(s.shouts), {}, "Dragon words (and the English words or names, when those are on).");
				row(c, "toggle", "powers", "Powers", on(s.powers), {}, "Powers' names.");
				row(c, "toggle", "metamagic", "Metamagic words", on(s.metamagic), {},
					"Modifier words (Metamagic's and other add-ons') that can come before or after a phrase, and the ones you said.");
				row(c, "toggle", "recitations", "Recitations", on(s.recitations), {},
					"Passages to read aloud: the next lines of each one you have started (or the first line of the rest), how much is read, and the line you are reading.");
				row(c, "column", "col", "");
				row(c, "header", "h3", "Look");
				row(c, "color", "color", "Next syllables and words", std::to_string(s.color), {}, "The colour of what can come next.");
				row(c, "color", "result", "The spell it casts", std::to_string(s.result), {}, "The colour of the spell, shout or power at the end of a branch.");
				row(c, "color", "heard", "What you have said", std::to_string(s.heard), {}, "The colour of the syllables and words heard so far.");
				row(c, "color", "meta", "Metamagic words", std::to_string(s.meta), {}, "The colour of modifier words.");
				row(c, "color", "recite", "Recitations", std::to_string(s.recite), {}, "The colour of the passages to read.");
				row(c, "slider", "scale", "Size", num(s.scale), "0.5,2.5,0.05,{2}x");
				row(c, "slider", "opacity", "Opacity", num(s.opacity), "0.2,1,0.05,{2}");
				row(c, "header", "h4", "Where");
				row(c, "slider", "x", "From the left edge", num(std::round(s.x * 100.0)), "0,98,1,{0}%", "The overlay's top left corner.");
				row(c, "slider", "y", "From the top edge", num(std::round(s.y * 100.0)), "0,98,1,{0}%", "The overlay's top left corner. The subtitle line is at about 85%.");
				row(c, "button", "place", "Drag it into place", "Open", "",
					"Opens Voice Casting's page with the overlay on show: drag it where you want it, then Done. From the MCM it opens once you close the menus.");
				row(c, "button", "reset", "Back to the defaults", "Reset", "Put every setting on this page back as it came?");
				return;
			}
			const auto option = a_context->text("option");
			const auto value = a_context->text("value");
			const auto number = std::strtod(value.c_str(), nullptr);
			const bool flag = number != 0.0;
			if (action == "select") {
				if (option == "place") {
					if (!page::has_host()) {
						a_context->put_text("message", "The overlay needs Magelight UI or Prisma UI.", true);
					} else if (!page::place_overlay()) {
						a_context->put_text("message", "The page opens with the overlay on show once you close the menus.", true);
					}
				} else if (option == "reset") {
					changed(Settings{});
				}
				return;
			}
			if (option == "enabled") s.enabled = flag;
			else if (option == "show") s.show = static_cast<int>(number);
			else if (option == "depth") s.depth = static_cast<int>(std::lround(number));
			else if (option == "branches") s.branches = static_cast<int>(std::lround(number));
			else if (option == "hold") s.hold = number;
			else if (option == "incantations") s.incantations = flag;
			else if (option == "names") s.names = flag;
			else if (option == "phrases") s.phrases = flag;
			else if (option == "shouts") s.shouts = flag;
			else if (option == "powers") s.powers = flag;
			else if (option == "recitations") s.recitations = flag;
			else if (option == "metamagic") s.metamagic = flag;
			else if (option == "meta") s.meta = static_cast<std::uint32_t>(number);
			else if (option == "recite") s.recite = static_cast<std::uint32_t>(number);
			else if (option == "color") s.color = static_cast<std::uint32_t>(number);
			else if (option == "result") s.result = static_cast<std::uint32_t>(number);
			else if (option == "heard") s.heard = static_cast<std::uint32_t>(number);
			else if (option == "scale") s.scale = number;
			else if (option == "opacity") s.opacity = number;
			else if (option == "x") s.x = number / 100.0;
			else if (option == "y") s.y = number / 100.0;
			else if (option == "opener") s.opener = flag;
			else if (option == "reveal") s.reveal = number;
			else if (option == "openerWords") {
				auto next = s;
				next.openerWords = value;
				if (auto why = apply_opener(next); !why.empty() && next.enabled && next.opener) {
					a_context->put_text("message", "That opener can't be used: " + why + ".", true);
					apply_opener(s);  // the old one again
					return;
				}
				s = next;
			} else return;
			clamp(s);
			changed(s);
		}

		// ---- the "Chosen Shouts and Powers" settings page ----
		struct Extra
		{
			std::string key, name, kind;
		};

		std::vector<Extra> extras()
		{
			// "power:Plugin.esp|0x012345|name|kind|state|phrases": the key holds a bar of its own
			std::vector<Extra> out;
			for (const auto& line : hearing::extra_lines()) {
				std::vector<std::string> parts;
				std::size_t              start = 0;
				for (;;) {
					const auto bar = line.find('|', start);
					parts.push_back(line.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
					if (bar == std::string::npos) {
						break;
					}
					start = bar + 1;
				}
				if (parts.size() >= 4) {
					out.push_back({ parts[0] + "|" + parts[1], parts[2], parts[3] });
				}
			}
			return out;
		}

		void chosen_page(VoiceCastingAPI::Context* a_context, void*)
		{
			const auto action = a_context->text("action");
			if (action == "build") {
				auto*      c = a_context;
				const auto list = extras();
				for (const bool shouts : { false, true }) {
					if (shouts) {
						row(c, "column", "col", "");
					}
					const auto group = shouts ? "shouts" : "powers";
					row(c, "header", shouts ? "hs" : "hp", shouts ? "Shouts" : "Powers");
					row(c, "toggle", shouts ? "onlyshouts" : "onlypowers", shouts ? "Only chosen shouts answer" : "Only chosen powers answer", on(api::chosen_only(group)), {},
						shouts ? "On: only the shouts you choose below are cast by voice (your phrases for the others are ignored too). Off: every shout answers, as set on the Shouts and Powers page." :
								 "On: only the powers you choose below are used by voice (your phrases for the others are ignored too). Off: every power answers, as set on the Shouts and Powers page.");
					int n = 0;
					for (const auto& e : list) {
						if ((e.kind == "shout") != shouts) {
							continue;
						}
						++n;
						const auto off = api::player_off(incant::lower(e.key));
						row(c, "toggle", ("c:" + e.key).c_str(), e.name + (off ? " (switched off)" : ""), on(api::chosen(e.key)), {},
							std::format("{} ({}). Chosen ones answer while \"only chosen\" is on.{}", e.name, e.kind, off ? " It is switched off on the Shouts and Powers page, which wins." : ""));
					}
					if (n == 0) {
						row(c, "info", shouts ? "ns" : "np", shouts ? "No shouts yet" : "No powers yet", "");
					}
				}
				return;
			}
			const auto option = a_context->text("option");
			const bool flag = std::strtod(a_context->text("value").c_str(), nullptr) != 0.0;
			if (option == "onlypowers") {
				api::set_chosen_only("powers", flag);
			} else if (option == "onlyshouts") {
				api::set_chosen_only("shouts", flag);
			} else if (option.starts_with("c:")) {
				api::set_chosen(option.substr(2), flag);
			}
			page::send(chosen_message());
		}

		const char* kind_code(const std::string& a_kind)
		{
			// incantation, name, phrase, shout, power -> what the overlay filters on
			return a_kind == "incantation" ? "i" : a_kind == "name" ? "n" : a_kind == "phrase" ? "p" : a_kind == "shout" ? "s" : a_kind == "power" ? "w" : "n";
		}
	}

	void on_data_loaded()
	{
		{
			std::scoped_lock lock(g_lock);
			g_set = read_file();
		}
		page::overlay_wanted(current().enabled);
		apply_opener(current());
		api::add_menu_page(kOwner, kPredictPage, &predict_page, nullptr);
		api::add_menu_page(kOwner, kChosenPage, &chosen_page, nullptr);
		logs::info("predict: overlay {}", current().enabled ? "on" : "off");
	}

	void set_vocabulary(std::vector<hearing::Spoken> a_spoken, std::vector<std::string> a_modifiers)
	{
		json items = json::array();
		for (auto& s : a_spoken) {
			if (s.text.empty()) {
				continue;
			}
			// a bound chant ("zu ra ki ba") is split into syllables like an incantation; words are not
			const bool chant = s.kind == "incantation" || (s.kind == "phrase" && !s.words);
			items.push_back({ { "t", s.text }, { "c", kind_code(s.kind) }, { "l", s.label }, { "k", incant::lower(s.key) }, { "y", chant } });
		}
		json mods = json::array();
		for (auto& m : a_modifiers) {
			mods.push_back(m);
		}
		json message{ { "kind", "vc_predict_vocab" }, { "items", items }, { "mods", mods } };
		{
			std::scoped_lock lock(g_lock);
			if (g_vocab == items && g_mods == mods) {
				return;
			}
			g_vocab = std::move(items);
			g_mods = std::move(mods);
		}
		page::overlay(std::move(message));
	}

	void recitations()
	{
		json                          recs = json::array();
		std::vector<runes::ReadLines> read;
		for (auto& r : api::recitation_views()) {
			read.push_back({ r.id, r.chunks, r.heard });
			recs.push_back({ { "id", r.id }, { "chunks", std::move(r.chunks) }, { "heard", std::move(r.heard) } });
		}
		{
			std::scoped_lock lock(g_lock);
			if (g_recs == recs) {
				return;
			}
			g_recs = recs;
		}
		runes::recitations_held(read);  // 0.16.0: their runes stay up
		page::overlay({ { "kind", "vc_predict_recite" }, { "recs", std::move(recs) } });
	}

	void guess(const std::string& a_text)
	{
		{
			std::scoped_lock lock(g_lock);
			if (!g_set.enabled || a_text == g_lastGuess) {
				return;
			}
			g_lastGuess = a_text;
		}
		page::overlay({ { "kind", "vc_predict_guess" }, { "text", a_text } });
	}

	void heard(const std::string& a_text, const std::string& a_key)
	{
		{
			std::scoped_lock lock(g_lock);
			g_lastGuess.clear();
			if (!g_set.enabled) {
				return;
			}
		}
		page::overlay({ { "kind", "vc_predict_heard" }, { "text", a_text }, { "key", incant::lower(a_key) } });
	}

	void state(bool a_listening, bool a_paused)
	{
		{
			std::scoped_lock lock(g_lock);
			if (g_listening == a_listening && g_paused == a_paused) {
				return;
			}
			g_listening = a_listening;
			g_paused = a_paused;
		}
		send_state();
	}

	void resend()
	{
		json vocab, recs;
		{
			std::scoped_lock lock(g_lock);
			vocab = { { "kind", "vc_predict_vocab" }, { "items", g_vocab }, { "mods", g_mods } };
			recs = { { "kind", "vc_predict_recite" }, { "recs", g_recs } };
		}
		send_settings();
		page::overlay(std::move(vocab));
		page::overlay(std::move(recs));
		send_state();
	}

	json placing_message()
	{
		std::scoped_lock lock(g_lock);
		return { { "kind", "vc_place" }, { "s", settings_json(g_set) }, { "items", g_vocab }, { "mods", g_mods }, { "recs", g_recs } };
	}

	void placed(double a_x, double a_y)
	{
		auto s = current();
		s.x = a_x;
		s.y = a_y;
		clamp(s);
		logs::info("predict: overlay placed at {:.0f}%, {:.0f}%", s.x * 100.0, s.y * 100.0);
		changed(s);
	}

	json chosen_message()
	{
		json keys = json::array();
		for (const auto& e : extras()) {
			if (api::chosen(e.key)) {
				keys.push_back(e.key);
			}
		}
		return { { "kind", "vc_chosen" }, { "keys", keys }, { "powers", api::chosen_only("powers") }, { "shouts", api::chosen_only("shouts") } };
	}

	void reveal()
	{
		double secs;
		{
			std::scoped_lock lock(g_lock);
			if (!g_set.enabled) {
				return;
			}
			secs = g_set.reveal;
		}
		logs::info("predict: the opener was said");
		page::overlay({ { "kind", "vc_predict_reveal" }, { "secs", secs } });
	}

	void sit(const std::string& a_text, float a_seconds)
	{
		{
			std::scoped_lock lock(g_lock);
			if (!g_set.enabled) {
				return;
			}
			g_lastGuess.clear();
		}
		page::overlay({ { "kind", "vc_predict_sit" }, { "text", a_text }, { "secs", a_seconds } });
	}
}
