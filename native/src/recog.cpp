#include "recog.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <mmreg.h>
#include <sapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <format>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>

using Microsoft::WRL::ComPtr;

namespace recog
{
	namespace
	{
		HeardFn      g_heard;
		LogFn        g_log;
		std::wstring g_wav;
		std::thread* g_thread = nullptr;  // never destroyed: a joinable std::thread at DLL unload ends the process
		HANDLE       g_wake = nullptr;  // auto-reset: something below changed

		std::mutex          g_lock;
		std::vector<Phrase> g_phrases;
		bool                g_phrasesDirty = false;
		Options             g_options;
		bool                g_optionsDirty = true;
		bool                g_listening = false;
		bool                g_listeningDirty = false;
		bool                g_quit = false;
		Capture             g_capture = Capture::kOff;
		bool                g_captureDirty = false;
		bool                g_trial = false;  // 0.11.3: trial()
		std::string         g_trialFeedback;
		unsigned            g_trialTimeout = 8000;
		bool                g_trialDirty = false;

		std::condition_variable g_endCv;
		bool                    g_ended = false;

		// the most common words of conversation (and of talking to followers), for the decoy below
		constexpr const char* kEveryday[] = {
			"the", "a", "an", "and", "or", "but", "if", "so", "to", "of", "in", "on", "at", "for", "with", "from", "by",
			"up", "down", "out", "over", "about", "i", "me", "my", "you", "your", "we", "us", "our", "he", "him",
			"his", "she", "her", "they", "them", "their", "it", "its", "this", "that", "these", "those", "here",
			"there", "what", "where", "when", "why", "who", "how", "is", "are", "was", "were", "be", "been", "am",
			"do", "does", "did", "have", "has", "had", "can", "could", "will", "would", "should", "shall", "may",
			"might", "must", "let", "go", "going", "come", "get", "give", "take", "make", "see", "look", "know",
			"think", "want", "need", "like", "tell", "say", "said", "talk", "help", "heal", "rest", "wait", "follow",
			"trade", "buy", "sell", "kill", "fight", "run", "walk", "stay", "leave", "find", "open", "close", "use",
			"not", "no", "yes", "yeah", "okay", "please", "thanks", "thank", "hello", "hi", "hey", "well", "now",
			"then", "just", "all", "some", "any", "one", "two", "good", "bad", "more", "very", "really", "again",
			"time", "way", "thing", "people", "man", "woman", "friend", "home", "house", "inn", "city", "road",
			"blacksmith", "dragon", "sword", "gold", "food", "drink", "night", "day", "back", "right", "left",
		};

		void log(const std::string& a_text)
		{
			if (g_log) {
				g_log(a_text);
			}
		}

		std::wstring widen(const std::string& a_text)
		{
			if (a_text.empty()) {
				return {};
			}
			const int    n = MultiByteToWideChar(CP_UTF8, 0, a_text.data(), static_cast<int>(a_text.size()), nullptr, 0);
			std::wstring out(static_cast<std::size_t>(n > 0 ? n : 0), L'\0');
			if (n > 0) {
				MultiByteToWideChar(CP_UTF8, 0, a_text.data(), static_cast<int>(a_text.size()), out.data(), n);
			}
			return out;
		}

		std::string narrow(const wchar_t* a_text)
		{
			if (!a_text) {
				return {};
			}
			const int len = WideCharToMultiByte(CP_UTF8, 0, a_text, -1, nullptr, 0, nullptr, nullptr);
			std::string out(len > 0 ? len - 1 : 0, '\0');
			if (len > 1) {
				WideCharToMultiByte(CP_UTF8, 0, a_text, -1, out.data(), len, nullptr, nullptr);
			}
			return out;
		}

		// lower case, letters/digits/apostrophes only, single spaces: the form both the grammar and
		// the engine's result text are compared in
		std::string normalise(const std::string& a_text)
		{
			std::string out;
			bool        space = false;
			for (const unsigned char c : a_text) {
				if (std::isalnum(c) || c == '\'' || c >= 0x80) {
					if (space && !out.empty()) {
						out += ' ';
					}
					space = false;
					out += static_cast<char>(c < 0x80 ? std::tolower(c) : c);
				} else {
					space = true;
				}
			}
			return out;
		}

		std::vector<std::string> split_words(const std::string& a_text)
		{
			std::vector<std::string> out;
			std::size_t              start = 0;
			while (start < a_text.size()) {
				auto end = a_text.find(' ', start);
				if (end == std::string::npos) {
					end = a_text.size();
				}
				if (end > start) {
					out.push_back(a_text.substr(start, end - start));
				}
				start = end + 1;
			}
			return out;
		}

		// Takes modifier words off both ends of a heard phrase, as many as were said, the longest that
		// fits first; returns their ids in the order they were said and leaves a_text as the rest.
		std::vector<std::string> take_modifiers(std::string& a_text, const Options& a_options)
		{
			std::vector<std::string> ids;
			if (a_options.modifiers.empty()) {
				return ids;
			}
			auto words = split_words(a_text);
			std::vector<std::pair<std::string, std::vector<std::string>>> mods;
			for (const auto& [id, phrase] : a_options.modifiers) {
				mods.emplace_back(id, split_words(phrase));
			}
			std::ranges::sort(mods, [](const auto& a, const auto& b) { return a.second.size() > b.second.size(); });
			const auto at = [&](std::size_t a_start, const std::vector<std::string>& a_mod) {
				if (a_mod.empty() || a_start + a_mod.size() > words.size()) {
					return false;
				}
				return std::equal(a_mod.begin(), a_mod.end(), words.begin() + a_start);
			};
			std::vector<std::string> before, after;
			std::size_t              head = 0, tail = words.size();
			for (;;) {
				bool took = false;
				for (const auto& [id, mod] : mods) {
					if (head + mod.size() < tail && at(head, mod)) {  // something must be left for the spell
						before.push_back(id);
						head += mod.size();
						took = true;
						break;
					}
				}
				if (!took) {
					break;
				}
			}
			for (;;) {
				bool took = false;
				for (const auto& [id, mod] : mods) {
					if (tail >= mod.size() && tail - mod.size() > head && at(tail - mod.size(), mod)) {
						after.insert(after.begin(), id);
						tail -= mod.size();
						took = true;
						break;
					}
				}
				if (!took) {
					break;
				}
			}
			std::string rest;
			for (std::size_t i = head; i < tail; ++i) {
				rest += (rest.empty() ? "" : " ") + words[i];
			}
			a_text = rest;
			ids = std::move(before);
			ids.insert(ids.end(), after.begin(), after.end());
			return ids;
		}

