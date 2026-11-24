#include "train.h"

#include "incant_core.h"
#include "listen.h"
#include "page.h"

namespace training
{
	namespace
	{
		using json = nlohmann::json;

		constexpr unsigned kTimeoutMs = 10000;     // a try with nothing said ends after this
		constexpr int      kAfterHitMs = 1200;    // the result stays on screen this long before the next try
		constexpr int      kAfterMissMs = 2200;

		struct Item
		{
			hearing::Spoken spoken;
			int             tries = 0;
			int             hits = 0;
			std::string     heard;       // the last try: what was heard ("" nothing)
			std::string     heardKey;
			std::string     heardLabel;  // what that casts
			float           confidence = 0.0f;
			bool            adapted = false;
			bool            nothing = false;  // the last try heard nothing at all
			// the last miss, kept when later tries are right (the results list shows what went wrong)
			std::string missHeard;
			std::string missLabel;
			bool        missNothing = false;
		};

		std::mutex        g_lock;
		std::vector<Item> g_items;
		std::size_t       g_index = 0;
		int               g_rep = 0;  // tries of the current item so far
		int               g_reps = 2;
		bool              g_active = false;
		bool              g_auto = true;
		bool              g_adapt = true;
		bool              g_lastHit = false;
		std::string       g_phase;  // "listening", "result", "done", "" (never run)
		std::string       g_mode;
		std::uint32_t     g_gen = 0;  // bumps with every step, so a stale timer or label lookup leaves it
		bool              g_bindTrial = false;
		std::uint32_t     g_run = 0;  // bumps with every start(), so a late label lookup can tell its run is gone

		bool is_words_mode(const hearing::Spoken& a_s) { return a_s.words; }

		int kind_order(const std::string& a_kind)
		{
			return a_kind == "phrase" ? 0 : a_kind == "name" ? 1 : a_kind == "power" ? 2 : a_kind == "shout" ? 3 : 4;
		}

		// under g_lock
		json state_json()
		{
			json items = json::array();
			for (const auto& it : g_items) {
				items.push_back({ { "label", it.spoken.label }, { "kind", it.spoken.kind }, { "text", it.spoken.text }, { "key", it.spoken.key }, { "words", it.spoken.words },
					{ "tries", it.tries }, { "hits", it.hits }, { "heard", it.heard }, { "heardLabel", it.heardLabel }, { "conf", it.confidence }, { "adapted", it.adapted },
					{ "missHeard", it.missHeard }, { "missLabel", it.missLabel }, { "missNothing", it.missNothing },
					{ "nothing", it.nothing } });
			}
			return { { "kind", "vc_train" }, { "active", g_active }, { "phase", g_phase }, { "mode", g_mode }, { "index", g_index }, { "rep", g_rep }, { "reps", g_reps },
				{ "auto", g_auto }, { "adapt", g_adapt }, { "hit", g_lastHit }, { "items", std::move(items) } };
		}

		void push_locked() { page::send(state_json()); }

		// under g_lock: listen for the current item
		void listen_locked()
		{
			++g_gen;
			g_phase = "listening";
			const auto& s = g_items[g_index].spoken;
			hearing::trial(true, g_adapt && s.words ? s.text : std::string{}, kTimeoutMs);
		}

		void finish_locked()
		{
			++g_gen;
			g_active = false;
			g_phase = "done";
			hearing::trial(false, {}, 0);
			int tries = 0, hits = 0;
			std::string missed;
			for (const auto& it : g_items) {
				tries += it.tries;
				hits += it.hits;
				if (it.tries > it.hits) {
					missed += (missed.empty() ? "" : ", ") + std::format("\"{}\" ({} {}/{}{})", it.spoken.text, it.spoken.label, it.hits, it.tries,
								  it.heard.empty() ? "" : ", heard \"" + it.heard + "\"");
				}
			}
			logs::info("training: {} of {} tries heard right{}{}", hits, tries, missed.empty() ? "" : "; missed: ", missed);
		}

