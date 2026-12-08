#pragma once

// The built-in recogniser: Windows speech recognition (SAPI, in-process) listening for a fixed list
// of phrases, so it never has to turn an incantation into English the way dictation does. Plain
// C++ on purpose: this file and recog.cpp see Windows headers and nothing of CommonLib, which keeps
// them out of each other's way and lets the test tool (test/recotest.cpp) use them on WAV files.
//
// Speed: incantations go into the grammar one syllable per word, so the engine's running guesses
// (hypotheses) grow a syllable at a time while the player speaks. A phrase can be reported from
// such a guess instead of waiting for the silence after it (see Options::fire).

#include <functional>
#include <string>
#include <vector>

namespace recog
{
	struct Phrase
	{
		std::string key;      // what a match reports back ("Plugin.esp|0x000D62", "stop")
		std::string text;     // the words to listen for
		bool        chanted;  // an incantation: CV syllables with their own pronunciation, not the dictionary's
		bool        listed = false;  // a chant always in the grammar (a bound phrase), even when incantations are heard as syllables
		bool        dragon = false;  // words of the dragon language (a shout): each is said as its spelling reads (dragon_prons)
		bool        wait = false;    // never fires from a running guess: ordinary words (a power's name, a shout's translation) or a single word
	};

	enum class Fire
	{
		kFinished = 0,     // only when the engine is done with the phrase (after the trailing silence)
		kComplete = 1,     // as soon as a running guess holds the whole phrase, and no longer phrase starts with it
		kUnambiguous = 2,  // as soon as the syllables so far (at least two) fit only one spell
	};

	struct Options
	{
		Fire fire = Fire::kComplete;
		int  response_ms = 250;  // silence that ends a phrase (only matters for kFinished, and prefixes)

		// Hear incantations as syllables (a root syllable, then 2 or more others; see the alphabet below)
		// instead of listing each chanted phrase in the grammar. Chanted phrases still decide what a
		// heard sequence means and when it can fire early; one that matches none is reported with
		// Heard::syllables for the caller to look up in the full table. Off: chanted phrases are
		// listed in the grammar as before.
		bool any_incantation = true;

		// The syllables incantations are made of, as consonants x vowels: the first syllable's (the
		// school root) and the rest's. VC_Incant builds every code from these (0.7.0: chosen as the
		// sounds this recogniser confuses least, test/confusion.ps1); the test tool can try others.
		std::string root_consonants = "klzdr";
		std::string consonants = "bdfklrsz";
		std::string vowels = "aiu";
		int         max_syllables = 6;

		// A heard sequence that is no listed incantation casts the nearest one only when that one is
		// at least this much nearer than the next (in slips: a vowel 0.5, a consonant up to 1).
		// test/alphabet.ps1: 0.5 and 1 both cast no wrong spell in 120 tries; 0.5 heard a few more, and
		// in game "la di za" (a vowel slip from "la du za") must beat "la zi za" (a consonant slip).
		float fuzzy_margin = 0.5f;

		// How far a heard sequence may be from the nearest incantation and still cast it, as a multiple
		// of the default allowance (0.5 slip points per syllable + 0.5: 2 for three syllables). 0: only
		// an exact match; 1: the default; 2: twice the slips. MCM "Match tolerance" (0.8.5).
		float fuzzy_tolerance = 1.0f;

		// Modifier words other mods register (the API, 0.9.0): id -> words, lowercase. Up to three
		// may come before and after any phrase. They are taken off what was heard before it is
		// matched, and reported in Heard::modifiers. While there are any, no phrase fires on a
		// running guess: the cast waits for the phrase's end, so words after it are heard.
		std::vector<std::pair<std::string, std::string>> modifiers;

		// Recitations other mods register (the API, 0.9.1): a passage split into short chunks, each
		// a few words, lowercase. Any run of chunks is heard ("a passage read aloud"), and reported
		// as Heard::recitation with the chunks' numbers; reading pauses split it into several.
		struct Recitation
		{
			std::string              id;
			std::vector<std::string> chunks;
			bool operator==(const Recitation&) const = default;
		};
		std::vector<Recitation> recitations;

		// No phrase fires on a running guess: the cast waits for the phrase's end (the short pause
		// after it). Set while a recitation is being read (a spell's name may start a sentence of
		// it) or when a mod asks (words it registered may follow an incantation). Not part of the
		// grammar, so changing it is cheap.
		bool wait_for_end = false;

		// Modifier words may be said by themselves, ahead of a spell (the API's SetModifierHold): such
		// a phrase is reported with Heard::modifiers_only, and the caller keeps the words for the next
		// cast. Part of the grammar.
		bool modifier_alone = false;

		// 0.17.0: a phrase may stop part way and sit, to be finished by the next phrase ("psyche" ...
		// "blast"): for this long (0: off). The grammar then also hears the first and last parts of
		// each listed phrase (word by word; incantations a syllable at a time). A phrase that only
		// begins one is reported with Heard::sat and kept; within sit_ms, the next is heard joined to
		// it (its running guesses too, when the two together lead somewhere).
		int sit_ms = 0;
	};