		// The modifier words a phrase so far begins with (a running guess: "magna magna ka" gives two),
		// so they can be shown while the rest is still being said.
		std::vector<std::string> leading_modifiers(const std::string& a_text, const Options& a_options)
		{
			std::vector<std::string> ids;
			const auto               words = split_words(a_text);
			std::vector<std::pair<std::string, std::vector<std::string>>> mods;
			for (const auto& [id, phrase] : a_options.modifiers) {
				mods.emplace_back(id, split_words(phrase));
			}
			std::ranges::sort(mods, [](const auto& a, const auto& b) { return a.second.size() > b.second.size(); });
			for (std::size_t head = 0; head < words.size();) {
				bool took = false;
				for (const auto& [id, mod] : mods) {
					if (!mod.empty() && head + mod.size() <= words.size() && std::equal(mod.begin(), mod.end(), words.begin() + head)) {
						ids.push_back(id);
						head += mod.size();
						took = true;
						break;
					}
				}
				if (!took) {
					break;
				}
			}
			return ids;
		}

		// every word of the phrase is a modifier word (said by themselves, ahead of a spell)
		bool only_modifiers(const std::string& a_text, const Options& a_options, std::vector<std::string>& a_ids)
		{
			if (a_options.modifiers.empty() || a_text.empty()) {
				return false;
			}
			a_ids = leading_modifiers(a_text, a_options);
			std::size_t words = 0;
			for (const auto& id : a_ids) {
				for (const auto& [other, phrase] : a_options.modifiers) {
					if (other == id) {
						words += split_words(phrase).size();
						break;
					}
				}
			}
			if (a_ids.empty() || words != split_words(a_text).size()) {
				a_ids.clear();
				return false;
			}
			return true;
		}

		// What was heard as a run of recitation chunks: the recitation most of them belong to and
		// their numbers in order, or false when the text is not made of chunks. The grammar only lets
		// whole chunks through, so this is splitting the text back into them.
		bool take_recitation(const std::string& a_text, const Options& a_options, std::string& a_id, std::vector<int>& a_chunks)
		{
			if (a_options.recitations.empty() || a_text.empty()) {
				return false;
			}
			const auto words = split_words(a_text);
			struct Piece
			{
				std::size_t              rec;
				int                      number;
				std::vector<std::string> words;
			};
			std::vector<Piece> pieces;
			for (std::size_t r = 0; r < a_options.recitations.size(); ++r) {
				const auto& chunks = a_options.recitations[r].chunks;
				for (std::size_t c = 0; c < chunks.size(); ++c) {
					pieces.push_back({ r, static_cast<int>(c), split_words(chunks[c]) });
				}
			}
			// reach[i]: the piece that ends a split of the first i words (-1 none), longest first
			std::vector<int> reach(words.size() + 1, -1);
			std::vector<std::size_t> from(words.size() + 1, 0);
			reach[0] = -2;
			for (std::size_t i = 0; i < words.size(); ++i) {
				if (reach[i] == -1) {
					continue;
				}
				for (std::size_t p = 0; p < pieces.size(); ++p) {
					const auto& w = pieces[p].words;
					const auto  end = i + w.size();
					if (w.empty() || end > words.size() || reach[end] != -1) {
						continue;
					}
					if (std::equal(w.begin(), w.end(), words.begin() + i)) {
						reach[end] = static_cast<int>(p);
						from[end] = i;
					}
				}
			}
			if (reach[words.size()] < 0) {
				return false;
			}
			std::vector<const Piece*> used;
			for (std::size_t at = words.size(); at > 0; at = from[at]) {
				used.insert(used.begin(), &pieces[reach[at]]);
			}
			std::unordered_map<std::size_t, int> votes;
			for (const auto* piece : used) {
				votes[piece->rec] += 1;
			}
			const auto best = std::ranges::max_element(votes, [](const auto& a, const auto& b) { return a.second < b.second; })->first;
			a_id = a_options.recitations[best].id;
			a_chunks.clear();
			for (const auto* piece : used) {
				if (piece->rec == best) {
					a_chunks.push_back(piece->number);
				}
			}
			return true;
		}

		// "ka ri la": a root syllable, then at least two more, all from the incantation alphabet
		bool is_incantation(const std::string& a_text, const Options& a_options)
		{
			const auto words = split_words(a_text);
			if (words.size() < 3) {
				return false;
			}
			for (std::size_t i = 0; i < words.size(); ++i) {
				const auto& w = words[i];
				const auto& consonants = i == 0 ? a_options.root_consonants : a_options.consonants;
				if (w.size() != 2 || consonants.find(w[0]) == std::string::npos || a_options.vowels.find(w[1]) == std::string::npos) {
					return false;
				}
			}
			return true;
		}

		// what the engine's result text looks like for a phrase: incantations one syllable per word
		std::string spoken_form(const Phrase& a_phrase)
		{
			const auto text = normalise(a_phrase.text);
			if (!a_phrase.chanted) {
				return text;
			}
			std::string out;
			for (const auto& word : split_words(text)) {
				const auto parts = cv_pronunciation(word).empty() ? word : syllables(word);
				out += (out.empty() ? "" : " ") + parts;
			}
			return out;
		}

		std::string xml_escape(const std::string& a_text)
		{
			std::string out;
			for (const char c : a_text) {
				switch (c) {
				case '&': out += "&amp;"; break;
				case '<': out += "&lt;"; break;
				case '>': out += "&gt;"; break;
				case '"': out += "&quot;"; break;
				case '\'': out += "&apos;"; break;
				default: out += c;
				}
			}
			return out;
		}

		std::wstring grammar_path()
		{
			wchar_t dir[MAX_PATH]{};
			GetTempPathW(MAX_PATH, dir);
			return std::wstring(dir) + L"VoiceCasting-grammar.xml";
		}

		// The phrase list as the event handler needs it: each phrase's words, and whether a longer
		// phrase starts with it (then a running guess that holds it may still be heading elsewhere).
		struct Entry
		{
			std::string              key;
			std::vector<std::string> words;
			bool                     chanted;
			bool                     wait = false;  // Phrase::wait
			bool                     prefix = false;
		};

		struct Index
		{
			std::vector<Entry>                           entries;
			std::unordered_map<std::string, std::size_t> byText;

			void build(const std::vector<Phrase>& a_phrases)
			{
				entries.clear();
				byText.clear();
				for (const auto& p : a_phrases) {
					auto form = spoken_form(p);
					if (form.empty() || byText.contains(form)) {
						continue;
					}
					byText.emplace(form, entries.size());
					entries.push_back({ p.key, split_words(form), p.chanted, p.wait });
				}
				for (auto& e : entries) {
					for (const auto& other : entries) {
						if (other.words.size() > e.words.size() && starts_with(other.words, e.words)) {
							e.prefix = true;
							break;
						}
					}
				}
			}