		// under g_lock: the next try (the same item again, or the next item)
		void advance_locked(bool a_skip)
		{
			if (!g_active) {
				return;
			}
			if (a_skip || g_rep >= g_reps) {
				g_rep = 0;
				++g_index;
			}
			if (g_index >= g_items.size()) {
				finish_locked();
			} else {
				listen_locked();
			}
		}

		void send_papyrus(const std::string& a_str, float a_num)
		{
			SKSE::GetTaskInterface()->AddTask([a_str, a_num] {
				SKSE::ModCallbackEvent event{ "VoiceCasting_Trial", a_str.c_str(), a_num, nullptr };
				SKSE::GetModCallbackEventSource()->SendEvent(&event);
			});
		}
	}

	std::string start(const std::string& a_mode, int a_reps, bool a_adapt, bool a_auto, const std::string& a_key, const std::string& a_text)
	{
		std::vector<hearing::Spoken> chosen;
		if (a_mode == "missed") {
			std::scoped_lock lock(g_lock);
			for (const auto& it : g_items) {
				if (it.tries > it.hits) {
					chosen.push_back(it.spoken);
				}
			}
		} else {
			for (auto& s : hearing::spoken()) {
				const bool keep = a_mode == "all" || (a_mode == "words" && is_words_mode(s)) || (a_mode == "incantations" && !is_words_mode(s)) ||
				                  (a_mode == "one" && incant::lower(s.key) == incant::lower(a_key) && incant::lower(s.text) == incant::lower(a_text));
				if (keep) {
					chosen.push_back(std::move(s));
				}
			}
			if (a_mode == "one" && chosen.empty() && !a_key.empty() && !a_text.empty()) {
				// not (yet) in the list as it stands: tried anyway, it shows what it is heard as
				hearing::Spoken s;
				s.key = a_key;
				s.text = a_text;
				s.label = hearing::label_of(a_key);
				s.kind = "phrase";
				chosen.push_back(std::move(s));
			}
		}
		if (chosen.empty()) {
			return a_mode == "missed" ? "Nothing was missed last time." : "There is nothing of that kind to train: no known spells, or none answers to it.";
		}
		std::ranges::stable_sort(chosen, [](const auto& a, const auto& b) {
			return kind_order(a.kind) != kind_order(b.kind) ? kind_order(a.kind) < kind_order(b.kind) : a.label < b.label;
		});
		std::scoped_lock lock(g_lock);
		++g_run;
		g_items.clear();
		for (auto& s : chosen) {
			g_items.push_back({ std::move(s) });
		}
		g_index = 0;
		g_rep = 0;
		g_reps = std::clamp(a_reps, 1, 3);
		g_adapt = a_adapt;
		g_auto = a_auto;
		g_mode = a_mode;
		g_active = true;
		g_lastHit = false;
		g_bindTrial = false;
		logs::info("training: {} ({} items, {} tries each, {})", a_mode, g_items.size(), g_reps, a_adapt ? "Windows adapts from the words" : "no adapting");
		listen_locked();
		push_locked();
		return {};
	}

	void next()
	{
		std::scoped_lock lock(g_lock);
		if (!g_active) {
			return;
		}
		advance_locked(g_phase == "listening");  // skipping the one being listened for
		push_locked();
	}

	void again()
	{
		std::scoped_lock lock(g_lock);
		if (!g_active || g_index >= g_items.size()) {
			return;
		}
		if (g_rep > 0) {
			--g_rep;
		}
		listen_locked();
		push_locked();
	}

	void stop()
	{
		std::scoped_lock lock(g_lock);
		if (g_active) {
			finish_locked();
		} else if (g_bindTrial) {
			// bind mode's check, given up (VC_Core.EndBind)
			g_bindTrial = false;
			hearing::trial(false, {}, 0);
		}
		push_locked();
	}

	bool active()
	{
		std::scoped_lock lock(g_lock);
		return g_active;
	}

	void push()
	{
		std::scoped_lock lock(g_lock);
		push_locked();
	}

