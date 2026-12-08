#pragma once

// Voice Casting's API for SKSE plugins (VoiceCasting.dll 0.9.3 and later; API version 2; functions
// and events marked with a later version need that DLL: test functions with VC_API_HAS).
// Copy this header into your plugin; it needs nothing from Voice Casting to compile.
//
// LAYOUT PROMISE. Nothing in this header ever changes shape:
//   - Hooks receive an opaque Context and read or change its values by NAME ("magnitude",
//     "spell", ...). New values are new names; no struct of yours grows or shifts.
//   - IVoiceCasting begins with its own size. Functions are only ever added at its end, so a
//     plugin built against any version of this header works with every later DLL. To use a
//     function added after the version you require, test VC_API_HAS(api, Function) first.
//   - Events and value names are strings. One that a DLL doesn't know is refused (false), never
//     misread.
//
// Getting the interface, either way:
//   1. SKSE messaging. Register a listener for "VoiceCasting" in SKSEPlugin_Load:
//        SKSE::GetMessagingInterface()->RegisterListener("VoiceCasting", OnVoiceCastingMessage);
//      At kPostPostLoad Voice Casting sends one message of type kMessageInterface whose data is
//      an IVoiceCasting*.
//   2. Asking for it, any time after kPostLoad:
//        auto get = reinterpret_cast<VoiceCastingAPI::GetAPI_t>(
//            GetProcAddress(GetModuleHandleW(L"VoiceCasting"), "VoiceCasting_GetAPI"));
//        auto* api = get ? get(VoiceCastingAPI::kVersion) : nullptr;  // null: too old or not loaded
//
// Every hook runs on the game's main thread, synchronously: keep them short. Add hooks before
// kDataLoaded to see the first incantation build. docs/API.md lists every event and value.

#include <cstddef>
#include <cstdint>

namespace RE
{
	class SpellItem;
	class TESForm;
}

namespace VoiceCastingAPI
{
	inline constexpr std::uint32_t kVersion = 2;
	inline constexpr std::uint32_t kMessageInterface = 0x56434150;  // 'VCAP'

	// What a hook is handed: the event's values, by name. Only valid during the hook call.
	struct Context;

	// a_user is whatever you passed to AddHook
	using Hook = void (*)(Context* a_context, void* a_user);

	// Events (the a_event of AddHook). docs/API.md has each one's values and which can be set.
	namespace Event
	{
		inline constexpr const char* kHeard = "heard";                // anything the recogniser settled on, before it is acted on
		inline constexpr const char* kCommand = "command";            // one of your RegisterCommand phrases was said
		inline constexpr const char* kPreCast = "precast";            // a voice cast is about to happen: change anything about it
		inline constexpr const char* kPostCast = "postcast";          // it happened, or failed
		inline constexpr const char* kRegistration = "registration";  // a spell is given its incantation
		inline constexpr const char* kRecitation = "recitation";      // a recitation was read further, or went quiet
		inline constexpr const char* kBurstTick = "bursttick";        // each second of a concentration burst
		inline constexpr const char* kBurstEnd = "burstend";          // a burst ended
		inline constexpr const char* kListening = "listening";        // the microphone opened or closed (cast mode)
		// 0.10.0: modifier words were heard, before the spell they go with is cast: while the phrase
		// is still being said ("modifiers" grows word by word), or said by themselves and kept for
		// the next cast ("pending" 1; see SetModifierHold). For showing them ahead of the cast.
		inline constexpr const char* kModifiers = "modifiers";
		// 0.13.0: spell runes broke a cast's words and what was left casts nothing: a mishap is about
		// to happen. "mishap" (string, settable) is the one chosen by weight; set another id, or
		// "cancel" 1 for nothing at all. Read-only: spell, key, heard, left, broken, cost, skill.
		// 0.14.0 adds what was intended, read-only: magicka (what went into it), difficulty (the
		// spell's skill level plus its modifiers'), severity (0 to 2; under 0.35 minor, 0.75 and over
		// severe), wordsBroken, wordsTotal, modifiers ("wide,long", the ones meant).
		inline constexpr const char* kMishap = "mishap";
		// 0.14.0: before a mishap is picked, the failed cast is measured. Settable: "magicka" (the
		// cost, times Papyrus modifiers' cost multipliers) and "difficulty" (the costliest effect's
		// skill level, plus 15 per modifier); a metamagic mod raises them for its words. Read-only:
		// spell, key, modifiers, wordsBroken, wordsTotal, skill, cost. Severity is worked out after.
		inline constexpr const char* kMishapMeasure = "mishapmeasure";
	}

