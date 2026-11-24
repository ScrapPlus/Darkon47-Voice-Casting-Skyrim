#pragma once

// Game side of the built-in recogniser. Takes the known spells from Papyrus and, for each phrase the
// recogniser settles, casts the spell itself on the next main-thread task (about one frame), without
// a round trip through Papyrus. Papyrus hears about it afterwards for the messages:
//
//   "VoiceCasting_Cast"   strArg "reason|key|heard text" (reason "" = cast), numArg ms from hearing to cast
//   "VoiceCasting_Heard"  strArg "key|heard text", numArg confidence: what the DLL leaves to Papyrus
//                         (stop words, concentration spells, powers, dry run, unsure recognitions)
//   "VoiceCasting_SpellsChanged"  the player learned a spell (the game's SpellsLearned event)
//   "VoiceCasting_ChannelEnded"   strArg why: a concentration spell's channel stopped
//
// Concentration spells are channelled here too (see Channel in listen.cpp), also when Papyrus asks.
namespace hearing
{
	// rebuilds the recogniser's phrase list (after a spell is deregistered or registered again)
	void refresh_phrases();

	// hands the recogniser its options again, with the API's current modifier words
	void refresh_options();

	bool is_listening();
	// MCM "Command certainty": the recogniser's confidence a mod's command phrase needs (0: default 0.8)
	void set_command_confidence(float a_confidence);
	// a cast a Papyrus mod held (api::park) goes ahead, on the main thread
	void release_cast(std::int32_t a_id);

	void set_vocabulary(const std::vector<std::string>& a_keys, const std::vector<std::string>& a_codes, const std::vector<std::string>& a_names);
	void set_options(int a_fire, float a_minConfidence, float a_tolerance);
	void set_listening(bool a_listening);

	// Bind mode. Bound phrases (per spell key; chants of plain syllables or ordinary words) are
	// listened for alongside the spells' own. capture(1 or 2) reports the next thing said as
	// "VoiceCasting_Captured", strArg "chant|zu ra ki ba" or "words|by winter's teeth", numArg the
	// recogniser's confidence; it opens the microphone for that even outside cast mode.
	void set_bindings(const std::vector<std::string>& a_keys, const std::vector<std::string>& a_phrases);
	void capture(int a_mode);  // 0 off, 1 words, 2 chant (recog::Capture)

	// casts a known spell by key on the next main-thread task; the result comes as "VoiceCasting_Cast"
	void cast_key(const std::string& a_key, const std::string& a_text);
	void stop_channel();
	bool is_channeling();

	// the player's spells (own, base, race) as one number that changes whenever any of them does
	std::uint32_t spell_signature();

	// kDataLoaded: watches the player's instant caster, so helper spells a shaped spell's scripts
	// cast are shaped alike (linked casts)
	void install_hooks();

	// the MCM's settings kept in MCM Helper's file: listenPaused, listenUnfocused, shouts,
	// dragonWords, englishWords, shoutNames, shoutCooldown, powers, powerCooldown, linkedCasts
	void set_setting(const std::string& a_name, float a_value);

	// the player's shouts and powers, "key|name|kind|phrase; phrase" (phrases "" when not listened for)
	std::vector<std::string> extra_lines();

	// the recogniser's engine, microphone, state and what it last heard, for the MCM
	std::string status();

	// 0.11.3, training (train.cpp). Everything the recogniser listens for that casts something, as
	// in play: kind "incantation" or "name" (a spell's own), "phrase" (the player's), "shout" or
	// "power" (their words or names). words: ordinary words, whose pronunciation Windows knows (not
	// an incantation's syllables or the dragon language), so Windows may adapt from them. Game thread.
	struct Spoken
	{
		std::string key;
		std::string text;
		std::string label;  // the spell, shout or power it casts
		std::string kind;
		bool        words = false;
	};
	std::vector<Spoken> spoken();
	// what a key casts, by name ("" when unknown). Game thread.
	std::string label_of(const std::string& a_key);
	// recog::trial, with the recogniser started
	void trial(bool a_on, const std::string& a_feedback, unsigned a_timeout_ms);

	// A voice cast with metamagic casts a shaped copy of its spell (listen.cpp, shaped). For scripts
	// that cast a second spell on its behalf: a_other with the multipliers of a_cast when a_cast is
	// such a copy, else a_other. Any thread.
	RE::SpellItem* shaped_like(RE::SpellItem* a_cast, RE::SpellItem* a_other);
	// a copy of a_spell with these multipliers (kept for the session); a_spell itself when nothing changes
	RE::SpellItem* shaped_copy(RE::SpellItem* a_spell, float a_magnitude, float a_duration, float a_area);
}