	std::string status()
	{
		std::scoped_lock lock(g_lock);
		if (g_phase.empty()) {
			return {};
		}
		if (g_phase == "done") {
			int tries = 0, hits = 0;
			for (const auto& it : g_items) {
				tries += it.tries;
				hits += it.hits;
			}
			return std::format("Done: {} of {} tries were heard as the right spell.", hits, tries);
		}
		const auto& it = g_items[g_index];
		const auto  where = std::format("{} of {}, try {} of {}", g_index + 1, g_items.size(), (std::min)(g_rep + (g_phase == "listening" ? 1 : 0), g_reps), g_reps);
		if (g_phase == "listening") {
			return std::format("Say \"{}\" ({}, {}). {}", it.spoken.text, it.spoken.label, it.spoken.kind, where);
		}
		if (it.nothing) {
			return std::format("Nothing was heard for \"{}\". {}", it.spoken.text, where);
		}
		if (g_lastHit) {
			return std::format("Heard \"{}\": right ({:.2f}). {}", it.heard, it.confidence, where);
		}
		return std::format("Heard \"{}\"{}, not {}. {}", it.heard, it.heardLabel.empty() ? std::string(" (nothing of yours)") : " (" + it.heardLabel + ")", it.spoken.label, where);
	}

	std::vector<std::string> results()
	{
		std::scoped_lock         lock(g_lock);
		std::vector<std::string> out;
		for (const auto& it : g_items) {
			out.push_back(std::format("{}\t{}\t{}\t{}\t{}\t{}\t{}", it.spoken.label, it.spoken.kind, it.spoken.text, it.tries, it.hits, it.missHeard, it.missLabel));
		}
		return out;
	}

	void bind_trial(const std::string& a_feedback)
	{
		{
			std::scoped_lock lock(g_lock);
			if (g_active) {
				finish_locked();
			}
			g_bindTrial = true;
		}
		hearing::trial(true, a_feedback, kTimeoutMs);
	}

	void on_trial(const recog::Heard& a_heard)
	{
		std::scoped_lock lock(g_lock);
		if (g_bindTrial) {
			g_bindTrial = false;
			send_papyrus(a_heard.timed_out ? std::string("|") : a_heard.key + "|" + a_heard.text, a_heard.confidence);
			return;
		}
		if (!g_active || g_phase != "listening" || g_index >= g_items.size()) {
			return;
		}
		auto&      it = g_items[g_index];
		const bool hit = !a_heard.key.empty() && incant::lower(a_heard.key) == incant::lower(it.spoken.key);
		++it.tries;
		++g_rep;
		it.hits += hit ? 1 : 0;
		it.heard = a_heard.text;
		it.heardKey = a_heard.key;
		it.heardLabel.clear();
		it.confidence = a_heard.confidence;
		it.adapted = it.adapted || a_heard.adapted;
		it.nothing = a_heard.timed_out;
		if (!hit) {
			it.missHeard = a_heard.text;
			it.missLabel.clear();
			it.missNothing = a_heard.timed_out;
		}
		g_lastHit = hit;
		g_phase = "result";
		const auto gen = ++g_gen;
		// what the wrong key casts is a game lookup: done on the game thread, then shown
		SKSE::GetTaskInterface()->AddTask([gen, run = g_run, index = g_index, key = a_heard.key, hit] {
			const auto label = hit || key.empty() ? std::string{} : hearing::label_of(key);
			std::scoped_lock lock(g_lock);
			if (run != g_run || index >= g_items.size()) {
				return;
			}
			if (!hit) {
				g_items[index].missLabel = label;
			}
			if (gen == g_gen) {
				g_items[index].heardLabel = label;
				push_locked();
			}
		});
		// the page moves on by itself, unless nothing was said (the player may have stepped away)
		if (g_auto && !a_heard.timed_out) {
			std::thread([gen, wait = hit ? kAfterHitMs : kAfterMissMs] {
				std::this_thread::sleep_for(std::chrono::milliseconds(wait));
				std::scoped_lock lock(g_lock);
				if (gen != g_gen) {
					return;
				}
				advance_locked(false);
				push_locked();
			}).detach();
		}
	}
}