			static bool starts_with(const std::vector<std::string>& a_words, const std::vector<std::string>& a_head)
			{
				for (std::size_t i = 0; i < a_head.size(); ++i) {
					if (a_words[i] != a_head[i]) {
						return false;
					}
				}
				return true;
			}

			// 0.17.0: some phrase goes on past these words (they begin it); or begins with them (or is them)
			bool leads(const std::string& a_text) const
			{
				const auto words = split_words(a_text);
				return !words.empty() && std::ranges::any_of(entries, [&](const Entry& e) { return e.words.size() > words.size() && starts_with(e.words, words); });
			}
			bool begins(const std::string& a_text) const
			{
				const auto words = split_words(a_text);
				return !words.empty() && std::ranges::any_of(entries, [&](const Entry& e) { return e.words.size() >= words.size() && starts_with(e.words, words); });
			}

			const Entry* exact(const std::string& a_text) const
			{
				const auto it = byText.find(a_text);
				return it == byText.end() ? nullptr : &entries[it->second];
			}

			// How far a heard syllable is from an intended one, from the engine's slips measured on free
			// syllables (test/confusion.ps1): vowels slip most, then a few consonant pairs.
			static float syllable_cost(const std::string& a_heard, const std::string& a_meant)
			{
				if (a_heard == a_meant) {
					return 0.0f;
				}
				if (a_heard.size() != 2 || a_meant.size() != 2) {
					return 1.5f;
				}
				float cost = 0.0f;
				if (a_heard[0] != a_meant[0]) {
					constexpr std::string_view kNear[] = { "ml", "ts", "gd", "vb", "nl", "wl", "pb", "hk", "nr", "sz" };
					const std::string          pair{ a_meant[0], a_heard[0] };
					const std::string          back{ a_heard[0], a_meant[0] };
					const bool                 similar = std::ranges::any_of(kNear, [&](std::string_view p) { return p == pair || p == back; });
					cost += similar ? 0.75f : 1.0f;
				}
				if (a_heard[1] != a_meant[1]) {
					cost += 0.5f;
				}
				return cost;
			}

			// Edit distance in syllables: slips cost syllable_cost, a dropped or extra syllable 1 (the
			// engine splits or merges about one phrase in five).
			static float distance(const std::vector<std::string>& a_heard, const std::vector<std::string>& a_meant)
			{
				const auto         n = a_heard.size(), m = a_meant.size();
				std::vector<float> row(m + 1), next(m + 1);
				for (std::size_t j = 0; j <= m; ++j) {
					row[j] = static_cast<float>(j);
				}
				for (std::size_t i = 1; i <= n; ++i) {
					next[0] = static_cast<float>(i);
					for (std::size_t j = 1; j <= m; ++j) {
						next[j] = std::min({ row[j] + 1.0f, next[j - 1] + 1.0f, row[j - 1] + syllable_cost(a_heard[i - 1], a_meant[j - 1]) });
					}
					std::swap(row, next);
				}
				return row[m];
			}

			// The listed incantation a heard syllable sequence is nearest to, when it is near (a slip or
			// two) and clearly nearer than any other.
			const Entry* closest(const std::string& a_text, float a_margin, float a_tolerance = 1.0f) const
			{
				const auto   heard = split_words(a_text);
				const Entry* best = nullptr;
				float        bestCost = 1e9f, secondCost = 1e9f;
				for (const auto& e : entries) {
					if (!e.chanted || e.words.size() + 1 < heard.size() || heard.size() + 1 < e.words.size()) {
						continue;
					}
					// The same length: slips only. A dropped and an extra syllable together would let
					// "la du si" slide onto "la la du" as cheaply as a slip, so they count only when the
					// lengths differ (the engine split or merged a syllable).
					float cost = 0.0f;
					if (e.words.size() == heard.size()) {
						for (std::size_t i = 0; i < heard.size(); ++i) {
							cost += syllable_cost(heard[i], e.words[i]);
						}
					} else {
						cost = distance(heard, e.words);
					}
					if (cost < bestCost) {
						secondCost = bestCost;
						bestCost = cost;
						best = &e;
					} else if (cost < secondCost) {
						secondCost = cost;
					}
				}
				if (!best) {
					return nullptr;
				}
				// 2 for three syllables at tolerance 1; 0 allows only an exact match
				const float limit = a_tolerance * (0.5f * static_cast<float>(best->words.size()) + 0.5f);
				return bestCost <= limit && secondCost - bestCost >= a_margin ? best : nullptr;
			}


			// the phrase a running guess settles, if it settles one under this firing rule
			const Entry* settle(const std::string& a_text, Fire a_fire) const
			{
				if (a_fire == Fire::kFinished) {
					return nullptr;
				}
				if (const auto* e = exact(a_text); e && !e->prefix) {
					return e;
				}
				if (a_fire != Fire::kUnambiguous) {
					return nullptr;
				}
				const auto words = split_words(a_text);
				if (words.size() < 2) {
					return nullptr;
				}
				const Entry* only = nullptr;
				for (const auto& e : entries) {
					if (e.words.size() >= words.size() && starts_with(e.words, words)) {
						if (only && only->key != e.key) {
							return nullptr;
						}
						only = &e;
					}
				}
				return only;
			}
		};

		void free_event(SPEVENT& a_event)
		{
			if (a_event.elParamType == SPET_LPARAM_IS_OBJECT && a_event.lParam) {
				reinterpret_cast<IUnknown*>(a_event.lParam)->Release();
			} else if ((a_event.elParamType == SPET_LPARAM_IS_POINTER || a_event.elParamType == SPET_LPARAM_IS_STRING) && a_event.lParam) {
				CoTaskMemFree(reinterpret_cast<void*>(a_event.lParam));
			}
		}

