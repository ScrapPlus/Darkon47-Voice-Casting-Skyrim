#pragma once

// 0.13.0: spell runes. While the player speaks, each word heard so far hangs in the air beside them
// as a rune (in a script of their choosing), with the words that can still come shown faintly ahead.
// Optionally the runes can be hurt: damage the player takes while speaking lands on the spoken
// words (which ones, and how much, is set on the "Spell Runes" page), and a word whose rune breaks
// is gone from the cast. What is left may still be a phrase (another spell's, perhaps); when it is
// not, the cast goes wrong in one of several ways (mishaps), chosen by weight. Other mods can add
// mishaps of their own (IVoiceCasting::RegisterMishap, VoiceCastingApi.RegisterMishap) and change
// or cancel the chosen one (the "mishap" event).
//
// Drawn by page/overlay.html and page/runes.js on Magelight UI or Prisma UI, like the prediction
// overlay; settings in Data/SKSE/Plugins/VoiceCasting/Runes.json.
#include "../include/VoiceCastingAPI.h"

namespace runes
{
	// kDataLoaded: read Runes.json, add the settings page, watch hits, start the tick
	void on_data_loaded();

	// the overlay view (re)loaded: send it everything (game thread)
	void resend();

	// the recogniser's running guess, the words so far (any thread)
	void guess(const std::string& a_text);

	// How a phrase ended, word by word: the result's words (its text, without modifier words) and
	// which of them were broken, and the broken words that are none of them (modifier words).
	struct Ending
	{
		std::vector<std::string> words;
		std::vector<bool>        broken;
		std::vector<std::string> lost;
		bool                     any = false;  // anything broken at all
	};
	// the recogniser settled a phrase (final, or early: then the guesses until its after-early
	// result are the same phrase); any thread. Empty (any false) while damage is off.
	Ending finish(const std::string& a_text, bool a_early);
	void   after_early();

	// "Leftover words may cast another spell"
	bool leftovers_cast();

	// 0.16.0, words kept up until they are used: modifier words said by themselves, held for the next
	// cast for a_seconds (the overlay adds them to the circle), and used up or dropped ("" text);
	// and whether any recitation has lines read (predict::recitations, when they change). Any thread.
	void hold_modifiers(const std::string& a_text, float a_seconds);
	void modifiers_used();
	void recitations_held(bool a_any);

	// tongue-tied (a mishap): voice casting is silent for a while. Any thread.
	bool tongue_tied();

	// main thread: the words of a cast broke and what was left casts nothing. Picks a mishap by
	// weight, offers it to the "mishap" hooks, carries it out.
	// 0.14.0: a_modifiers, the modifier ids that were meant (broken ones too); a_wordsBroken and
	// a_wordsTotal, of the whole phrase. They measure how bad it is (severity).
	void mishap(RE::SpellItem* a_intended, const std::string& a_key, const std::string& a_heard, const std::string& a_left, const std::string& a_broken,
		const std::vector<std::string>& a_modifiers, int a_wordsBroken, int a_wordsTotal);

	// 0.15.0: what the Spell Runes page says of a mishap ("" back to the default); kept by id
	bool set_mishap_description(const std::string& a_id, const std::string& a_text);

	// 0.14.0: a mishap is only picked at a severity within a_min..a_max (kept by id, so it can come first)
	bool set_mishap_severity(const std::string& a_id, float a_min, float a_max);
	// 0.14.0: a value of the last mishap's "mishap" event (Papyrus GetMishapFloat/String)
	double      last_mishap_number(const std::string& a_name);
	std::string last_mishap_text(const std::string& a_name);

	// the API: "" when added, else why not
	std::string register_mishap(const std::string& a_id, const std::string& a_name, float a_weight, VoiceCastingAPI::Hook a_hook, void* a_user);
	bool        unregister_mishap(const std::string& a_id);
}
