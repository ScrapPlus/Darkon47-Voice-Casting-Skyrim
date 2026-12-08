# Voice Casting API (VoiceCasting.dll 0.9.7, API version 2)

Voice Casting lets the player cast spells by speaking their names or incantations. This API lets
other mods hear what the player says, change anything about a voice cast, react to it, shape
incantations, add their own spoken words, and take spells in and out of voice casting.
Everything here needs VoiceCasting.dll.

## The stability promise

Nothing published here ever changes shape, so a mod built today keeps working with every later
Voice Casting:

- **Values by name.** A hook gets an opaque *context* and reads or sets values by name
  (`"magnitude"`, `"spell"`). New values are new names. No struct is shared, so none can shift.
- **A table that only grows.** The C++ interface starts with its own size, and functions are only
  added at its end. `VC_API_HAS(api, Function)` tells you whether the DLL you're talking to has a
  newer one. `test/apicheck.cpp` pins every existing function's place.
- **Papyrus functions are only added.** Event strings only gain fields at the end; prefer the
  named getters (`GetCastString(0, "modifiers")`) to splitting them.
- **Unknown names are refused, never misread.** A get or set on a name the DLL doesn't know
  returns false.

## Terms

- **Key**: `"Plugin.esp|0x012FCD"`, the spell's defining plugin and its local form id.
- **Incantation**: lowercase words of syllables: `"ka dibi"`. Each syllable is a consonant then a
  vowel. The first is the **root**: its consonant names the school (k destruction, l restoration,
  z conjuration, d alteration, r illusion) and its vowel the tier (a novice/apprentice, i adept,
  u expert/master). Later syllables use `b d f k l r s z` and `a i u`. Two incantations may not
  sound alike; z counts as s.
- **Deregistered**: out of voice casting entirely. The spell shows no incantation, isn't listened
  for and can't be voice-cast. Its incantation stays reserved and returns on re-registering.

## SKSE plugins

Copy `VoiceCastingAPI.h` (in the release under `SKSE/Plugins/VoiceCasting/API/`) into your plugin.
It needs nothing else.

```cpp
#include "VoiceCastingAPI.h"
using namespace VoiceCastingAPI;

IVoiceCasting* g_vc = nullptr;

void PreCast(Context* c, void*)
{
	char mods[128];
	g_vc->GetString(c, Value::kModifiers, mods, sizeof(mods));
	if (std::strstr(mods, "triple")) {
		float magnitude = 1.0f, cost = 1.0f;
		g_vc->GetFloat(c, Value::kMagnitude, &magnitude);
		g_vc->GetFloat(c, Value::kCost, &cost);
		g_vc->SetFloat(c, Value::kMagnitude, magnitude * 2.2f);
		g_vc->SetFloat(c, Value::kCost, cost * 2.5f);
	}
}

void OnVoiceCasting(SKSE::MessagingInterface::Message* a_msg)
{
	if (a_msg->type == kMessageInterface) {
		g_vc = static_cast<IVoiceCasting*>(a_msg->data);
		g_vc->RegisterModifier("triple", "tria");
		g_vc->AddHook(Event::kPreCast, PreCast, nullptr, 0);
	}
}

SKSE_PLUGIN_LOAD(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	SKSE::GetMessagingInterface()->RegisterListener("VoiceCasting", OnVoiceCasting);
	return true;
}
```

The interface is sent once, at `kPostPostLoad`. You can also get it any time after `kPostLoad`
through the exported `VoiceCasting_GetAPI(kVersion)`; the header shows how.

`AddHook(event, hook, user, priority)`: higher priority runs first, and equal priorities run in
the order added. Every hook runs on the game's main thread, so keep it short. A context is valid
only during the hook call.

**Your own values.** Any name starting `x.` is yours: set it and it's created. Later hooks of the
same event, the post-cast hooks of the same cast, and Papyrus can all read it. Use it to pass
decisions between your hooks or between cooperating mods (`x.mymod.empowered`).

## Events and their values

Types: F float, I int (0/1 for yes/no), S string, Form. **Bold** values can be set.

### `heard`: anything the recogniser settled on, before it's acted on

Fires for spells, incantations no spell has, stop words and ordinary speech. It fires only while
someone has a `heard` hook, and adds up to a frame of delay to casts while it does.

