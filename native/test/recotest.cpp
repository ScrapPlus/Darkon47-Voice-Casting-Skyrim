// recotest <phrases.txt> <file.wav> [fire mode 0|1|2] [--listed] [--roots kltzm] [--consonants bdfklmrs] [--vowels aeiou] [--capture words|chant] [--xml]:
// runs the built-in recogniser over a WAV file and prints what it heard, one line per report:
//   HEARD <final|early|after>|<key>|<text>|<confidence>|<audio ms>|<lag ms>
// phrases.txt has one "key|text|chanted" line per phrase (chanted 1 = incantation).
#include "incant_core.h"
#include "recog.h"

#include <cstdio>
#include <iterator>
#include <fstream>
#include <string>
#include <string_view>

int wmain(int argc, wchar_t** argv)
{
	if (argc < 3) {
		std::fputs("usage: recotest <phrases.txt> <file.wav> [fire 0|1|2] [--listed] [--xml]\n", stderr);
		return 2;
	}
	std::vector<recog::Phrase> phrases;
	std::ifstream              in(argv[1]);
	for (std::string line; std::getline(in, line);) {
		const auto a = line.find('|');
		const auto b = line.find('|', a + 1);
		if (a == std::string::npos || b == std::string::npos) {
			continue;
		}
		// 0 words, 1 incantation, 2 bound chant (always listed), 3 dragon words (a shout), 4 words
		// that never fire early (a power's name, a shout's English words)
		const auto kind = line.substr(b + 1);
		recog::Phrase phrase{ line.substr(0, a), line.substr(a + 1, b - a - 1), kind == "1" || kind == "2", kind == "2" };
		phrase.dragon = kind == "3";
		phrase.wait = kind == "4";
		phrases.push_back(phrase);
	}
	recog::Options options;
	if (argc > 3) {
		options.fire = static_cast<recog::Fire>(_wtoi(argv[3]));
	}
	// the alphabet: --roots kltzm --consonants bdfklmrs --vowels aeiou
	const auto ascii = [](const wchar_t* a_text) {
		std::string out;
		for (; *a_text; ++a_text) {
			out += static_cast<char>(*a_text);
		}
		return out;
	};
	bool xml = false;
	auto capture = recog::Capture::kOff;
	for (int i = 4; i < argc; ++i) {
		const std::wstring_view arg = argv[i];
		if (arg == L"--listed") {
			options.any_incantation = false;  // incantations listed in the grammar, not heard as syllables
		} else if (arg == L"--capture" && i + 1 < argc) {
			// bind mode: report what is said (as "words" or a "chant") instead of matching it
			capture = std::wstring_view(argv[++i]) == L"chant" ? recog::Capture::kChant : recog::Capture::kWords;
		} else if (arg == L"--xml") {
			xml = true;
		} else if (arg == L"--roots" && i + 1 < argc) {
			options.root_consonants = ascii(argv[++i]);
		} else if (arg == L"--consonants" && i + 1 < argc) {
			options.consonants = ascii(argv[++i]);
		} else if (arg == L"--vowels" && i + 1 < argc) {
			options.vowels = ascii(argv[++i]);
		} else if (arg == L"--margin" && i + 1 < argc) {
			options.fuzzy_margin = static_cast<float>(_wtof(argv[++i]));
		} else if (arg == L"--tolerance" && i + 1 < argc) {
			options.fuzzy_tolerance = static_cast<float>(_wtof(argv[++i]));
		} else if (arg == L"--alone") {
			options.modifier_alone = true;  // modifier words said by themselves (SetModifierHold)
		} else if (arg == L"--wait") {
			options.wait_for_end = true;  // as when a mod holds SetWaitForPhraseEnd, or a passage is being read
		} else if (arg == L"--recitation" && i + 1 < argc) {
			// id=path of a text file, chunked as the API chunks it
			const std::wstring spec = argv[++i];
			const auto         eq = spec.find(L'=');
			if (eq != std::wstring::npos) {
				std::ifstream     in(std::wstring(spec.begin() + eq + 1, spec.end()), std::ios::binary);
				const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
				recog::Options::Recitation rec{ std::string(spec.begin(), spec.begin() + eq), incant::chunk_text(text) };
				for (std::size_t c = 0; c < rec.chunks.size(); ++c) {
					std::fprintf(stderr, "chunk %zu: %s\n", c, rec.chunks[c].c_str());
				}
				options.recitations.push_back(std::move(rec));
			}
		} else if (arg == L"--modifier" && i + 1 < argc) {
			// id=words, as the API registers them
			const std::wstring spec = argv[++i];
			const auto         eq = spec.find(L'=');
			if (eq != std::wstring::npos) {
				options.modifiers.emplace_back(std::string(spec.begin(), spec.begin() + eq), std::string(spec.begin() + eq + 1, spec.end()));
			}
		}
	}
	if (xml) {
		std::fputs(recog::grammar_xml(phrases, options).c_str(), stdout);
	}

	recog::start(
		[](const recog::Heard& h) {
			const char* kind = h.kind == recog::Kind::kHint ? "hint" : h.kind == recog::Kind::kEarly ? "early" : h.kind == recog::Kind::kAfterEarly ? "after" : h.kind == recog::Kind::kCapture ? (h.syllables ? "chant" : "words") : "final";
			std::string mods;
			for (const auto& m : h.modifiers) {
				mods += (mods.empty() ? "" : ",") + m;
			}
			std::string recited = h.recitation;
			for (const int c : h.chunks) {
				recited += " " + std::to_string(c);
			}
			std::printf("HEARD %s|%s|%s|%.2f|%.0f|%.0f|%s|%s%s\n", kind, h.key.c_str(), h.text.c_str(), h.confidence, h.audio_ms, h.lag_ms, mods.c_str(), recited.c_str(), h.modifiers_only ? "|alone" : "");
		},
		[](const std::string& s) { std::fprintf(stderr, "%s\n", s.c_str()); },
		argv[2]);
	recog::set_options(options);
	recog::set_phrases(std::move(phrases));
	if (capture != recog::Capture::kOff) {
		recog::capture(capture);
	}
	const bool ended = recog::wait_for_end(30000);
	recog::stop();
	return ended ? 0 : 1;
}