	enum class Kind
	{
		kFinal,       // the engine's finished recognition
		kEarly,       // fired from a running guess
		kAfterEarly,  // the finished recognition of a phrase that already fired early (for logs and tests)
		kCapture,     // what was said while capturing a phrase to bind (capture())
		kHint,        // a running guess that begins with modifier words: Heard::modifiers is those so far
		kTrial,       // 0.11.3: what a trial heard (trial()): matched as in play, never cast; text "" when nothing was
		kGuess,       // 0.12.0: every running guess while a phrase is being said (text so far, key ""), for the
		              // prediction overlay; never cast. Not sent while capturing or in a trial.
	};

	struct Heard
	{
		std::string key;  // "" for ordinary speech (the grammar's decoy)
		std::string text;
		float       confidence;  // the engine's own 0..1 (finished recognitions only; guesses report 1)
		Kind        kind;
		double      audio_ms;  // how far into the audio input the engine was when it reported this
		double      lag_ms;    // of that, how much came after the phrase's last sound (-1 unknown)
		bool        syllables = false;  // no listed phrase, but heard as incantation syllables ("ka ri la")
		bool        nearest = false;    // key is the listed incantation nearest to text, not an exact match
		std::vector<std::string> modifiers;  // ids of the modifier words heard around it, in order (text is without them)
		std::string              recitation;  // a recitation's id when what was heard was its chunks, not a spell
		std::vector<int>         chunks;      // those chunks' numbers, in the order heard
		bool                     modifiers_only = false;  // nothing but modifier words was said (Options::modifier_alone)
		bool                     adapted = false;         // kTrial: Windows took the trial's feedback text (it adapts to the voice)
		bool                     timed_out = false;       // kTrial: nothing at all was said before the trial's time ran out
		bool                     sat = false;           // 0.17.0: it only began a phrase; kept (text) to be finished
		bool                     joined = false;        // 0.17.0: a phrase that sat, finished by this one (text is both)
		bool                     dropped_part = false;  // 0.17.0: a phrase was sitting, and this didn't finish it
	};

	using HeardFn = std::function<void(const Heard&)>;
	using LogFn = std::function<void(const std::string&)>;

	// Starts the recogniser thread. An empty wav listens to the default microphone; a path reads
	// that file instead and stops at its end (the test tool). Safe to call once.
	bool start(HeardFn a_heard, LogFn a_log, const std::wstring& a_wav = {});
	void stop();

	// Replaces the phrase list; takes effect within a moment, also while listening.
	void set_phrases(std::vector<Phrase> a_phrases);
	void set_options(const Options& a_options);

	// The microphone is only open while listening (cast mode); off releases it.
	void set_listening(bool a_listening);

	// Bind mode: the next thing said is reported once as Kind::kCapture instead of being matched.
	// The spell phrases are switched off meanwhile; it is heard either as ordinary words (Windows
	// dictation) or as free syllables from a wide alphabet (Heard::syllables): dictation would turn a
	// made-up chant into words ("zoo rah kee bah" -> "due rocky bought"), so the player picks. Opens
	// the microphone for the capture even when not listening. Ends by itself after one phrase.
	enum class Capture
	{
		kOff = 0,
		kWords = 1,  // Windows dictation: "by winter's teeth"
		kChant = 2,  // free syllables: "zu ra ki ba"
	};
	void capture(Capture a_mode);

	// 0.11.3, training: the next phrase said is reported once as Kind::kTrial, matched against the
	// phrase list just as in play (no running guess fires, nothing is cast); with nothing said for
	// a_timeout_ms, a kTrial with empty text and timed_out. A non-empty a_feedback is handed to Windows
	// as what was really said (ISpRecoResult2::SetTextFeedback), so its speech profile adapts to the
	// voice: only for ordinary words, whose pronunciation Windows already has. Opens the microphone
	// like capture(); ends a capture. trial(false) ends one.
	void trial(bool a_on, const std::string& a_feedback = {}, unsigned a_timeout_ms = 8000);

	// Waits until a WAV input has been fully read (test tool), or the timeout passes.
	bool wait_for_end(unsigned a_ms);

	// SRGS grammar text for a phrase list (exposed for the test tool).
	std::string grammar_xml(const std::vector<Phrase>& a_phrases, const Options& a_options = {});

	// bind mode's free-chant grammar (exposed for the test tool)
	std::string chant_grammar_xml();

	// SAPI phones for one CV syllable or word ("dobi" -> "d ow b iy"); "" if it is not plain CV.
	std::string cv_pronunciation(const std::string& a_word);

	// SAPI phones for a word of the dragon language, from its spelling: "fus" -> "f uw s", "f uh s"
	// and "f ah s"; "dah" -> "d aa". Up to six ways to say it (the romanisation leaves some vowels
	// open); none when the word holds something other than letters (it is left to the dictionary).
	std::vector<std::string> dragon_prons(const std::string& a_word);

	// "dafumusiki" -> "da fu mu si ki"
	std::string syllables(const std::string& a_word);
}