| Value | Type | Meaning |
|---|---|---|
| `heard` | S | the words, without modifier words |
| `kind` | S | `spell` (a known spell's phrase), `incantation` (syllables not in the list), `stop`, `speech` |
| **`spell`** | Form | the spell it maps to, or none. Set it to cast a different spell, or any spell for plain speech: your own phrases, your own matching |
| **`cancel`** | I | 1: nothing happens |
| `confidence` | F | the recogniser's, 0 to 1 |
| `early` | I | fired before the phrase ended |
| `nearest` | I | matched as the nearest incantation, not exactly |
| `modifiers` | S | modifier ids heard, `"a,b"` |

### `precast`: a voice cast is about to happen

Runs after Papyrus's standing settings (swaps, multipliers, modifier and recitation effects). A
cancel stops later hooks.

| Value | Type | Meaning |
|---|---|---|
| **`spell`** | Form | the spell to cast: any castable spell (not a power or ability). For a shout, the shout's spell at the strength said |
| `kind` | S | "spell", "power", "lesser power" or "shout" (0.10.0). Shouts and powers cost no magicka and give no skill |
| `name` | S | what was cast, as the player knows it: "Unrelenting Force (Fus Ro Dah)" |
| `shout`, `shoutLevel` | Form, I | the shout and how many words were said (1 to 3); none and 0 for spells |
| `recovery` | F | a shout's cooldown in seconds before the player's shout-recovery bonuses; settable |
| **`target`** | Form | an object reference to aim at. None: the crosshair's actor, as usual |
| **`magnitude`** | F | scales the magnitude of each of the spell's effects (damage, healing, armour). No upper limit |
| **`duration`** | F | scales the duration of each of the spell's effects. Not for concentration spells, whose effects last as long as the burst |
| **`area`** | F | scales each effect's area of effect, for effects that have one |
| **`range`** | F | scales how far the spell's projectiles fly. Experimental: see below |
| **`cost`** | F | multiplier on the magicka cost |
| **`costOverride`** | F | the magicka to charge whatever the spell costs (per second for a burst). -1: none |
| **`experience`** | F | multiplier on skill XP |
| **`count`** | I | cast it this many times, each charged, one after another (the first at once). 100 at most |
| **`countInterval`** | F | seconds between those casts (0.10.3). Default 0.4; 0 casts them all at once |
| **`burstSeconds`** | F | a concentration spell's burst length. Starts at the MCM's setting |
| **`cancel`**, **`reason`** | I, S | don't cast. The player sees "Spell: reason" |
| **`handled`** | I | 1: you did the casting yourself. Voice Casting casts and charges nothing, and reports a success |
| **`keepRecitations`** | I | 1: don't spend the recitation charges on this cast |
| `requested` | Form | the spell heard |
| `key`, `requestedKey` | S | the heard spell's key |
| `heard`, `incantation` | S | what was said; the heard spell's incantation |
| `modifiers` | S | modifier ids heard, `"a,b"` |
| `recitations` | S | charges this cast carries, `"heart=0.850,oath=0.200"` |
| `baseCost` | F | what the heard spell would cost before multipliers |
| `source` | I | 0 the recogniser, 1 a script (`Cast`, SkyrimNet, DSN) |

**How shaping works (0.9.5).** A cast with `magnitude`, `duration` or `area` changed uses a copy
of the spell with those numbers scaled on its effects. The game takes them from the spell
itself, and its own "effectiveness" setting for a cast turned out to change nothing in game.

- The copy is made once per spell and set of multipliers and kept for the session. Multipliers
  are rounded to steps (0.05 below 3, 0.25 below 10, 1 above) so similar casts share a copy.
- The cast still counts as the original everywhere: the magicka cost, the skill XP, the
  spell-cast event other mods see, and `spell` in `postcast`.
- The copy uses the original's magic effects, so perks and resistances treat it the same. Only
  things that test for that exact spell form see a different spell.
- An effect with no magnitude, duration or area has nothing to scale and stays as it is.
- A copy is a runtime form. One still in flight or in effect when the game is saved isn't part
  of the save.
- VoiceCasting.log has a `shape:` line for each copy, with every effect's numbers before and
  after.

**`range`** (experimental, not yet confirmed in game) changes the range of the spell's
projectiles for the length of the cast call and puts it back straight after. It relies on the
projectile taking its range as it's launched.

For full control, ship your own version of the spell and set `spell` to it.

### `postcast`: it happened, or failed

Everything from `precast` as it ended up, read-only, plus:

| Value | Type | Meaning |
|---|---|---|
| `success` | I | it went off (or was handled) |
| `failure` | S | why not: `not enough magicka`, `no target`, `not voice-cast`, your reason |
| `magickaSpent` | F | the first second's cost for a burst |
| `concentration` | I | a burst was started |
| `latencyMs` | F | from hearing to cast |
| `key`, `spell` | | now the spell actually cast |

### `registration`: a spell is given its incantation

Fires for every spell at each build of the table (game start, Rebuild incantations, a change of
Incantation length) and when a spell gets one on sight. Changes last until the next build, where
your hook decides again; nothing is written to the incantation files.

| Value | Type | Meaning |
|---|---|---|
| **`incantation`** | S | set it to give the spell yours. It must start with `root`, use the alphabet, have `minSyllables` to `maxSyllables` syllables and sound like no other spell's. A refused one is logged and the proposed one stays |
| **`registered`** | I | set 0 to take the spell out of voice casting |
| `spell`, `key`, `proposed` | | the spell, its key, the generated incantation |
| `school`, `tier`, `element`, `technique` | S | what the incantation is built from |
| `root`, `meaning` | S | the root syllable; root plus tag syllables |
| `rootConsonants`, `consonants`, `vowels` | S | the alphabet |
| `lengthMode`, `minSyllables`, `maxSyllables` | I | the MCM's Incantation length; the limits for yours |

### `command`: one of your command phrases was said

`id` (S), `heard` (S), `confidence` (F).

### `recitation`: a recitation was read further, or went quiet

`id` (S), `spell` (Form or none), `progress` (F, 0 to 1), `heard` and `total` (I, chunks),
`quiet` (I: this is the quiet notice), `forgotten` (I).

### `bursttick`: each second of a concentration burst

`spell`, `elapsed` (F), `second` (I), **`length`** (F: lengthen or shorten the burst), **`stop`**
(I: end it now).

### `burstend`

`spell`, `elapsed` (F), `casts` (I), `reason` (S: `time`, `stop word`, `out of magicka`, `hook`,
`replaced`, `stopped`).

### `listening`: the microphone opened or closed

`on` (I). This follows cast mode with the built-in recogniser. While the game is paused or behind
another window the microphone is set aside without this event (0.10.0).

### `modifiers` (0.10.0): modifier words heard before their cast

`modifiers` (S, ids "a,b"), `heard` (S), `pending` (I). Sent while a phrase that starts with
modifier words is still being said ("magna ka..." gives `magna` before the incantation is done),
and, with `pending` 1, when the words were said by themselves and are kept for the next cast
(see `SetModifierHold`). For showing them before the spell goes off; the cast's `precast` still
carries them in `modifiers`. Papyrus: `VoiceCasting_Modifiers`, strArg the ids, numArg `pending`.

### `mishap` (0.13.0): broken spell runes left nothing to cast

With Spell Runes' damage on, the words the player is saying can be broken by hits. When what is
left of a phrase is no phrase at all (or "Leftover words may cast another spell" is off), the cast
goes wrong: a mishap is picked by the weights on the Spell Runes page and offered to this event
first. `mishap` (S, settable): the id picked; set another (a built-in one or a registered one).
`cancel` (I, settable): 1 for no mishap at all. Read-only: `spell` (F, the spell meant; may be
null), `key` (S), `heard` (S, the whole phrase), `left` (S, the words that survived), `broken`
(S, the words that broke), `cost` (F, the spell's magicka cost), `skill` (F, the magic skill the
runes' toughness used). Hooks run in order and stop at the first that cancels.

The built-in mishaps: `fizzle` (40: nothing happens), `drain` (20: a share of the cost is lost),
`backlash` (15: a share of the cost as damage to the player, never lethal), `stagger` (10),
`wild` (10: another known spell of the same school goes off), `tonguetied` (10: no voice casting
for some seconds), `misdirect` (5: an aimed or touch spell hits the player instead; else a fizzle).
Weights and shares are the player's to change.

0.14.0 adds what was intended, read-only: `magicka` (F, what went into the cast: the cost times
the meant modifiers' cost multipliers, and what `mishapmeasure` hooks add), `difficulty` (F, the
costliest effect's skill level, 0 to 100, plus 15 per modifier and what hooks add), `severity`
(F, 0 to 2), `wordsBroken` and `wordsTotal` (I, of the whole phrase), `modifiers` (S, the ids
meant, broken ones too). Severity is

    0.4 x min(magicka / 200, 1.5) + 0.35 x difficulty / 100 + 0.25 x wordsBroken / wordsTotal
      + 0.5 x max(0, difficulty - skill) / 100,  clamped to 0..2

Roughly: under 0.35 minor, 0.35 to 0.75 moderate, 0.75 and over severe. A mishap limited with
`SetMishapSeverity` is only picked inside its range; when none is allowed, it fizzles.

### Mishap descriptions (0.15.0)

`SetMishapDescription(id, text)` sets the help the Spell Runes page shows under your mishap's
weight slider ("" puts the default back: "<name> (added by another mod)"). Kept by id, so it can
come before `RegisterMishap`. Papyrus: `VoiceCastingApi.SetMishapDescription(id, text)`.

### `mishapmeasure` (0.14.0): a broken cast is measured

Runs before the mishap is picked. `magicka` and `difficulty` (F) are settable: raise them for
words of yours (Metamagic multiplies magicka by its words' cost and adds 10 difficulty per 1x of
extra cost). Read-only: `spell`, `key`, `modifiers`, `wordsBroken`, `wordsTotal`, `skill`, `cost`.

## Words: modifiers, commands, recitations

All words are ordinary words: letters and apostrophes, any number of them. None may be an
incantation syllable (two letters, one of `b d f k l r s z` then `a i u`) or a stop word (stop,
cease, enough, release). Pick words the English recogniser hears clearly and that nobody says by
accident: "magna", "vasta", "the heart beats".

### Modifiers

`RegisterModifier(id, words)`: said in the same breath before or after any incantation or spell
name, as many as the player likes ("tria magna ka zuka"). The cast's `modifiers` value lists
their ids, and your `precast` hook decides what they do.

`SetModifierHold(owner, seconds)` (0.10.0) lets the words be said by themselves as well: "magna",
a pause, then the spell. They are kept that long and go with the next voice cast, ahead of any
said with it. The longest hold any owner asks for is used; 0 gives yours up.

A voice cast fires the moment its last syllable is recognised. Words *before* the incantation
always count. Words *after* it come too late unless someone holds
`SetWaitForPhraseEnd(owner, true)`, which makes casts wait for the short pause after the phrase,
about a quarter second. Hold it only while you need it.

### Commands

`RegisterCommand(id, words)`: a phrase of its own, tied to no spell. Your `command` hook (Papyrus:
`VoiceCasting_Command`) gets its id. Use it for anything: resuming a recitation, switching a
stance, toggling your mod.

A command fires only on the finished phrase, and only when the recogniser's confidence reaches
the player's **Command certainty** setting in Voice Casting's MCM (0.8 by default). Offline, a
command phrase scored 0.92 and similar-sounding sentences 0.68 to 0.78. VoiceCasting.log notes
each command that scored too low.

### Recitations

`RegisterRecitation(id, text, spell, quietSeconds, flags)`: a passage of any length (a poem, an
oath, a whole short story) the player reads aloud in cast mode at their own pace.

- The text is split into chunks of 3 to 8 words at its punctuation. Each chunk heard counts once,
  in any order. Chunks are listened for word for word, so a misread one doesn't count.
- While a part has been heard in the last 8 seconds, casts wait for the phrase's end, so a spell's
  name at the start of a sentence isn't cast mid-reading.

**An unfinished reading is yours to handle.** Nothing happens to it unless you ask:

| You want | Use |
|---|---|
| To know the player stopped | the `recitation` event with `quiet` 1, after `quietSeconds` with nothing read. 0 means never |
| It to fade | `kForgetWhenQuiet`, or `ResetRecitation` whenever you decide |
| To pause it for later | `PauseRecitation`: not listened for, progress kept, never goes quiet. `ResumeRecitation` continues it, for example from a command |
| The next cast to use it | the default: the next voice cast of `spell` (null: any) carries `recitations` = `"id=0.85"` and spends it when it goes off. A failed cast keeps it |
| To decide in the hook | read `recitations` in `precast`: cast partially, cancel below 1, or swap to a backfire spell. Set `keepRecitations` to leave it unspent |
| No automatic charge | `kDontChargeCasts`: casts never touch it. Read `GetRecitationProgress` and act yourself |
| To restore or grant progress | `SetRecitationProgress(id, fraction)` |

## Other functions

- `Deregister(spell, owner)`, `Reregister(spell, owner)`, `IsRegistered(spell)`: each owner holds
  its own deregistration, and a spell is back only when no owner holds it. A mod's lasts until the
  game closes. The player's own, from the Grimoire, are saved for all characters.
- `GetIncantation(spell, buffer, size)`, `SetIncantation(spell, incantation)`.
- `Cast(spell, said)`: a voice cast as if it had been heard, through every hook.
- `StopBurst()`, `IsListening()`.
- `Query(what, argument, buffer, size)`: read-only questions answered as text: `version`,
  `events`, `rules` (argument: a spell key or ""), `modifiers`, `commands`, `recitations`.
- `RegisterMishap(id, name, weight, hook, user)` (0.13.0, test with `VC_API_HAS`): a spell-rune
  mishap of your own. It is listed on the Spell Runes page with `weight` (0 to 100) as its default,
  and when it is chosen your hook is called with the `mishap` event's values, read-only: carry it
  out there. Registering an id again replaces it. Returns `""` when added, else why not.
  `UnregisterMishap(id)` takes it away. Papyrus: `VoiceCastingApi.RegisterMishap(id, name, weight)`
  and the `VoiceCasting_Mishap` event.
- `SetMishapSeverity(id, min, max)` (0.14.0): your mishap is only picked at a severity within
  min..max (0 to 2; 0, 2 is any). Can be called before it is registered. Papyrus: the same name.
- `BlockCasting(owner, block, reason)` (0.14.0): while any owner blocks, voice casting does
  nothing (spells, shouts, powers) and the player is told `reason` (the newest blocker's; "" a
  plain line). `Cast()` still works. Papyrus: `VoiceCastingApi.BlockCasting(owner, block, reason)`.
  Papyrus also has `GetMishapFloat(name)` / `GetMishapString(name)` for the last mishap's values.

## A settings page of your own (0.9.6)

**From Papyrus, with MCM Helper (0.15.0):** `VoiceCastingApi.AddMcmHelperPage(owner, title, modName)`
shows your MCM Helper config (Data/MCM/Config/<modName>/config.json) on the Add-ons page, one
page per MCM page ("title: page" when there are several). Toggles, sliders, steppers, enums and
menus, inputs, colours, headers and text are shown; keymaps and function buttons are not. A change
is saved through MCM Helper (MCM.SetModSetting*), then sent as the mod event
`VoiceCasting_McmChange`, strArg `"<modName>|<setting id>"`. Call it on every load.

Pages added by "Voice Casting" itself are not listed as add-ons on the settings page (Spell Runes
is the exception); give your pages your own owner name.

An add-on doesn't need its own ESP, quest or MCM script to have settings. `AddMenuPage(owner,
title, hook, user)` puts a page on the **Add-ons** page of Voice Casting's MCM, and Voice Casting
draws it and tells you what the player changed. (An add-on that ships its own ESP can of course
register its own MCM as usual.)

Your hook is called with a context whose `action` says why:

| `action` | When | What to do |
|---|---|---|
| `build` | the page is being drawn | call `MenuOption` for each option, in order |
| `change` | the player changed an option | read `option` (its id) and `value` (the new value as text), and store it |
| `select` | the player clicked a `text` option | read `option`; act on it |

After a change or a select the page is drawn again, so `build` is the one place that says what
the page shows. Set `message` to show the player a message box. From the MCM these calls come on
the script thread while the game is paused in the menu; from the Magelight / Prisma UI page
(0.11.0) on the main thread. Don't rely on either. The same rows are drawn by both.

`MenuOption(page, type, id, label, value, extra, help)`:

| `type` | `value` | `extra` | `change` gives |
|---|---|---|---|
| `header` | | | |
| `text` | shown at the right | | (a button: `select`) |
| `toggle` | `"0"` or `"1"` | | `"0"` or `"1"` |
| `slider` | the number | `"min,max,step,format"`, e.g. `"0,10,0.05,{2}x"` | the number |
| `input` | the text | | the text typed |
| `menu` | the current entry | `"First\|Second\|Third"` | the chosen entry's index |
| `color` | 0xRRGGBB as a number | | the colour as a number |
| `empty` | | | |
| `column` | | | (what follows goes in the right column) |
| `info` | shown at the right | | (0.11.0: read-only, greyed out) |
| `button` | shown at the right | a question, or `""` | (0.11.0: `select`; a question is asked first, Yes / Cancel) |

| `textarea` | the text, any length, many lines | | (0.11.0: the text, when the player saves it; the MCM edits only text up to 250 characters, the Magelight / Prisma UI page any) |

Voice Casting before 0.11.0 draws `info`, `button` and `textarea` as `text`: ask `Query("version")` before offering a `textarea` that matters.

`help` is shown at the bottom of the menu when the option is highlighted. A page holds about 120
options. Test for these functions with `VC_API_HAS(api, AddMenuPage)`; they are new in 0.9.6.

```cpp
void Menu(Context* page, void*)
{
	char action[16], option[64], value[64];
	api->GetString(page, "action", action, sizeof(action));
	if (!std::strcmp(action, "build")) {
		api->MenuOption(page, "header", "", "My add-on", "", "", "");
		api->MenuOption(page, "toggle", "loud", "Louder spells", g_loud ? "1" : "0", "", "Doubles every voice cast.");
		api->MenuOption(page, "slider", "power", "Power", std::to_string(g_power).c_str(), "0,10,0.25,{2}x", "");
		return;
	}
	api->GetString(page, "option", option, sizeof(option));
	api->GetString(page, "value", value, sizeof(value));
	if (!std::strcmp(option, "loud")) g_loud = value[0] == '1';
	if (!std::strcmp(option, "power")) g_power = std::strtof(value, nullptr);
	Save();
}
// at kPostPostLoad:  api->AddMenuPage("MyAddOn", "My add-on", Menu, nullptr);
```

## Text on screen (0.9.6)

`Show(text, where, seconds)` puts text on the player's screen: `"notification"` for the corner
messages, or `"subtitle"` for the subtitle line, for that many seconds. The text may carry the
game's markup for a colour, a size or one of its own scripts:

```
<font face='$DragonFont' color='#E8B040' size='24'>MAGNA</font>
```

Faces: `$EverywhereFont`, `$EverywhereBoldFont`, `$DragonFont`, `$DaedricFont`, `$FalmerFont`,
`$DwemerFont`, `$MageScriptFont`, `$HandwrittenFont`, `$SkyrimBooks`. Papyrus has the same call:
`VoiceCastingApi.Show(text, where, seconds)`. Not yet seen in game; if a face or the subtitle
line doesn't take, the notification still shows the text.

## Papyrus
Compile against `VoiceCastingApi.psc` (shipped in `Scripts/Source`), which documents every
function. Check `SKSE.GetPluginVersion("VoiceCasting") >= 0x00090300` first.

Papyrus has everything above except live hooks, in two forms.

**Standing settings**, with no delay to casts: `SwapSpell`, `SetCostMultiplier`,
`SetExperienceMultiplier`, `Deregister`, `SetIncantation`, and the multipliers on
`RegisterModifier` and `RegisterRecitation`.

**Holding casts**, for full control. While any owner holds casts, each one pauses after the SKSE
hooks and you get `VoiceCasting_PreCast` with its id. Change any settable `precast` value by name,
then release it. It goes ahead by itself after the hold time (1 second by default). The cost is
the time your script takes, so hold only while you need to.

```papyrus
Event OnPlayerLoadGame()
	VoiceCastingApi.RegisterModifier("triple", "tria")
	VoiceCastingApi.HoldCasts("MyMod", true)
	RegisterForModEvent("VoiceCasting_PreCast", "OnPreCast")
EndEvent

Event OnPreCast(String asEventName, String asKey, Float afCast, Form akSpell)
	Int cast = afCast as Int
	If StringUtil.Find(VoiceCastingApi.GetCastString(cast, "modifiers"), "triple") >= 0
		If Game.GetPlayer().IsInCombat() && triplesThisFight >= 3
			VoiceCastingApi.SetCastInt(cast, "cancel", 1)
			VoiceCastingApi.SetCastString(cast, "reason", "you can't hold three casts again this fight")
		Else
			VoiceCastingApi.SetCastFloat(cast, "magnitude", VoiceCastingApi.GetCastFloat(cast, "magnitude") * 2.2)
			VoiceCastingApi.SetCastFloat(cast, "cost", VoiceCastingApi.GetCastFloat(cast, "cost") * 2.5)
			triplesThisFight += 1
		EndIf
	EndIf
	VoiceCastingApi.ReleaseCast(cast)
EndEvent
```

Cast 0 is the last finished cast, read-only: `GetCastString(0, "failure")`,
`GetCastFloat(0, "magickaSpent")`, `GetCastForm(0, "spell")`.

Settings, modifiers, commands, recitations, holds and mods' deregistrations last until the game
is closed, so set them again on each load (`OnPlayerLoadGame`).

### Events

| Event | strArg | numArg | sender |
|---|---|---|---|
| `VoiceCasting_PreCast` | the heard spell's key | the cast's id | the spell heard |
| `VoiceCasting_PostCast` | `failure\|key\|incantation\|heard\|modifiers` | magicka spent | the spell cast |
| `VoiceCasting_Command` | the command's id | confidence | none |
| `VoiceCasting_Recitation` | `id\|chunks read\|chunks in all` | the fraction read | its spell, or none |
| `VoiceCasting_RecitationQuiet` | `id\|chunks read\|chunks in all\|forgotten` | the fraction read | its spell, or none |
| `VoiceCasting_Registration` | `what\|key\|incantation` (`registered`, `deregistered`, `changed`) | 0 | the spell |
| `VoiceCasting_Listening` | | 1 opened, 0 closed | none |
| `VoiceCasting_Mishap` (0.13.0) | `id\|key\|left\|broken`, for your `RegisterMishap` ids; 0.14.0 appends `\|magicka\|difficulty\|severity\|wordsBroken\|wordsTotal\|modifiers\|skill` | the spell's cost | the spell meant |

`failure` is empty on success, so a successful `VoiceCasting_PostCast` string starts with `|`.

## Worked examples

### Triple casting: one stronger cast

Papyrus, one line, no delay: "tria" gives 2.2 times the effectiveness at 2.5 times the cost.

```papyrus
VoiceCastingApi.RegisterModifier("triple", "tria", 2.2, 1.0, 2.5)
```

For rules (a perk requirement, an in-combat limit, scaling by skill), use the SKSE `precast` hook
at the top of this page or the held-cast script above.

### Empowering by lengthening the incantation

Each word is one boost and several stack: "magna longa ka zuka".

```papyrus
VoiceCastingApi.RegisterModifier("power", "magna", 1.5, 1.0, 1.6)   ; stronger
VoiceCastingApi.RegisterModifier("long", "longa", 1.0, 2.0, 1.4)    ; lasts twice as long
VoiceCastingApi.RegisterModifier("thrift", "parva", 0.8, 1.0, 0.6)  ; weaker but cheaper
```

- **Area and range:** set `area` and `range` in a hook or a held cast (experimental), or make
  wide versions of spells in your plugin and set `spell` to one when "vasta" was heard.
- **A chosen target:** set `target`.
- **Several at once:** set `count`.
- **Words after the incantation:** hold `SetWaitForPhraseEnd` while your mod wants them.

### A short story that greatly empowers a spell

The Tell-Tale Heart is public domain (Poe, 1843), so a mod can ship it as a text file. The whole
story makes the next Fire Storm ten times as strong and three times as long. A minute of silence
sets it aside, and "the heart beats" takes it up again:

```papyrus
Event OnPlayerLoadGame()
	; quiet after 60 s; keep the reading; charge the next Fire Storm
	VoiceCastingApi.RegisterRecitationFile("heart", "Data/SKSE/Plugins/MyMod/TellTaleHeart.txt", FireStorm, 60.0, false, true, 10.0, 3.0, 1.0)
	VoiceCastingApi.RegisterCommand("resume", "the heart beats")
	RegisterForModEvent("VoiceCasting_RecitationQuiet", "OnHeartQuiet")
	RegisterForModEvent("VoiceCasting_Command", "OnCommand")
EndEvent

Event OnHeartQuiet(String asEventName, String asStrArg, Float afNumArg, Form akSender)
	VoiceCastingApi.PauseRecitation("heart")
	Debug.Notification("You set the story aside, " + ((afNumArg * 100.0) as Int) + "% told.")
EndEvent

Event OnCommand(String asEventName, String asId, Float afConfidence, Form akSender)
	If asId == "resume"
		VoiceCastingApi.ResumeRecitation("heart")
	EndIf
EndEvent
```

Other ways to handle an unfinished story: `abForgetWhenQuiet` to let it fade; a hook or held
cast that requires the whole story, scales on a curve, or swaps to a backfire spell below half;
or `abChargeCasts` false with your own logic on `GetRecitationProgress`.

## The two add-ons, as examples

Both are SKSE plugins built on this API alone, and their source ships as a reference
(`submods/Metamagic` and `submods/Recitations`, each its own repository).

- **Voice Casting - Metamagic** (`VoiceCastingMetamagic.dll`): modifier words that shape a cast.
  A `precast` hook reads `modifiers` and scales the cast's values, and shows the words used with
  `Show` in a script and colour of the player's choosing. Words can be taught by items, need a
  perk, or apply by themselves while an item is worn or carried or a perk is held.
- **Voice Casting - Recitations** (`VoiceCastingRecitations.dll`): texts the player reads aloud
  for massive multipliers, added in game from a text file, typed text or a carried book. It turns
  the share read into the cast's values, handles quiet readings (keep, set aside, forget) with
  resume and restart commands, and supports the same teaching and automatic use.

Both put their settings on the Add-ons page with `AddMenuPage`, keep them in a JSON file under
`SKSE/Plugins/`, and keep what a character has learned in the save. `native/include/VoiceCastingAddon.h`
holds what they share (form keys, the player's items and perks, learning, the page rows for
items and perks) and is meant to be copied.

## Tested

Offline, with Windows text-to-speech through the real recogniser code:

- Modifiers before an incantation were always heard. Modifiers after it were heard with the
  wait held, and missed without it.
- The opening of The Tell-Tale Heart: 21 of 21 chunks heard, nothing cast while reading. With a
  2,500-word recitation registered as well, every cast still came out right.
- A command phrase was heard at 0.92 confidence; similar sentences scored below the 0.8 it needs.
- `apicheck` compiles the header alone and checks the size test and every function's place.

The hooks, held casts, target and count changes haven't been run in game yet.

## Metamagic for spells your scripts cast (0.9.7, Papyrus)

A voice cast made stronger, longer or wider casts a copy of its spell with those numbers changed
on its effects. A script effect of that spell that casts a second spell (at each target, from a
placed object, later on a timer) misses the change unless it asks for that spell shaped alike:

```papyrus
if SKSE.GetPluginVersion("VoiceCasting") > 0 && VoiceCastingApi.Query("has", "ShapedLike") == "1"
    Spell cast = PO3_SKSEFunctions.GetActiveEffectSpell(self) as Spell   ; the spell this effect came from
    Spell shot = VoiceCastingApi.ShapedLike(cast, MyShot)                ; MyShot itself after a plain cast
endif
```

From an SKSE plugin (0.11.6), the same as `ShapedLike`, found by name so no header or link is
needed and nothing breaks without Voice Casting:

```cpp
using ShapedLikeFn = RE::SpellItem* (*)(RE::SpellItem* a_cast, RE::SpellItem* a_other);
auto* dll = GetModuleHandleW(L"VoiceCasting.dll");
auto shapedLike = dll ? reinterpret_cast<ShapedLikeFn>(GetProcAddress(dll, "VoiceCasting_ShapedLike")) : nullptr;
RE::SpellItem* shot = shapedLike ? shapedLike(cast, myShot) : myShot;   // main thread or any thread
```

`ShapedCopy(akSpell, afMagnitude, afDuration, afArea)` makes a copy with multipliers of your own.
Copies last until the game is closed and are not in saves: ask again for each cast, and never keep
one across a load. `Query("has", name)` answers "1" for these two functions and "" in older DLLs.

## Shouts, powers, keys (0.10.0)

Shouts and powers answer the voice too (MCM, Shouts and Powers). Their keys, wherever a key
appears (`requestedKey`, Papyrus events, bound phrases): `power:Plugin.esp|0x012FCD` for a power,
and `shout:Plugin.esp|0x013E07#2` for a shout at two words (no `#`: the strongest the player has
unlocked). A shout's words count only once unlocked with a dragon soul. A voiced shout waits for
and starts the Voice cooldown, and a greater power is once a day, unless the player turns that
off. `VoiceCastingNative.ShoutsAndPowers()` lists the player's, with what each answers to.

## For add-on authors: never write your shipped file (0.10.0)

Both add-ons now keep a character's in-game changes in the save (the SKSE co-save, through
`vcsub::editsToSave` / `editsLoaded` in VoiceCastingAddon.h), never in their JSON. Other mods add
entries by dropping a .json into the add-on's folder (`vcsub::dropped_in`). Do the same in your
own add-on: a player should never need to edit a file, and an update should never lose their
changes.