	// The values most hooks use (any name in docs/API.md works; these save typos).
	namespace Value
	{
		inline constexpr const char* kSpell = "spell";                      // form
		inline constexpr const char* kRequested = "requested";              // form
		inline constexpr const char* kTarget = "target";                    // form (an object reference)
		inline constexpr const char* kKey = "key";                          // string
		inline constexpr const char* kHeard = "heard";                      // string
		inline constexpr const char* kIncantation = "incantation";          // string
		inline constexpr const char* kModifiers = "modifiers";              // string "a,b"
		inline constexpr const char* kRecitations = "recitations";          // string "id=0.850,..."
		inline constexpr const char* kKeepRecitations = "keepRecitations";  // int 0/1
		inline constexpr const char* kCost = "cost";                        // float multiplier
		inline constexpr const char* kCostOverride = "costOverride";        // float magicka, -1 = none
		inline constexpr const char* kExperience = "experience";            // float multiplier
		inline constexpr const char* kMagnitude = "magnitude";              // float multiplier
		inline constexpr const char* kDuration = "duration";                // float multiplier
		inline constexpr const char* kArea = "area";                        // float multiplier (0.9.4)
		inline constexpr const char* kRange = "range";                      // float multiplier (0.9.4)
		inline constexpr const char* kCount = "count";                      // int: how many times to cast
		inline constexpr const char* kCountInterval = "countInterval";      // float seconds between those casts, default 0.4 (0.10.3)
		inline constexpr const char* kBurstSeconds = "burstSeconds";        // float
		inline constexpr const char* kCancel = "cancel";                    // int 0/1
		inline constexpr const char* kReason = "reason";                    // string
		inline constexpr const char* kHandled = "handled";                  // int 0/1
		inline constexpr const char* kSuccess = "success";                  // int 0/1
		inline constexpr const char* kFailure = "failure";                  // string
		inline constexpr const char* kMagickaSpent = "magickaSpent";        // float
		inline constexpr const char* kKind = "kind";                        // string "spell", "power" or "shout" (0.10.0)
		inline constexpr const char* kPending = "pending";                  // int 0/1 (the "modifiers" event)
	}

	// RegisterRecitation's flags
	inline constexpr std::uint32_t kForgetWhenQuiet = 1;  // forget the reading when it goes quiet
	inline constexpr std::uint32_t kDontChargeCasts = 2;  // casts don't carry or spend it; use the progress yourself

	struct IVoiceCasting
	{
		std::uint32_t size;     // of this table in the DLL you are talking to (see VC_API_HAS)
		std::uint32_t version;  // kVersion of that DLL

		// ---- hooks ----
		// a_event: one of Event::. Higher a_priority runs first; equal priorities in the order added.
		// The same hook may be added with different a_user. False: unknown event, null or duplicate.
		bool (*AddHook)(const char* a_event, Hook a_hook, void* a_user, std::int32_t a_priority);
		bool (*RemoveHook)(const char* a_event, Hook a_hook, void* a_user);

		// ---- a context's values ----
		// Get: false when the event has no such value. Numbers convert between float and int; any
		// value reads as a string. Set: false when there is no such value or it is read-only.
		// Names starting "x." are yours: set any (they are created), and every later hook of this
		// event, the post-cast hooks of the same cast, and Papyrus can read them.
		bool (*GetFloat)(Context* a_context, const char* a_name, float* a_out);
		bool (*SetFloat)(Context* a_context, const char* a_name, float a_value);
		bool (*GetInt)(Context* a_context, const char* a_name, std::int32_t* a_out);
		bool (*SetInt)(Context* a_context, const char* a_name, std::int32_t a_value);
		// writes up to a_size - 1 characters and a terminator; returns the value's whole length
		std::size_t (*GetString)(Context* a_context, const char* a_name, char* a_buffer, std::size_t a_size);
		bool (*SetString)(Context* a_context, const char* a_name, const char* a_value);
		bool (*GetForm)(Context* a_context, const char* a_name, RE::TESForm** a_out);
		bool (*SetForm)(Context* a_context, const char* a_name, RE::TESForm* a_value);

