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

	// 0.18.0: "A broken word sets off a mishap, and the spell still goes off": a cast whose words
	// broke is cast anyway when what was said (or what is left) is a phrase, with a mishap besides
	bool mishap_and_cast();
	// 0.18.0: "A mishap as a word breaks": the mishap comes at the break, none at the phrase's end
	bool mishap_on_break();

	// 0.16.0, words kept up until they are used. 0.17.0: they are runes like the others, hurt by what
	// hurts the words being said, and a kept rune that breaks loses what it holds. Any thread.
	//
	// Modifier words said by themselves, held for the next cast for a_seconds: their runes stay (with
	// the wounds they took as they were said), and used up at the cast. A held modifier whose rune
	// broke is not applied (listen's with_pending asks modifier_broken).
	void hold_modifiers(const std::vector<std::string>& a_ids, float a_seconds);
	void modifiers_used();
	bool modifier_broken(const std::string& a_id);

	// The lines of recitations read so far (predict::recitations, when they change): each line's
	// runes stay until the recitation is spent or reset. One that breaks is no longer read
	// (api::unread_chunk).
	struct ReadLines
	{
		std::string              id;
		std::vector<std::string> chunks;
		std::vector<int>         heard;
	};
	void recitations_held(const std::vector<ReadLines>& a_recs);

	// 0.17.0: a phrase stopped part way ("psyche", of "psyche blast" and "psyche hammer") sits for
	// a_seconds: its runes stay, wounds and all, and the next phrase that finishes it takes them up
	// again (the recogniser puts the two together; see recog's Options::sit). drop_part: it lapsed
	// or something else was said.
	void hold_part(float a_seconds);
	void drop_part();

	// "Let a phrase sit": seconds a part may wait (0: off); listen hands it to the recogniser
	float sit_seconds();

	// tongue-tied (a mishap): voice casting is silent for a while. Any thread.
	bool tongue_tied();

	// main thread: the words of a cast broke and what was left casts nothing. Picks a mishap by
	// weight, offers it to the "mishap" hooks, carries it out.
	// 0.14.0: a_modifiers, the modifier ids that were meant (broken ones too); a_wordsBroken and
	// a_wordsTotal, of the whole phrase. They measure how bad it is (severity).
	// 0.18.0: a_cost, the magicka it is measured by when there is no spell (a rune broken mid-phrase); -1: the spell's
	void mishap(RE::SpellItem* a_intended, const std::string& a_key, const std::string& a_heard, const std::string& a_left, const std::string& a_broken,
		const std::vector<std::string>& a_modifiers, int a_wordsBroken, int a_wordsTotal, double a_cost = -1.0);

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