		// the default token of a category, or the first matching a_attributes ("Language=409")
		ComPtr<ISpObjectToken> find_token(const wchar_t* a_category, const wchar_t* a_attributes)
		{
			ComPtr<ISpObjectTokenCategory> category;
			if (FAILED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&category))) ||
				FAILED(category->SetId(a_category, FALSE))) {
				return nullptr;
			}
			ComPtr<ISpObjectToken> token;
			if (a_attributes) {
				ComPtr<IEnumSpObjectTokens> tokens;
				if (SUCCEEDED(category->EnumTokens(a_attributes, nullptr, &tokens)) && tokens) {
					tokens->Next(1, &token, nullptr);
				}
			}
			if (!token) {
				wchar_t* id = nullptr;
				if (SUCCEEDED(category->GetDefaultTokenId(&id)) && id) {
					if (SUCCEEDED(CoCreateInstance(CLSID_SpObjectToken, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&token)))) {
						if (FAILED(token->SetId(nullptr, id, FALSE))) {
							token.Reset();
						}
					}
					CoTaskMemFree(id);
				}
			}
			return token;
		}

		std::string token_name(ISpObjectToken* a_token)
		{
			wchar_t*    id = nullptr;
			std::string out;
			if (a_token && SUCCEEDED(a_token->GetId(&id))) {
				out = narrow(id);
				CoTaskMemFree(id);
				if (const auto slash = out.rfind('\\'); slash != std::string::npos) {
					out = out.substr(slash + 1);
				}
			}
			return out;
		}

		// The default microphone, asking for its audio every 10 ms instead of SAPI's default 50, so
		// the engine sees the end of a syllable sooner.
		HRESULT open_microphone(ISpRecognizer* a_reco)
		{
			auto token = find_token(SPCAT_AUDIOIN, nullptr);
			if (!token) {
				return E_FAIL;
			}
			ComPtr<ISpAudio> audio;
			if (SUCCEEDED(token->CreateInstance(nullptr, CLSCTX_ALL, IID_PPV_ARGS(&audio)))) {
				SPAUDIOBUFFERINFO info{};
				if (SUCCEEDED(audio->GetBufferInfo(&info))) {
					log(std::format("recogniser: microphone buffer {} ms, notify every {} ms -> 10 ms", info.ulMsBufferSize, info.ulMsMinNotification));
					info.ulMsMinNotification = 10;
					info.ulMsEventBias = 0;
					audio->SetBufferInfo(&info);
				}
				log("recogniser: microphone " + token_name(token.Get()));
				return a_reco->SetInput(audio.Get(), TRUE);
			}
			log("recogniser: microphone " + token_name(token.Get()) + " (default buffering)");
			return a_reco->SetInput(token.Get(), TRUE);
		}

		void run()
		{
			CoInitializeEx(nullptr, COINIT_MULTITHREADED);
			{
				ComPtr<ISpRecognizer>  reco;
				ComPtr<ISpRecoContext> context;
				ComPtr<ISpRecoGrammar> grammar;
				ComPtr<ISpStream>      file;
				double                 bytesPerMs = 0.0;

				HRESULT hr = CoCreateInstance(CLSID_SpInprocRecognizer, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&reco));
				if (FAILED(hr)) {
					log(std::format("recogniser: Windows speech recognition is not available ({:#x})", static_cast<unsigned>(hr)));
					goto done;
				}
				if (auto engine = find_token(SPCAT_RECOGNIZERS, L"Language=409")) {
					reco->SetRecognizer(engine.Get());
					log("recogniser: engine " + token_name(engine.Get()));
				}

				if (!g_wav.empty()) {
					CoCreateInstance(CLSID_SpStream, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&file));
					hr = file ? file->BindToFile(g_wav.c_str(), SPFM_OPEN_READONLY, &SPDFID_WaveFormatEx, nullptr, 0) : E_FAIL;
					if (SUCCEEDED(hr)) {
						hr = reco->SetInput(file.Get(), TRUE);
					}
				} else {
					hr = open_microphone(reco.Get());
				}
				if (FAILED(hr)) {
					log(std::format("recogniser: no audio input ({:#x})", static_cast<unsigned>(hr)));
					goto done;
				}
				{
					GUID          formatId{};
					WAVEFORMATEX* format = nullptr;
					if (SUCCEEDED(reco->GetFormat(SPWF_INPUT, &formatId, &format)) && format) {
						bytesPerMs = format->nAvgBytesPerSec / 1000.0;
						CoTaskMemFree(format);
					}
				}

				if (FAILED(hr = reco->CreateRecoContext(&context)) || FAILED(hr = context->SetNotifyWin32Event())) {
					log(std::format("recogniser: no recognition context ({:#x})", static_cast<unsigned>(hr)));
					goto done;
				}
				{
					const ULONGLONG interest = SPFEI(SPEI_RECOGNITION) | SPFEI(SPEI_HYPOTHESIS) | SPFEI(SPEI_PHRASE_START) |
					                           SPFEI(SPEI_FALSE_RECOGNITION) | SPFEI(SPEI_END_SR_STREAM);
					context->SetInterest(interest, interest);
				}
				context->CreateGrammar(1, &grammar);
				reco->SetRecoState(g_wav.empty() ? SPRST_INACTIVE : SPRST_ACTIVE);

				// bind mode's grammars, loaded on first use: Windows dictation, and free chants
				ComPtr<ISpRecoGrammar> dictation, chant;
				bool                   dictationLoaded = false;

				{
					Index        index;
					Options      options;
					bool         listening = false, capturing = false, captured = false;
					Capture      captureMode = Capture::kOff;
					bool         trialing = false;  // 0.11.3: trial()
					std::string  trialFeedback;
					auto         trialEnd = std::chrono::steady_clock::now();
					// a trial's result: reported once, Windows told what was really said, the microphone back as it was
					auto finishTrial = [&](Heard& a_heard, ISpRecoResult* a_result) {
						trialing = false;
						a_heard.kind = Kind::kTrial;
						if (a_result && !trialFeedback.empty()) {
							ComPtr<ISpRecoResult2> result2;
							HRESULT                fb = a_result->QueryInterface(IID_PPV_ARGS(&result2));
							if (SUCCEEDED(fb)) {
								fb = result2->SetTextFeedback(widen(trialFeedback).c_str(), TRUE);
							}
							a_heard.adapted = SUCCEEDED(fb);
							if (FAILED(fb)) {
								log(std::format("recogniser: Windows did not take \"{}\" as feedback ({:#x})", trialFeedback, static_cast<unsigned>(fb)));
							}
						}
						context->SetAudioOptions(SPAO_NONE, nullptr, nullptr);
						if (g_wav.empty()) {
							reco->SetRecoState(listening || capturing ? SPRST_ACTIVE : SPRST_INACTIVE);
						}
						if (g_heard) {
							g_heard(a_heard);
						}
					};
					const Entry* fired = nullptr;  // what this phrase already fired as, from a running guess
					std::string  sitting;          // 0.17.0: a phrase stopped part way, waiting to be finished
					auto         sitUntil = std::chrono::steady_clock::now();
					auto sittingNow = [&] { return options.sit_ms > 0 && !sitting.empty() && std::chrono::steady_clock::now() < sitUntil; };
					std::size_t  hinted = 0;  // modifier words of this phrase already reported as a hint
					const HANDLE waits[2] = { context->GetNotifyEventHandle(), g_wake };
					for (;;) {
						WaitForMultipleObjects(2, waits, FALSE, 500);

						std::vector<Phrase> phrases;
						bool                reload = false, relisten = false, reoption = false, recapture = false, retrial = false;
						{
							std::scoped_lock lock(g_lock);
							if (g_quit) {
								break;
							}
							if (g_phrasesDirty) {
								phrases = g_phrases;
								reload = true;
								g_phrasesDirty = false;
							}
							if (g_optionsDirty) {
								if ((g_options.any_incantation != options.any_incantation || g_options.root_consonants != options.root_consonants || g_options.consonants != options.consonants || g_options.vowels != options.vowels || g_options.max_syllables != options.max_syllables || g_options.modifiers != options.modifiers || g_options.modifier_alone != options.modifier_alone || (g_options.sit_ms > 0) != (options.sit_ms > 0) ||
									     g_options.recitations != options.recitations) &&
									    !reload) {
									phrases = g_phrases;  // those options are part of the grammar
									reload = true;
								}
								options = g_options;
								reoption = true;
								g_optionsDirty = false;
							}
							if (g_listeningDirty) {
								listening = g_listening;
								relisten = true;
								g_listeningDirty = false;
							}
							if (g_captureDirty) {
								captureMode = g_capture;
								capturing = captureMode != Capture::kOff;
								recapture = relisten = true;
								g_captureDirty = false;
							}
							if (g_trialDirty) {
								trialing = g_trial;
								trialFeedback = g_trialFeedback;
								trialEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(g_trialTimeout);
								retrial = relisten = true;
								g_trialDirty = false;
								if (trialing && capturing) {  // a trial ends a capture
									captureMode = Capture::kOff;
									capturing = false;
									g_capture = Capture::kOff;
									recapture = true;
								}
							}
						}

						if (retrial) {
							// the result's audio is kept so Windows can adapt from it (SetTextFeedback)
							context->SetAudioOptions(trialing && !trialFeedback.empty() ? SPAO_RETAIN_AUDIO : SPAO_NONE, nullptr, nullptr);
							fired = nullptr;
							log(trialing ? "recogniser: trial: listening for one phrase" : "recogniser: trial over");
						}

						if (reoption) {
							reco->SetPropertyNum(L"ResponseSpeed", options.response_ms);
							reco->SetPropertyNum(L"ComplexResponseSpeed", options.response_ms);
							log(std::format("recogniser: fire mode {}, phrase end after {} ms of silence", static_cast<int>(options.fire), options.response_ms));
						}
						if (reload) {
							const auto path = grammar_path();
							{
								std::ofstream out(path, std::ios::binary | std::ios::trunc);
								out << grammar_xml(phrases, options);
							}
							fired = nullptr;
							index.build(phrases);
							grammar->SetRuleState(nullptr, nullptr, SPRS_INACTIVE);
							hr = grammar->LoadCmdFromFile(path.c_str(), SPLO_STATIC);
							if (SUCCEEDED(hr)) {
								grammar->SetRuleState(nullptr, nullptr, capturing ? SPRS_INACTIVE : SPRS_ACTIVE);
								log(std::format("recogniser: listening for {} phrases", index.entries.size()));
							} else {
								log(std::format("recogniser: grammar did not load ({:#x})", static_cast<unsigned>(hr)));
							}
						}
						if (recapture) {
							if (capturing && !dictationLoaded) {
								dictationLoaded = true;
								if (SUCCEEDED(context->CreateGrammar(2, &dictation)) && FAILED(dictation->LoadDictation(nullptr, SPLO_STATIC))) {
									log("recogniser: Windows dictation is not available; bind mode hears chants only");
									dictation.Reset();
								}
								const auto path = grammar_path() + L".chant.xml";
								{
									std::ofstream out(path, std::ios::binary | std::ios::trunc);
									out << chant_grammar_xml();
								}
								if (FAILED(context->CreateGrammar(3, &chant)) || FAILED(chant->LoadCmdFromFile(path.c_str(), SPLO_STATIC))) {
									log("recogniser: chant grammar did not load");
									chant.Reset();
								}
							}
							grammar->SetRuleState(nullptr, nullptr, capturing ? SPRS_INACTIVE : SPRS_ACTIVE);
							if (dictation) {
								dictation->SetDictationState(captureMode == Capture::kWords ? SPRS_ACTIVE : SPRS_INACTIVE);
							}
							if (chant) {
								chant->SetRuleState(nullptr, nullptr, captureMode == Capture::kChant ? SPRS_ACTIVE : SPRS_INACTIVE);
							}
							fired = nullptr;
							captured = false;
							log(captureMode == Capture::kWords ? "recogniser: capturing words to bind" : captureMode == Capture::kChant ? "recogniser: capturing a chant to bind" : "recogniser: capture over");
						}
						if (relisten && g_wav.empty()) {
							const bool open = listening || capturing || trialing;
							reco->SetRecoState(open ? SPRST_ACTIVE : SPRST_INACTIVE);
							log(open ? "recogniser: microphone open" : "recogniser: microphone closed");
						}

						if (trialing && std::chrono::steady_clock::now() >= trialEnd) {
							Heard none;
							none.confidence = 0.0f;
							none.audio_ms = -1.0;
							none.lag_ms = -1.0;
							none.timed_out = true;
							finishTrial(none, nullptr);
						}

						SPEVENT event{};
						ULONG   got = 0;
						while (SUCCEEDED(context->GetEvents(1, &event, &got)) && got == 1) {
							const bool guess = event.eEventId == SPEI_HYPOTHESIS;
							if (event.eEventId == SPEI_FALSE_RECOGNITION && trialing) {
								// something was said, but nothing on the list: a miss, with what it sounded like when the engine says
								Heard miss;
								miss.confidence = 0.0f;
								miss.audio_ms = -1.0;
								miss.lag_ms = -1.0;
								auto* result = reinterpret_cast<ISpRecoResult*>(event.lParam);
								wchar_t* text = nullptr;
								if (result && SUCCEEDED(result->GetText(SP_GETWHOLEPHRASE, SP_GETWHOLEPHRASE, FALSE, &text, nullptr)) && text) {
									miss.text = normalise(narrow(text));
								}
								CoTaskMemFree(text);
								finishTrial(miss, result);
							} else if (event.eEventId == SPEI_PHRASE_START) {
								fired = nullptr;
								hinted = 0;
							} else if ((guess || event.eEventId == SPEI_RECOGNITION) && event.lParam && !(guess && fired)) {
								auto*     result = reinterpret_cast<ISpRecoResult*>(event.lParam);
								SPPHRASE* phrase = nullptr;
								wchar_t*  text = nullptr;
								if (SUCCEEDED(result->GetPhrase(&phrase)) && SUCCEEDED(result->GetText(SP_GETWHOLEPHRASE, SP_GETWHOLEPHRASE, FALSE, &text, nullptr))) {
									Heard heard;
									heard.text = normalise(narrow(text));
									heard.audio_ms = bytesPerMs > 0.0 ? event.ullAudioStreamOffset / bytesPerMs : -1.0;
									const auto phraseEnd = phrase->ullAudioStreamPosition + phrase->ulAudioSizeBytes;
									heard.lag_ms = bytesPerMs > 0.0 && phrase->ulAudioSizeBytes ?
									                   (static_cast<double>(event.ullAudioStreamOffset) - static_cast<double>(phraseEnd)) / bytesPerMs :
									                   -1.0;
									const Entry* entry = nullptr;
									if (capturing) {
										if (!guess && !captured) {
											captured = true;
											heard.kind = Kind::kCapture;
											heard.confidence = phrase->Rule.SREngineConfidence;
											heard.syllables = phrase->ullGrammarID == 3;
											{
												std::scoped_lock lock(g_lock);  // one phrase per capture
												g_capture = Capture::kOff;
												g_captureDirty = true;
											}
											SetEvent(g_wake);
											if (g_heard && !heard.text.empty()) {
												g_heard(heard);
											}
										}
									} else if (guess) {
										// 0.17.0: after a part that sits, the guess is heard joined to it when the two lead somewhere
										bool join = false;
										if (sittingNow() && !trialing) {
											const auto both = sitting + " " + heard.text;
											if (index.begins(both)) {
												heard.text = both;
												join = true;
											}
										}
										// 0.12.0: the words so far, as they grow (the prediction overlay follows them)
										if (!trialing && g_heard) {
											Heard sofar;
											sofar.text = heard.text;
											sofar.confidence = 1.0f;
											sofar.kind = Kind::kGuess;
											sofar.audio_ms = heard.audio_ms;
											sofar.lag_ms = heard.lag_ms;
											g_heard(sofar);
										}
										// the modifier words said so far, reported as they grow, so they can be
										// shown before the spell is cast
										if (!options.modifiers.empty() && !trialing) {
											if (auto lead = leading_modifiers(heard.text, options); lead.size() > hinted) {
												hinted = lead.size();
												Heard hint;
												hint.text = heard.text;
												hint.confidence = 1.0f;
												hint.kind = Kind::kHint;
												hint.audio_ms = heard.audio_ms;
												hint.lag_ms = heard.lag_ms;
												hint.modifiers = std::move(lead);
												if (g_heard) {
													g_heard(hint);
												}
											}
										}
										// while a passage is being read, or a mod asked, a phrase is never fired early:
										// a spell's name may start a sentence of it, or a mod's words may still follow
										entry = options.wait_for_end || trialing ? nullptr : index.settle(heard.text, options.fire);
										if (entry && (entry->key.starts_with("cmd:") || entry->wait)) {
											// a mod's command phrase is ordinary words, which a running guess is
											// easily forced onto: it waits for the finished result and its confidence
											entry = nullptr;
										}
										heard.kind = Kind::kEarly;
										heard.confidence = 1.0f;
										fired = entry;
										if (entry && join) {
											heard.joined = true;
											sitting.clear();
										}
									} else if (take_recitation(heard.text, options, heard.recitation, heard.chunks)) {
										// a passage read aloud: no spell, reported for the recitation's progress
										heard.kind = fired ? Kind::kAfterEarly : Kind::kFinal;
										heard.confidence = phrase->Rule.SREngineConfidence;
										fired = nullptr;
									} else if (options.modifier_alone && only_modifiers(heard.text, options, heard.modifiers)) {
										// modifier words by themselves: the caller keeps them for the next cast
										heard.modifiers_only = true;
										heard.kind = fired ? Kind::kAfterEarly : Kind::kFinal;
										heard.confidence = phrase->Rule.SREngineConfidence;
										fired = nullptr;
									} else {
										heard.modifiers = take_modifiers(heard.text, options);
										// 0.17.0: a part that sits, finished by this phrase
										const bool waiting = !fired && sittingNow();
										if (waiting) {
											const auto both = sitting + " " + heard.text;
											entry = index.exact(both);
											if (!entry && options.any_incantation && is_incantation(both, options) && !index.leads(both)) {
												entry = index.closest(both, options.fuzzy_margin, options.fuzzy_tolerance);
												heard.nearest = entry != nullptr;
											}
											if (entry || index.leads(both)) {
												heard.text = both;
												heard.joined = entry != nullptr;
											}
										}
										if (!entry) {
											entry = index.exact(heard.text);
										}
										// a phrase that only begins one (and is none itself) sits, to be finished
										if (!entry && !fired && options.sit_ms > 0 && index.leads(heard.text)) {
											sitting = heard.text;
											sitUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(options.sit_ms);
											heard.sat = true;
										} else if (waiting && !heard.joined) {
											sitting.clear();
											heard.dropped_part = true;
										} else if (heard.joined) {
											sitting.clear();
										}
										if (!entry && !heard.sat && options.any_incantation && is_incantation(heard.text, options)) {
											entry = index.closest(heard.text, options.fuzzy_margin, options.fuzzy_tolerance);
											heard.nearest = entry != nullptr;
										}
										heard.kind = fired ? Kind::kAfterEarly : Kind::kFinal;
										heard.confidence = phrase->Rule.SREngineConfidence;
										fired = nullptr;
									}
									if (!capturing) {
										if (entry) {
											heard.key = entry->key;
										} else if (!guess && !heard.modifiers_only && !heard.sat) {
											heard.syllables = is_incantation(heard.text, options);
										}
										if (trialing) {
											if (!guess) {
												finishTrial(heard, result);
											}
										} else if (g_heard && (entry || !guess)) {
											g_heard(heard);
										}
									}
								}
								CoTaskMemFree(phrase);
								CoTaskMemFree(text);
							} else if (event.eEventId == SPEI_END_SR_STREAM) {
								std::scoped_lock lock(g_lock);
								g_ended = true;
								g_endCv.notify_all();
							}
							free_event(event);
						}
					}
				}
				reco->SetRecoState(SPRST_INACTIVE);
			}
		done:
			{
				std::scoped_lock lock(g_lock);
				g_ended = true;
				g_endCv.notify_all();
			}
			CoUninitialize();
		}
	}

	std::string cv_pronunciation(const std::string& a_word)
	{
		std::string out;
		for (const unsigned char raw : a_word) {
			const char  c = static_cast<char>(std::tolower(raw));
			const char* phone = nullptr;
			switch (c) {
			case 'a': phone = "aa"; break;  // father
			case 'e': phone = "eh"; break;  // bed
			case 'i': phone = "iy"; break;  // machine
			case 'o': phone = "ow"; break;  // go
			case 'u': phone = "uw"; break;  // rule
			case 'b': case 'd': case 'f': case 'k': case 'l': case 'm':
			case 'r': case 's': case 't': case 'z': case 'n': case 'p': case 'v':
			case 'g': case 'h': case 'w': case 'y':
				out += out.empty() ? "" : " ";
				out += c;
				continue;
			default:
				return {};
			}
			out += out.empty() ? "" : " ";
			out += phone;
		}
		return out;
	}

	std::vector<std::string> dragon_prons(const std::string& a_word)
	{
		// The dragon language as the games romanise it: doubled vowels are long, "ah" is the a of
		// father, "ei" and "ey" the a of day (Feim is "fame"), "au" the ow of now, "ir" and "ur" as
		// in fear and fur. Single i, o and u are said several ways by players (Fus as "foos" or
		// "fuss", Wuld as "would" or "wooled"), so each gives each of them; the engine takes
		// whichever the player says. (test/shouttest.ps1)
		struct Sound
		{
			std::string_view letters;
			std::string_view first;
			std::string_view second = {};  // "" when there is only one way
			std::string_view third = {};
		};
		static constexpr Sound kSounds[] = {
			{ "aa", "aa" }, { "ah", "aa" }, { "ae", "ay", "eh" }, { "ei", "ey", "ay" }, { "ey", "ey" }, { "ii", "iy" },
			{ "oo", "uw" }, { "uu", "uw" }, { "au", "aw" }, { "ir", "ih r", "iy r" }, { "ur", "er", "uh r" },
			{ "sh", "sh" }, { "th", "th" }, { "ch", "ch" }, { "zh", "zh" }, { "kh", "k" },
			{ "a", "aa" }, { "e", "eh" }, { "i", "ih", "iy" }, { "o", "ow", "ao" }, { "u", "uw", "uh", "ah" },
			{ "b", "b" }, { "d", "d" }, { "f", "f" }, { "g", "g" }, { "h", "h" }, { "k", "k" }, { "l", "l" },
			{ "m", "m" }, { "n", "n" }, { "p", "p" }, { "r", "r" }, { "s", "s" }, { "t", "t" }, { "v", "v" },
			{ "w", "w" }, { "y", "y" }, { "z", "z" }, { "j", "jh" }, { "q", "k" }, { "c", "k" }, { "x", "k s" },
		};
		std::string word;
		for (const unsigned char raw : a_word) {
			if (raw != '\'') {
				word += static_cast<char>(std::tolower(raw));
			}
		}
		std::vector<std::string> out{ std::string{} };
		for (std::size_t at = 0; at < word.size();) {
			const Sound* found = nullptr;
			for (const auto& sound : kSounds) {
				if (word.compare(at, sound.letters.size(), sound.letters) != 0) {
					continue;
				}
				// "ah", "ir" and "ur" only where the consonant closes the syllable ("dah", "nir"), not
				// where it opens the next one (the h of "aha", the r of "iro")
				if ((sound.letters == "ah" || sound.letters == "ir" || sound.letters == "ur") && at + 2 < word.size() && std::string_view("aeiou").find(word[at + 2]) != std::string_view::npos) {
					continue;
				}
				found = &sound;
				break;
			}
			if (!found) {
				return {};
			}
			at += found->letters.size();
			std::vector<std::string> next;
			for (const auto& soFar : out) {
				for (const auto phones : { found->first, found->second, found->third }) {
					if (!phones.empty() && next.size() < 6) {
						next.push_back(soFar + (soFar.empty() ? "" : " ") + std::string(phones));
					}
				}
			}
			out = std::move(next);
		}
		if (out.size() == 1 && out[0].empty()) {
			return {};
		}
		return out;
	}

	std::string syllables(const std::string& a_word)
	{
		std::string out;
		for (const unsigned char raw : a_word) {
			const char c = static_cast<char>(std::tolower(raw));
			out += c;
			if (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u') {
				out += ' ';
			}
		}
		while (!out.empty() && out.back() == ' ') {
			out.pop_back();
		}
		return out;
	}

	std::string grammar_xml(const std::vector<Phrase>& a_phrases, const Options& a_options)
	{
		// With the API's modifier words or recitations, the public rule is either the phrase with
		// any modifiers before and after it, or a run of recitation chunks (a passage read aloud);
		// with neither, it is the phrase alone, as before.
		const bool  mods = !a_options.modifiers.empty();
		const bool  recs = !a_options.recitations.empty();
		std::string out =
			"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
			"<grammar version=\"1.0\" xml:lang=\"en-US\" root=\"cast\" xmlns=\"http://www.w3.org/2001/06/grammar\"\n"
			"  xmlns:sapi=\"http://schemas.microsoft.com/Speech/2002/06/SRGSExtensions\" sapi:alphabet=\"x-microsoft-sapi\">\n";
		if (mods || recs) {
			const std::string modifier = mods ? "<item repeat=\"0-\"><ruleref uri=\"#modifier\"/></item>" : "";
			out += "<rule id=\"cast\" scope=\"public\"><one-of><item>" + modifier + "<ruleref uri=\"#phrase\"/>" + modifier + "</item>";
			if (recs) {
				out += "<item repeat=\"1-\"><ruleref uri=\"#recite\"/></item>";
			}
			if (mods && a_options.modifier_alone) {
				out += "<item repeat=\"1-\"><ruleref uri=\"#modifier\"/></item>";
			}
			out += "</one-of></rule>\n";
			if (mods) {
				out += "<rule id=\"modifier\"><one-of>";
				std::unordered_map<std::string, bool> said;
				for (const auto& [id, words] : a_options.modifiers) {
					const auto form = normalise(words);
					if (!form.empty() && said.emplace(form, true).second) {
						out += "<item>" + xml_escape(form) + "</item>";
					}
				}
				out += "</one-of></rule>\n";
			}
			if (recs) {
				out += "<rule id=\"recite\"><one-of>\n";
				std::unordered_map<std::string, bool> said;
				for (const auto& rec : a_options.recitations) {
					for (const auto& chunk : rec.chunks) {
						if (!chunk.empty() && said.emplace(chunk, true).second) {
							out += "<item>" + xml_escape(chunk) + "</item>\n";
						}
					}
				}
				out += "</one-of></rule>\n";
			}
			out += "<rule id=\"phrase\"><one-of>\n";
		} else {
			out += "<rule id=\"cast\" scope=\"public\"><one-of>\n";
		}
		std::unordered_map<std::string, bool> seen;
		for (const auto& p : a_phrases) {
			if (p.chanted && a_options.any_incantation && !p.listed) {
				continue;  // heard through the syllable path below; still matched by its text (Index)
			}
			const auto form = spoken_form(p);
			if (form.empty() || !seen.emplace(form, true).second) {
				continue;
			}
			// 0.17.0: with sitting, the first and last parts of a phrase of several words too
			const auto all = split_words(form);
			std::vector<std::pair<std::size_t, std::size_t>> spans{ { 0, all.size() } };
			if (a_options.sit_ms > 0) {
				for (std::size_t k = 1; k < all.size(); ++k) {
					spans.emplace_back(0, k);
					spans.emplace_back(k, all.size());
				}
			}
			for (const auto& [from, to] : spans) {
			if (from != 0 || to != all.size()) {
				std::string part;
				for (std::size_t i = from; i < to; ++i) {
					part += (part.empty() ? "" : " ") + all[i];
				}
				if (!seen.emplace(part, true).second) {
					continue;
				}
			}
			out += "<item>";
			for (std::size_t wi = from; wi < to; ++wi) {
				const auto& word = all[wi];
				if (p.dragon) {
					// a word of the dragon language: every way its spelling may be said
					const auto prons = dragon_prons(word);
					if (prons.size() == 1) {
						out += std::format("<token sapi:pron=\"{}\">{}</token> ", prons[0], word);
						continue;
					}
					if (prons.size() > 1) {
						out += "<one-of>";
						for (const auto& pron : prons) {
							out += std::format("<item><token sapi:pron=\"{}\">{}</token></item>", pron, word);
						}
						out += "</one-of> ";
						continue;
					}
				}
				const auto pron = p.chanted ? cv_pronunciation(word) : std::string{};
				if (pron.empty()) {
					out += xml_escape(word) + " ";
				} else {
					out += std::format("<token sapi:pron=\"{}\">{}</token> ", pron, word);
				}
			}
			out += "</item>\n";
			}
		}
		// Incantations: a root (school + tier), then 2 or more syllables. Every incantation is heard
		// this way, none is listed: the grammar is the same small set of syllables whatever the player
		// knows. The caller's phrase list only decides what a heard sequence means (Index).
		// Room for later: powers could get their own roots from consonants no school uses.
		if (a_options.any_incantation) {
			const auto choices = [&](const std::string& a_consonants) {
				std::string list = "<one-of>";
				for (const char c : a_consonants) {
					for (const char v : a_options.vowels) {
						const std::string syllable{ c, v };
						list += std::format("<item><token sapi:pron=\"{}\">{}</token></item>", cv_pronunciation(syllable), syllable);
					}
				}
				return list + "</one-of>";
			};
			out += std::format("<item>{}<item repeat=\"2-{}\">{}</item></item>\n", choices(a_options.root_consonants), a_options.max_syllables - 1, choices(a_options.consonants));
			if (a_options.sit_ms > 0) {
				// 0.17.0: an incantation's start (its root and a syllable or none), and the rest of one
				out += std::format("<item>{}<item repeat=\"0-1\">{}</item></item>\n", choices(a_options.root_consonants), choices(a_options.consonants));
				out += std::format("<item repeat=\"1-{}\">{}</item>\n", a_options.max_syllables - 1, choices(a_options.consonants));
			}
		}
		// Decoy: ordinary speech. Without it the engine forces "let me heal you" onto the nearest
		// incantation; with it, everyday words win and match no key, so nothing casts.
		out += "<item><ruleref special=\"GARBAGE\"/></item>\n<item repeat=\"1-8\"><one-of>";
		for (const auto* word : kEveryday) {
			out += std::format("<item>{}</item>", word);
		}
		out += "</one-of></item>\n</one-of></rule>\n</grammar>\n";
		return out;
	}

	bool start(HeardFn a_heard, LogFn a_log, const std::wstring& a_wav)
	{
		if (g_thread) {
			return true;
		}
		g_heard = std::move(a_heard);
		g_log = std::move(a_log);
		g_wav = a_wav;
		g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		g_thread = new std::thread(run);
		return true;
	}

	void stop()
	{
		if (!g_thread) {
			return;
		}
		{
			std::scoped_lock lock(g_lock);
			g_quit = true;
		}
		SetEvent(g_wake);
		g_thread->join();
		delete g_thread;
		g_thread = nullptr;
	}

	void set_phrases(std::vector<Phrase> a_phrases)
	{
		{
			std::scoped_lock lock(g_lock);
			g_phrases = std::move(a_phrases);
			g_phrasesDirty = true;
		}
		if (g_wake) {
			SetEvent(g_wake);
		}
	}

	void set_options(const Options& a_options)
	{
		{
			std::scoped_lock lock(g_lock);
			g_options = a_options;
			g_optionsDirty = true;
		}
		if (g_wake) {
			SetEvent(g_wake);
		}
	}

	std::string chant_grammar_xml()
	{
		// any 1-8 syllables from a wide alphabet: a made-up chant comes back as the syllables this
		// engine hears in the player's voice, which is what it will hear again when they cast
		std::string syllables = "<one-of>";
		for (const char c : std::string_view("bdfghklmnprstvwyz")) {
			for (const char v : std::string_view("aeiou")) {
				const std::string s{ c, v };
				syllables += std::format("<item><token sapi:pron=\"{}\">{}</token></item>", cv_pronunciation(s), s);
			}
		}
		syllables += "</one-of>";
		return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
		       "<grammar version=\"1.0\" xml:lang=\"en-US\" root=\"chant\" xmlns=\"http://www.w3.org/2001/06/grammar\"\n"
		       "  xmlns:sapi=\"http://schemas.microsoft.com/Speech/2002/06/SRGSExtensions\" sapi:alphabet=\"x-microsoft-sapi\">\n"
		       "<rule id=\"chant\" scope=\"public\"><item repeat=\"1-8\">" +
		       syllables + "</item></rule>\n</grammar>\n";
	}

	void capture(Capture a_mode)
	{
		{
			std::scoped_lock lock(g_lock);
			g_capture = a_mode;
			g_captureDirty = true;
		}
		if (g_wake) {
			SetEvent(g_wake);
		}
	}

	void trial(bool a_on, const std::string& a_feedback, unsigned a_timeout_ms)
	{
		{
			std::scoped_lock lock(g_lock);
			g_trial = a_on;
			g_trialFeedback = a_on ? a_feedback : std::string{};
			g_trialTimeout = (std::max)(a_timeout_ms, 1000u);
			g_trialDirty = true;
		}
		if (g_wake) {
			SetEvent(g_wake);
		}
	}

	void set_listening(bool a_listening)
	{
		{
			std::scoped_lock lock(g_lock);
			if (g_listening == a_listening) {
				return;
			}
			g_listening = a_listening;
			g_listeningDirty = true;
		}
		if (g_wake) {
			SetEvent(g_wake);
		}
	}

	bool wait_for_end(unsigned a_ms)
	{
		std::unique_lock lock(g_lock);
		return g_endCv.wait_for(lock, std::chrono::milliseconds(a_ms), [] { return g_ended; });
	}
}