		// ---- registration ----
		// A deregistered spell is out of voice casting entirely: no incantation on its card or in
		// the Grimoire, not listened for, not matched, not cast by voice. Its incantation stays
		// reserved and comes back on Reregister. Each owner (your plugin's name) holds its own
		// deregistration; a spell is registered again only when no owner holds it.
		bool (*Deregister)(RE::SpellItem* a_spell, const char* a_owner);
		bool (*Reregister)(RE::SpellItem* a_spell, const char* a_owner);
		bool (*IsRegistered)(RE::SpellItem* a_spell);
		// "ka dibi" into a_buffer; returns its length, 0 when it has none or is deregistered
		std::size_t (*GetIncantation)(RE::SpellItem* a_spell, char* a_buffer, std::size_t a_size);
		// your incantation for a spell until the game closes ("" gives its own back); returns ""
		// when set, else why not (good until your next call on this thread)
		const char* (*SetIncantation)(RE::SpellItem* a_spell, const char* a_incantation);

		// ---- words ----
		// Modifier: said in the same breath before or after any incantation or spell name, any
		// number of them; handed to "precast" as their ids in "modifiers". Words after an
		// incantation are only heard while someone holds SetWaitForPhraseEnd.
		// Command: a phrase of its own, not tied to a spell; "command" hooks get its id.
		// Words are ordinary words (not incantation syllables or stop words). Returns "" when
		// registered, else why not; registering an id again replaces it.
		const char* (*RegisterModifier)(const char* a_id, const char* a_words);
		bool (*UnregisterModifier)(const char* a_id);
		const char* (*RegisterCommand)(const char* a_id, const char* a_words);
		bool (*UnregisterCommand)(const char* a_id);
		// casts wait for the short pause after a phrase while any owner holds this
		bool (*SetWaitForPhraseEnd)(const char* a_owner, bool a_wait);

		// ---- recitations ----
		// A passage of any length the player reads aloud in cast mode, in any order, with pauses.
		// Nothing happens to an unfinished reading unless you ask: see docs/API.md. a_spell null:
		// for any spell. a_quietSeconds: the "recitation" event with quiet 1 after that long with
		// nothing read (0: never).
		const char* (*RegisterRecitation)(const char* a_id, const char* a_text, RE::SpellItem* a_spell, float a_quietSeconds, std::uint32_t a_flags);
		bool (*UnregisterRecitation)(const char* a_id);
		bool (*ResetRecitation)(const char* a_id);
		float (*GetRecitationProgress)(const char* a_id);                     // 0..1, -1: no such recitation
		bool (*SetRecitationProgress)(const char* a_id, float a_fraction);   // as if that much had been read
		bool (*PauseRecitation)(const char* a_id);                           // not listened for; progress kept
		bool (*ResumeRecitation)(const char* a_id);
		float (*GetRecitationIdleSeconds)(const char* a_id);                 // -1 when nothing is read

		// ---- acting ----
		// a voice cast of a_spell by the player as if a_said had been heard: every hook, costs, XP
		bool (*Cast)(RE::SpellItem* a_spell, const char* a_said);
		bool (*StopBurst)();    // ends a running concentration burst
		bool (*IsListening)();  // cast mode is on with the built-in recogniser

		// Read-only questions by name, answered as text (returns its whole length): "version"
		// ("0.9.3"), "events", "rules" (the incantation alphabet), "modifiers", "commands",
		// "recitations". Unknown questions answer "". For things later DLLs can tell you without
		// a new function.
		std::size_t (*Query)(const char* a_what, const char* a_argument, char* a_buffer, std::size_t a_size);

		// ---- added in 0.9.6 (test with VC_API_HAS) ----

		// Your own settings page in Voice Casting's MCM, on its Add-ons page: no ESP or script of
		// your own needed. a_hook is called with a context whose "action" says why:
		//   "build"   the page is being drawn: call MenuOption for each option, in order
		//   "change"  the player changed an option: "option" is its id, "value" the new value as
		//             text ("0"/"1" for a toggle, the number for a slider, the chosen entry's
		//             index for a menu, the text for an input, the colour as a number)
		//   "select"  the player clicked a "text" option (a button): "option" is its id
		// After a change or select the page is drawn again, so "build" is your one place to say
		// what it shows. Set the context's "message" to show the player a message box. From the MCM
		// these calls come on the script thread while the game is paused in the menu; from the
		// Magelight / Prisma UI page (0.11.0) on the main thread. Don't rely on either.
		// False: a null hook, or this owner already has a page with this title.
		bool (*AddMenuPage)(const char* a_owner, const char* a_title, Hook a_hook, void* a_user);
		bool (*RemoveMenuPage)(const char* a_owner, const char* a_title);

