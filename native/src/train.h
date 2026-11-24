#pragma once

#include "recog.h"

// 0.11.3: voice training. The player says each thing that casts their spells (incantations, names,
// their own phrases, shouts' and powers' words) while the recogniser listens exactly as in play,
// with nothing cast; each try is judged by whether it was heard as the right spell. For ordinary
// words Windows is also told what was really said (recog::trial's feedback), so the speech profile
// adapts to the voice. The page shows it live ("train" messages, page.cpp); the MCM steps through it
// with TrainNext and reads TrainStatus / TrainResults.
//
// Bind mode uses one trial too: the second saying of a new phrase is checked against the phrase
// list (the new phrase in it) instead of being dictated a second time. Its result goes to Papyrus as
// "VoiceCasting_Trial": strArg "key|heard text" ("|" when nothing was said), numArg the confidence.
namespace training
{
	// a_mode "all", "words" (names, phrases, English words), "incantations" (and dragon words),
	// "missed" (the last run's misses), or "one" (a_key / a_text alone: a phrase's Test button).
	// a_reps tries of each (1 to 3); a_adapt tells Windows what was said; a_auto moves on by itself
	// after each try (the page; the MCM waits for next()). Game thread. Returns a message, "" when it started.
	std::string start(const std::string& a_mode, int a_reps, bool a_adapt, bool a_auto, const std::string& a_key = {}, const std::string& a_text = {});
	void        next();   // on to the next try (also skips the one being listened for)
	void        again();  // the current one once more
	void        stop();
	bool        active();

	// for the MCM: what to say now or what was heard, and one line per item of the last run:
	// "label\tkind\ttext\ttries\thits\tlast miss heard\twhat that casts"
	std::string              status();
	std::vector<std::string> results();
	// sends the page the whole state ("train")
	void push();

	// bind mode's check (VC_Core): one trial, its result as "VoiceCasting_Trial"
	void bind_trial(const std::string& a_feedback);

	// the recogniser's kTrial results (its thread)
	void on_trial(const recog::Heard& a_heard);
}