		// One option on your page; only during your hook's "build" call, with its context.
		//   a_type    a_value                 a_extra
		//   "header"  -                       -
		//   "text"    shown at the right      -                    (a button: "select")
		//   "toggle"  "0" or "1"              -
		//   "slider"  the number              "min,max,step,format"  e.g. "0,10,0.05,{2}x"
		//   "input"   the text                -
		//   "menu"    the current entry       "First|Second|Third"   ("change" gives the index)
		//   "color"   0xRRGGBB as a number    -
		//   "empty"   -                       -                    (a blank row)
		//   "column"  -                       -                    (what follows goes in the right column)
		//   "info"    shown at the right      -                    (0.11.0: read-only, greyed out)
		//   "button"  shown at the right      a question, or ""    (0.11.0: "select"; with a question
		//                                                           it is asked first, Yes / Cancel)
		//   "textarea" the text (many lines)  -                    (0.11.0: "change" gives the text on
		//                                                           Save; the MCM only edits short text)
		// a_id names the option in "change" and "select"; a_help is shown at the bottom of the menu.
		// A page holds about 120 options. Voice Casting before 0.11.0 draws "info" and "button" as "text".
		// The same rows are drawn by the MCM and, since 0.11.0, by the Magelight / Prisma UI page.
		bool (*MenuOption)(Context* a_page, const char* a_type, const char* a_id, const char* a_label, const char* a_value, const char* a_extra, const char* a_help);

		// Text on the player's screen. a_where: "notification" (the corner messages) or "subtitle"
		// (the subtitle line, for a_seconds). The text may carry the game's own markup, for a colour,
		// a size or one of its scripts:
		//   <font color='#FFAA33' size='26' face='$DragonFont'>MAGNA</font>
		// Faces: $EverywhereFont $EverywhereBoldFont $DragonFont $DaedricFont $FalmerFont $DwemerFont
		// $MageScriptFont $HandwrittenFont $SkyrimBooks. Any thread.
		bool (*Show)(const char* a_text, const char* a_where, float a_seconds);

		// ---- added in 0.10.0 (test with VC_API_HAS) ----

		// Modifier words said by themselves ("magna", a pause, then the incantation) are kept for
		// a_seconds and go with the next voice cast in that time, as if said with it. The
		// "modifiers" event tells you when words are kept ("pending" 1). 0 gives your hold up; the
		// longest hold any owner asks for is used. Off (0) until someone asks.
		bool (*SetModifierHold)(const char* a_owner, float a_seconds);

		// ---- added in 0.13.0 (test with VC_API_HAS) ----

		// A mishap of your own for spell runes (a cast whose broken words leave nothing castable).
		// It is listed on the Spell Runes page with a_weight as its default weight (0 to 100; the
		// built-in ones: fizzle 40, drain 20, backlash 15, stagger 10, wild 10, tonguetied 10,
		// misdirect 5), and when it is chosen your hook is called with the "mishap" event's values
		// (read-only). Registering an id again replaces it. Returns "" when added, else why not
		// (a static string).
		const char* (*RegisterMishap)(const char* a_id, const char* a_name, float a_weight, Hook a_hook, void* a_user);
		bool (*UnregisterMishap)(const char* a_id);

		// ---- added in 0.14.0 (test with VC_API_HAS) ----

		// Your mishap is only picked when the failed cast's severity is within a_min..a_max (0 to 2;
		// see Event::kMishap). Can be set before the mishap is registered; 0, 2 is any.
		bool (*SetMishapSeverity)(const char* a_id, float a_min, float a_max);
		// While any owner blocks, the voice casts nothing (spells, shouts, powers) and the player is
		// told a_reason ("" a plain one). Cast() still works. Unblock with a_block false.
		bool (*BlockCasting)(const char* a_owner, bool a_block, const char* a_reason);

		// ---- added in 0.15.0 (test with VC_API_HAS) ----

		// What the Spell Runes page says of a mishap (its slider's help); "" puts back the default.
		// Can be set before the mishap is registered.
		bool (*SetMishapDescription)(const char* a_id, const char* a_text);

		// (functions added by later versions go here, and only here)
	};

	using GetAPI_t = IVoiceCasting* (*)(std::uint32_t a_version);
}

// true when the DLL you are talking to has this function (for ones newer than the version you asked for)
#define VC_API_HAS(a_api, a_function) \
	((a_api) && offsetof(::VoiceCastingAPI::IVoiceCasting, a_function) + sizeof(void*) <= (a_api)->size && (a_api)->a_function)
