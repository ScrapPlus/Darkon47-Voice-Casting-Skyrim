# Voice Casting — Design

Standalone SkyrimNet add-on. The player casts spells they know by speaking into SkyrimNet's
speech-to-text (STT). Casts are made by the player: player magicka, player skill XP, player as
the aggressor. Normal casting is untouched.

Working names: plugin `VoiceCasting.esp`, script prefix `VC_`, folder `Skyrim Mods\Voice-Casting`.

---

## 1. Requirements

| Mod | Why | Required |
|---|---|---|
| SKSE64 | everything | yes |
| SkyrimNet | STT transcripts | yes |
| PapyrusUtil SE | JsonUtil (incantation table), StorageUtil (per-save bindings) | yes |
| powerofthree's Papyrus Extender | `GetAllSpells`, `GetFormModName`, `GetSpellType` | yes |
| SkyUI | MCM | yes |
| JContainers SE | reading Heart of Magic's catalog (its keys contain `.` and `\|`, which JsonUtil paths can't address) | only for tag syllables |
| Heart of Magic Librarian | element / technique tags | optional |

No C++ toolchain is available, so v1 is pure Papyrus. The audio-matching module (§9) is the
only piece that needs a DLL, and it is separate.

---

## 2. Getting the transcript (Phase 0 — must be proven first)

SkyrimNet records each STT utterance as a `dialogue_player_stt` event. Its Papyrus API has no
"on transcript" callback, so there are two candidate routes. Phase 0 is a throwaway spike that
logs whatever arrives from each, so we know which to use.

**Route A — outbound mod events.** SkyrimNet has `events.enableOutboundModEvents`
("Enable Outbound Mod Events"). The spike registers for candidate names and dumps
`eventName / strArg / numArg / sender` for every SkyrimNet mod event it sees. We need to learn
the event name for `dialogue_player_stt` and whether `strArg` carries the text or a JSON blob.

**Route B — trigger + decorator.** A SkyrimNet trigger YAML on `eventType: dialogue_player_stt`
whose response template calls a registered decorator, e.g.
`{{ vc_hear(event_json.text) }}`. Decorators are Papyrus globals invoked while the template
renders, so the function receives the text. The decorator returns `""` so the trigger produces
nothing visible. Risks: whether decorators accept string arguments, and whether an empty render
is dropped cleanly or produces an empty event.

**Whichever works,** everything downstream sees one entry point:

```
VC_Core.OnPlayerUtterance(String asText)
```

Typed input (`dialogue_player_text`) is routed to the same entry point behind a setting (off by
default), which makes testing much easier.

---

## 3. Cast mode

The player is only listened to while **cast mode** is on, so a normal line like "let me heal
you" never casts Healing.

**Ways to turn it on:** any combination, chosen in the MCM:
- **Power** "Voice of the Arcane" (toggles; doesn't count toward the power cooldown)
- **Lesser power** variant, for players who keep powers for other things
- **Hotkey** (press = toggle, or hold = active while held)

**While on:**
- A hand-glow effect shader plays on the player, with an optional soft sound loop.
- Every utterance goes to the matcher (§6). A match casts the spell. No match plays a quiet
  "fizzle" sound, with an optional notification of what was heard. Showing what was heard
  matters: it's how players learn how STT spells their incantations.
- An idle timeout (default 30 s) ends cast mode, and each successful cast resets it.
- **Mode option:** stay on until toggled or timed out (default), or end after one cast.

**Turned off** by toggling it, the timeout, entering a menu, or going into a scene SkyrimNet
marks as dialogue-locked.

**NPCs still hear you.** The utterance still reaches SkyrimNet as player dialogue, so nearby NPCs
hear the chant. That can't be suppressed and is arguably good. Optionally, after a successful
cast we register a short-lived event, *"{player} intones '{phrase}' and casts {spell}"*, so NPCs
react to the magic and not just the words.

---

## 4. Casting as the player

`VC_Cast.CastAsPlayer(Spell akSpell)`:

1. **Eligibility:** `player.HasSpell(akSpell)`, the type is a spell (and power / lesser power if
   that setting is on), the player isn't in a menu, and isn't silenced (an optional keyword check
   for mods that have silence effects).
2. **Cost:** `akSpell.GetEffectiveMagickaCost(player)`, times a setting multiplier (default
   1.0). If current magicka is below the cost: play the vanilla out-of-magicka sound, flash the
   magicka bar, no cast.
3. **Target:**
   - **Self-delivery spells:** the player.
   - **Target-actor and touch spells:** the crosshair actor. With no crosshair actor, the nearest
     hostile in the facing cone within the spell's range, or fail if there's none (setting).
   - **Aimed and target-location spells:** cast with no target, so the projectile fires along the
     player's facing.
4. **Cast:** `akSpell.Cast(player, target)`. The player is the source, so hits, kill credit,
   bounty and aggro are the player's. This needs checking in game, especially for crimes
   against non-hostiles.
5. **Charge and reward:** `player.DamageActorValue("Magicka", cost)`, then
   `Game.AdvanceSkill(school, xp)` with `xp = baseCost × XPMult` (default 1.0, matching vanilla's
   cost-based magic XP).
6. **Feedback:** the school's cast sound and a brief hand flash, since there's no casting
   animation in v1.

**Concentration spells:** a single `Cast` fires only one tick. They're channelled instead: cast
again every 0.5 s for `ChannelSeconds` (default 3), charging cost per tick. The channel stops
early on a stop word ("cease", "enough", "stop"), on running out of magicka, or when cast mode
ends. The tick rate and how damage stacks need tuning in game.

**Dual casting:** not in v1. A possible later option is saying the incantation twice
("Kafemu Dobira Dobira").

---

## 5. Matching sources

Each source has its own toggle. They're all checked together and the best overall match wins.

| Source | Phrase | Default |
|---|---|---|
| **Names** | the spell's name ("Firebolt", "fire bolt") | on |
| **Incantations** | generated phrase (§7) | on |
| **Bound phrases** | the player's own words (§8) | on |
| **Audio clips** | recorded audio (§9, separate module) | off; hidden unless the DLL is present |

Only spells the player currently knows are candidates, so the matcher compares against roughly
50–300 phrases, never the whole load order.

---

## 6. Matching

### 6.1 Normalising the transcript
1. Lowercase it, strip punctuation, turn digits into words.
2. Drop filler and lead-in words: "cast", "I cast", "I invoke", "um", "uh", "the" (configurable
   list).
3. **Names source:** compare word tokens to spell-name tokens using character Levenshtein
   distance, ignoring spaces ("fire bolt" = "firebolt").
4. **Incantation and bound sources:** convert to a **syllable string** with an English-spelling
   → CV parser, because STT writes "kafemu" as "Kafe Moo", "Caffe Mu", "Ka fay moo" and so on.
   - **Vowels:**
     - `a, ah, ar` → **a**
     - `e, eh, ay, ai, ei` → **e**
     - `i, ee, ea, ie, ey, y` (at a word end) → **i**
     - `o, oh, oa, ow, oe` → **o**
     - `u, oo, ew, ou, ue` → **u**
   - **Consonants, folded into classes:**
     - `k c ck q g` → K
     - `t d` → D
     - `f ph v` → F
     - `s z` → S
     - `m n` → M
     - `b p` → B
     - `l` → L
     - `r` → R
   - Word boundaries are ignored. "Ka fay moo" and "Kafemu" both become `KA FE MU`.

### 6.2 Scoring
Weighted edit distance over the syllable sequences:
- Exact syllable: 0
- Vowel e↔i or o↔u, same consonant: 0.5 (the most common STT drift)
- Any other one-part change (consonant or vowel): 1
- Inserted or dropped syllable: 1

**Accept** the best candidate when
`distance ≤ max(1, 0.25 × syllables)` **and** the runner-up is at least `1.0` further away.
Otherwise it's "unclear": a fizzle, and the notification shows the top two guesses. Both
thresholds can be changed in the MCM.

**Performance:** about 200 candidates × 5–8 syllables is cheap in Papyrus. Each known spell's
syllable form is cached whenever the known-spell set changes (learn/forget is polled on cast-mode
entry), not on every utterance.

---

## 7. Incantation generation

### 7.1 Shape
```
[ROOT] [ELEMENT] [TECHNIQUE]   [HASH × n]
 school+tier   tag     tag       identity
   Ka     fe     mu       ·      Do bi ra
```
It's written as two words: the **meaning word** (root + tags) and the **name word** (hash).
Example: *Kafemu Dobira*. Every syllable is a plain consonant + vowel.

**Pronunciation guide** (shown in the MCM): a = "ah", e = "eh", i = "ee", o = "oh", u = "oo".

### 7.2 Root syllable: school consonant + tier vowel

| | Novice **a** | Apprentice **i** | Adept **u** | Expert **e** | Master **o** |
|---|---|---|---|---|---|
| Destruction **k** | ka | ki | ku | ke | ko |
| Restoration **l** | la | li | lu | le | lo |
| Alteration **t** | ta | ti | tu | te | to |
| Conjuration **z** | za | zi | zu | ze | zo |
| Illusion **m** | ma | mi | mu | me | mo |

Open question: your example used "mo" for Destruction Master. This table reads it as "ko" so the
consonant always means the school. If Master should stand out more, an alternative is a doubled
root for Master ("Koko…"), which costs one syllable on Master spells only.

Note: ki/ke (Apprentice/Expert) only differ by the e↔i drift. That's acceptable because the rest
of the phrase disambiguates, and the matcher only compares spells you know, but it's the
weakest pair in the table.

### 7.3 Tag syllables (from Heart of Magic)

**Tag alphabet:** 8 consonants, one per sound class, × 5 vowels = 40 syllables:
`b d f k l m r s` × `a e i o u`.

**Elements** (38 + none = 39 of 40; `le` spare):

| Tag | Syl | Tag | Syl | Tag | Syl | Tag | Syl |
|---|---|---|---|---|---|---|---|
| *none* | mu | earth | du | life | li | shield | se |
| acid | ka | eldritch | mi | light | lu | shock | ki |
| air | fa | fire | fe | magicka | mo | soul | su |
| apparition | fo | flesh | me | metal | fi | stamina | la |
| arcane | ra | force | fu | nature | ro | sun | lo |
| armor | bu | frost | ri | necrotic | de | time | ku |
| blood | bo | health | sa | poison | bi | trap | ba |
| construct | ko | holy | si | resistance | re | undead | do |
| creature | be | human | ma | shadow | so | water | ru |
| daedra | da | disease | di | | | weapon | ke |

**Techniques** (18 + none = 19):

| Tag | Syl | Tag | Syl | Tag | Syl |
|---|---|---|---|---|---|
| *none* | mu | fear | fe | siphon | su |
| cloak | ka | frenzy | fu | strengthen | ro |
| control | do | infuse | fi | summoning | ko |
| courage | ba | pacify | se | telekinesis | li |
| curing | sa | sacrifice | bo | teleport | le |
| curse | ma | sense | si | transform | mo |
| dispel | di | | | | |

The mnemonics are loose where letters ran out (shock = **ki** for "crackle", sun = **lo** for
"glow"). The tables live in a JSON data file, not in code, so they can be retuned without a
recompile. Changing them regenerates every incantation (§7.6).

**Primary tag** when a spell has several:
1. With Heart of Magic, prefer the element whose `elementSources` is `mgef`.
2. Then use a fixed priority list: damage elements first
   (fire, frost, shock, poison, acid, water, earth, air, force, necrotic, holy, shadow, sun…),
   then the rest alphabetically.
3. Techniques: summoning > teleport > transform > control > curing > siphon > the rest
   alphabetically.

**Spells Heart of Magic doesn't list:**
- **Element:** from the costliest effect's resist value (`FireResist` → fire, `FrostResist`
  → frost, `ElectricResist` → shock, `PoisonResist` → poison, `DiseaseResist` → disease), else
  *none*.
- **Technique:** *none*, except Conjuration spells that summon (archetype check), which get
  summoning.

**Each tag slot is an MCM toggle:** Elements on/off, Techniques on/off.

### 7.4 Groups and the first-pass sizing

A **group** is every spell that shares the meaning word (root + whichever tag slots are on). The
hash only has to be unique inside a group.

The first pass:
1. Build the scan pool: `GetAllSpells(None, true)` (spells taught by tomes) plus every spell the
   player currently knows, with spell-type filtering (§4.1).
2. Compute each spell's meaning word and count the group sizes.
3. Pick the smallest **n** (hash syllables) such that `maxGroup ≤ 0.5 × 40ⁿ`, i.e. no group more
   than half full. n is global, so **every incantation in the load order is the same length**.
4. Assign hashes (§7.5), save the table, and show a summary: spells, groups, largest group, n.

**Sized against your current catalog** (4,408 spells, a worst case because it includes NPC
spells):

| Tag slots on | Largest group | n | Total syllables | Example shape |
|---|---|---|---|---|
| none | 935 (Destruction Novice) | 3 | 4 | *Ka · Dobira* |
| elements | 233 | 2 | 4 | *Kafe · Dobi* |
| elements + techniques | 219 | 2 | 5 | *Kafemu · Dobi* |

The element slot is free: it takes the same 4 syllables as no tags, because it splits the
groups enough to drop a hash syllable. **Default: elements + techniques** (5 syllables). Your
2,400-spell load order would also land at n = 2.

### 7.5 Hash and stable assignment

- **Key:** `Plugin.esp|0xLLLLLL` (local form ID, `0xFFF` mask for ESL-flagged plugins),
  uppercased. This is the same key format as Heart of Magic, and it doesn't depend on load order.
- **Hash** (keeps Papyrus integer arithmetic below 2³¹):
  `h = 0; for each char c: h = (h × 31 + AsOrd(c)) mod 16777213`.
- **Slot:**
  1. `idx = h mod 40ⁿ`, written as n syllables in base 40.
  2. If the slot is **taken** in the group, or **too close** to a taken code (same after folding
     e↔i and o↔u), step `idx = (idx + 7919) mod 40ⁿ`. 7919 is prime and shares no factor with
     40ⁿ, so the probe visits every slot.
  3. At ≤50% load, probes stay short.
- **First pass order:** keys are sorted (JContainers `JArray.sort`) before assignment, so two
  players with the same plugins get the same incantations. That's shareable and good for
  community "grimoires".
- **Persistence:** `SKSE/Plugins/StorageUtilData/VoiceCasting/incantations.json`, global across
  all saves and characters. It stores the tables version, tag-slot config, n, and `key → code`.
- **Later runs only add.** On game load, spells in the pool with no entry are assigned into free
  slots. Existing incantations never change.
- **When n has to grow:** if a later mod pushes a group past the 50% limit, existing codes stay
  as they are and only that group goes over the limit. The MCM shows a warning and a
  **Rebuild** button (which regenerates everything, with a confirmation).
- **Lazy assignment:** a spell the player learns that isn't in the pool (quest or perk grants) is
  assigned the moment it's first seen.

### 7.6 Changing the config
Toggling a tag slot or editing the tag tables changes every meaning word. Tables are stored **per
config** (`incantations.<configHash>.json`), so switching back restores the old phrases, nothing
is lost. The first time a config is used, its first pass runs in the background with a progress
notification.

### 7.7 Learning your incantations
- **MCM "Grimoire" page:** known spells grouped by school/tier, with name, incantation and
  pronunciation. A filter box. Each row has "Speak to test", which enters cast mode in dry-run
  (match and report, no cast).
- **On learning a spell:** a notification, "*Flames* — **Kafemu Dobi**" (toggle).
- **Optional:** after each successful voice cast, a notification of the phrase that was matched.

---

## 8. Bind mode (player's own phrases)

Binds a phrase you choose to a spell. It stores **the transcript**, not audio, and matches it
with the same syllable matcher as incantations. Audio is a separate module (§9).

**Flow:**
1. Pick the spell: the MCM Grimoire row "Bind phrase…", or the power **"Bind Incantation"**,
   which binds the spell in your right hand (left if the right is empty).
2. Bind mode opens for 15 s with a distinct glow. Say the phrase.
3. A confirmation box: *Bind "by winter's teeth" to Ice Spike?*
   [Bind] [Try again] [Cancel]. STT runs a little differently each time, so an optional
   **"Say it again to confirm"** step stores both transcripts as accepted variants of the phrase.
4. **Rejected** if the phrase is under 2 syllables, or is within the accept threshold (§6.2) of
   another bound phrase, a known spell's name, or a known spell's incantation. The message names
   the clash.

**Storage:** per save by default (StorageUtil on the player, key `VC_Bind|<spellKey>`), with an
MCM toggle for a global file shared across characters. There's also Export/Import to a JSON file.

**Rules:**
- A spell can have up to 3 bound phrases.
- A bound phrase belongs to one spell.
- Forgetting a spell keeps its bindings dormant.

---

## 9. Audio-clip matching (separate module, later)

This is a separate structure and a separate setting, not part of bind mode.

- **It's a DLL:** `VoiceCastingAudio.dll` (SKSE, C++/CommonLibSSE-NG). It needs a C++ toolchain
  that isn't set up on this machine.
- **Its own capture:** its own record hotkey opens the mic (WASAPI). It doesn't go through
  SkyrimNet's STT.
- **Recording:** clips are stored per spell as feature sequences (MFCC frames) under
  `SKSE/Plugins/VoiceCasting/clips/`, with 1–3 takes per spell.
- **Recasting:** extracts features from the live clip, runs a DTW distance against the stored
  takes of known spells, and uses the same accept-plus-margin rule. It calls into Papyrus
  `VC_Core.OnAudioMatch(Spell)`, which goes to the same `CastAsPlayer`.
- **MCM:** the "Audio clips" source toggle and its own sensitivity settings only appear when
  `SKSE.GetPluginVersion("VoiceCastingAudio") > 0`.
- **Benefits:** works in any language or nonsense words, ignores STT spelling, and is faster
  since there's no STT round-trip.

---

## 10. MCM layout

- **General:**
  - Enable
  - Activation methods (power / lesser power / hotkey + key + hold or toggle)
  - Idle timeout
  - Stay on or one cast
  - Allow typed input
  - Notify on match / fizzle
  - Narrate casts to NPCs
- **Sources:** Names / Incantations / Bound phrases (and Audio when present), accept threshold,
  runner-up margin, filler-word list.
- **Casting:**
  - Cost multiplier, XP multiplier
  - Include powers
  - Target fallback
  - Concentration channel seconds, tick rate, stop words
- **Incantations:**
  - Element slot and technique slot toggles
  - Current n, group stats, over-limit warning
  - Rebuild
  - Heart of Magic catalog: detected / not detected
- **Grimoire:** known-spell list with incantations, test, bind.
- **Bindings:** list, remove, export / import, per-save vs global.
- **Debug:** log transcripts, log match scores, dry-run mode, dump table.

---

## 11. Scripts

| Script | Role |
|---|---|
| `VC_Core` (quest) | entry point `OnPlayerUtterance`, cast-mode state, timeouts |
| `VC_Hook` | the Phase 0 winner: mod-event listener or decorator global |
| `VC_Matcher` | normalisation, syllable parser, scoring, candidate cache |
| `VC_Incant` | tag resolution, first pass, hash/probe, table I/O |
| `VC_HoM` | Heart of Magic catalog reader (JContainers), optional |
| `VC_Cast` | eligibility, cost, targeting, cast, XP, concentration channel |
| `VC_Bind` | bind-mode flow, validation, storage, export |
| `VC_MCM` | SkyUI config |
| `VC_PowerToggle`, `VC_PowerBind` | magic-effect scripts for the powers |

The first pass runs on a background quest update loop in chunks (e.g. 100 spells per tick), so
there's no long script lag.

---

## 12. Phases

0. **Hook spike:** prove route A or B in game and record the exact event name and payload.
1. **Core:** cast mode (hotkey + power), Names source, `CastAsPlayer`, minimal MCM.
2. **Incantations:** tables, first pass, persistence, Grimoire page.
3. **Bind mode.**
4. **Heart of Magic tags:** until this lands, the meaning word is root-only (n = 3).
5. **Polish:** concentration channel tuning, NPC narration, dual-cast idea.
6. **Audio module:** separate DLL, only once a C++ toolchain is set up.

## 13. Open questions

1. Is the Master root "ko" (pattern) or "mo" (your example)? Or a doubled root?
2. Should powers and lesser powers be voice-castable, or spells only?
3. Bound phrases: per save (default) or global?
4. Final mod name.
5. Does `Spell.Cast` charge crime and bounty correctly when the player hits a non-hostile? Check
   in Phase 1.

---

## 14. Build status — 0.2.0 (casting side + MCM)

**0.2.0 adds the MCM** (MCM Helper, `MCM/Config/VoiceCasting/`, quest `VC_MCMQuest` 0x810):
- **Binding:** every setting binds straight to its `VC_*` global (`sourceType: GlobalValue`), so
  the console route below still works.
- **Hotkey:** the cast-mode hotkey is an MCM Helper keybind (`keybinds.json` →
  `VC_MCM.KeyToggleCastMode`). The old `VC_Hotkey` global is only a console fallback.
- **Pages:**
  - **General:** hotkey, idle timeout, one cast, messages, NPC narration, dry run.
  - **Matching:** names, incantations, powers.
  - **Casting:** cost, XP, channel time.
  - **Incantations:**
    - Tag syllables enum. Changing it builds that setting's table if it's new.
    - Table status, and Rebuild with a confirmation.
  - **Grimoire:** a dropdown of known spells with their incantations, filled at runtime with
    `SetMenuOptions`, plus a message-box list.
- **Not in the MCM:** the accept threshold and runner-up margin (§6.2) are still hard-coded in
  `VC_Matcher`.

Built ahead of the input side. Everything downstream of `VC_Core.Hear(String)` is in place and
waits on Phase 0 for real speech. Not yet tested in game.

**In 0.1.0:**
- **Cast mode** (§3): toggled by the *Voice of the Arcane* lesser power (added on install) or a
  hotkey. Idle timeout, one-cast option. Stop words end a channel. Casts are narrated to
  SkyrimNet as a short-lived `spell_cast` event.
- **Casting as the player** (§4): `VC_Cast`. Concentration spells are channelled in half-second
  ticks on their own alias.
- **Matching** (§6): `VC_Matcher`. Names (banded edit distance, filler words dropped) and
  incantations (weighted syllable distance, free prefix and suffix), with accept threshold plus
  runner-up margin.
- **Incantations** (§7): `VC_Incant`.
  - First pass sizing, stable hash and probe, near-key rule, one table per tag setting.
  - Heart of Magic tags via JContainers, with resist and archetype fallbacks. Phase 4 got pulled
    in, since the catalog was simple to read.

**Not yet:**
- Bind mode (§8), the audio module (§9).
- The real input hook (Phase 0 spike in `spike/`).

**Settings** (the MCM edits these; console `set <name> to <value>` also works):

| Global | Default | Meaning |
|---|---|---|
| VC_Hotkey | 0 | DX scan code toggling cast mode, 0 = none (run `cgf "VC_Core.Rebind"` after) |
| VC_IdleTimeout | 30 | seconds of silence before cast mode ends; 0 = never |
| VC_OneCast | 0 | 1 = cast mode ends after one cast |
| VC_CostMult / VC_XPMult | 1.0 | magicka cost / skill XP multipliers |
| VC_IncludePowers | 0 | 1 = powers and lesser powers answer too |
| VC_ChannelSeconds | 3 | how long a voiced concentration spell runs |
| VC_UseNames / VC_UseIncantations | 1 / 1 | matching sources |
| VC_TagSlots | 2 | 0 none, 1 element, 2 element + technique (separate table each) |
| VC_Notify | 1 | on-screen messages |
| VC_DryRun | 0 | 1 = match and report, never cast |
| VC_Narrate | 1 | tell SkyrimNet NPCs about voice casts |

**Console helpers:**
- `cgf "VC_Core.Hear" "kafemu dobi"`: feeds a line as if spoken (cast mode must be on)
- `cgf "VC_Core.Toggle"`
- `cgf "VC_Core.Grimoire"`
- `cgf "VC_Core.Rebuild"`

**Table:** `overwrite/SKSE/Plugins/StorageUtilData/VoiceCasting/incantations_t<slots>.json`:
- `k|<key>` → code
- `c|<near-key>` → key
- `g|<meaning>` → group size
- `meta.*` (hashLen, maxGroup, pool, built, catalog)

**Known risks to check in game:**
- `Spell.Cast` crime and bounty attribution.
- How concentration spells behave under repeated `Cast`.
- Whether `GetAllSpells(None, true)` covers your 1,627 player spells.
- First-pass time.
- Build note: the compiler's `-op` flag hung the assembler on the spike, so builds use no `-op`.

## 15. Phase 0 result (2026-11-04) and 0.2.1

**The spike log settled it: route A.**
- `SkyrimNet_SpeechStarted` arrives with the player as sender and a JSON `strArg`:
  `{"isNarration":false,"speakerFormId":20,"speakerName":"…","targetName":"…","text":"Sunfire."}`
- It fires for voiced and typed player lines.
- Player thoughts arrive with sender None (speakerFormId 0).
- **Route B:** a trigger can call a Papyrus decorator (the ping fired), but none of the string
  guesses ever reached Papyrus. Dropped.
- **0.2.1:** `VC_Core.OnSkyrimNetSpeech` takes the `text` field and passes it to
  `OnPlayerUtterance`.

**What the test showed about incantations:** Whisper turns nonsense into English.
"lomoro dasi" came back as "The Lomo Besse". Spell names transcribe cleanly ("Sunfire.").
Incantations need a recogniser that only listens for known phrases.

**Candidate:** Windows SAPI with a constrained grammar, the approach SVCM and Dragonborn Speaks
Naturally use.
- The desktop recogniser `MS-1033-80-DESK` (en-US) is installed on this machine.
- The grammar would be the known spells' incantations, with IPA pronunciations, plus names and
  stop words. That rejects anything outside the list and gives a confidence score.
- It would run as a separate helper exe (C#, .NET 8 SDK present) that feeds results back into
  `VC_Core.Hear`.
- Not built yet.

**Cosmetic:** codes are displayed in mixed case ("LEmUmU difu"). Papyrus's string cache keeps
the first casing it ever saw for each short string. Matching ignores case, so only display is
affected.

## 16. 0.3.x — length by cast time, DSN, native plugin plan (2026-11-04)

**Incantation length** (`VC_TagSlots`, now "Incantation length"):
- **Default mode 3, by cast time.** Codes are still assigned to every spell up front, so they
  stay deterministic.
- Charge time, `Spell.GetCastTime()`, sets the shape:

  | Charge time | Syllables | Shape |
  |---|---|---|
  | ≤ 0.5 s | 3 | root + 2 naming |
  | ≤ 1.0 s | 4 | root + element + 2 |
  | ≤ 2.0 s | 5 | root + element + technique + 2 |
  | longer | 6 | root + element + technique + 3 |

- **Crowded groups:** a group more than half full of its naming space gets one more naming
  syllable, for that group only.
- **Your 1,666 tome spells:** most have charge times of 0–0.5 s at every tier, so about 87%
  get 3 syllables. Only slow master-tier spells get 5–6.
- **Modes 0–2** are the old fixed shapes. Each mode has its own table file.
- **Existing saves** are moved to mode 3 once, by `dataVersion` in `VC_Core`.

**DSN (optional input):**
- `VC_Core.ExportDSN()` (also an MCM button) writes
  `SKSE/Plugins/VoiceCasting/DSN_ConsoleCommands.ini`:
  `kah doh bee=cgf "VC_Core.CastKey" "Skyrim.esm|0x012FCD"`, plus phrases for the toggle and
  for "cease".
- The user pastes it under `[ConsoleCommands]` in DSN's ini.
- `CastKey` goes through `OnVoiceKey`, which still requires cast mode.
- DSN supports 1.6.1170. It is never required.

**Native plugin (VoiceCasting.dll, CommonLibSSE-NG):**
- **Toolchain:** VS 2022 Build Tools (C++, CMake) via winget, and vcpkg at `C:\ClaudeCoding\vcpkg`.
- **Planned jobs:**
  1. **Description text:** append "Incantation: kah doh bee" to the spell's magic-menu
     description, the way Spell Leveling does with its own hook. Check that both mods can append
     together.
  2. **Built-in recogniser:** in-process Windows SAPI with a grammar of the known spells'
     incantations, given exact pronunciations, plus names and stop words. It only listens in
     cast mode, starts on speech, gives a confidence score, and needs no helper exe. That beats
     Whisper for made-up words, which Whisper turns into English, and its latency should be well
     under SkyrimNet's record → transcribe round trip.
  3. **Later options:**
     - Vosk: fast and offline, but its grammar only knows words already in the model, so it
       suits spell names and is weak for incantations.
     - faster-whisper with hotwords: needs a GPU.
     - A phoneme model (wav2vec2 via ONNX Runtime): the "own phonemes" route.
  4. **Proper-case display:** native string building avoids Papyrus's string-cache casing.

## 17. 0.4.0 — VoiceCasting.dll (spell description line)

**Source:** `native/`, built with `native/build.ps1`.
- CMake + vcpkg against CommonLibSSE-NG 13.1.0 at `C:\ClaudeCoding\extern\CommonLibSSE-NG`,
  with vcpkg at `C:\ClaudeCoding\vcpkg` (full history, for the builtin baseline).
- The build folder is `%LOCALAPPDATA%\vcast-build`.
- The mod's `build.ps1 -Package` includes the DLL and refuses to package without it.

**`describe`:**
- Hooks vfunc 1 of `GetMagicItemDescriptionFunctor` and of the magic menu's own copy.
- For that one call it appends `Incantation: Ka Dobi` to the last effect with text, then
  restores it.
- It chains with Spell Leveling, which hooks the same visitors the same way, so both lines show.
- Effects map to their spell, built at kDataLoaded.

**`table`:**
- Reads the JsonUtil table (`string` → `k|plugin|0xlocal`) and title-cases the codes, which
  fixes the mixed-case display in descriptions.
- Papyrus `VC_Core.SyncNative()` passes the path on every load and after each build.

**Papyrus API:** `VoiceCastingNative` provides GetVersion, LoadTable, TableSize,
SetDescriptionLine and IsDescriptionHooked.

**MCM:** Incantations → "Show in spell descriptions" (`VC_ShowInDescription` 0x811).

**SKSE log:** `My Games/Skyrim Special Edition/SKSE/VoiceCasting.log`. It records the mapped
effects count, the hooks, and the table size.

## 18. 0.5.0 — the built-in recogniser

VoiceCasting.dll now listens itself, with Windows speech recognition (SAPI 5, in-process, the
installed en-US engine MS-1033-80-DESK) against a fixed grammar instead of dictation, so it never
turns an incantation into English and answers as soon as the phrase ends (ResponseSpeed 350 ms).

- **Grammar** (`native/src/recog.cpp`, SRGS XML written to `%TEMP%\VoiceCasting-grammar.xml`): one
  item per known spell's incantation and name, plus the stop words. Incantation words carry their
  own pronunciation in SAPI phones (`sapi:pron="d ow b iy"`: a=aa, e=eh, i=iy, o=ow, u=uw), names
  use the dictionary. A **decoy** (GARBAGE plus 1–8 of ~190 everyday words) competes with them:
  without it "let me heal you" was forced onto an incantation at 0.87; with it ordinary talk wins
  the decoy, matches no key, and is dropped in the DLL.
- **Flow**: Papyrus `SyncListening` opens the microphone exactly while cast mode is on
  (`VoiceCastingNative.SetListening`), first sending the known spells (`SetVocabulary(keys, codes,
  names)`, skipped when unchanged). A match comes back on the main thread as the mod event
  `VoiceCasting_Heard` (strArg `key|heard text`, numArg confidence) → `OnNativeHeard` → below
  `VC_MinConfidence` it reports "unsure", else `OnVoiceKey` / stop.
- **Settings**: `VC_SpeechInput` 0x812 (0 SkyrimNet, 1 built-in (default), 2 both; without the DLL
  always SkyrimNet), `VC_MinConfidence` 0x813 (0.6). In "both", SkyrimNet lines are ignored for 8 s
  after the built-in recogniser answered, since whisper's copy of the same words arrives later.
- **Offline test** (`native/test/run.ps1` + `recotest.exe`): 250 incantations from the real table
  plus 8 names, spoken by Windows' TTS: 44/44 spells right (0.72–0.99, nearly all 0.99), 14/14
  everyday sentences cast nothing, stop/cease heard. A synthetic voice is the easy case; a real
  microphone with game audio will score lower, which the certainty slider is for.
- Also fixed: with "End after one cast", a voice-cast concentration spell was cut off on its first
  tick (ending cast mode ends the channel); cast mode now ends when the channel does.

## 19. 0.6.0 — always-on cast mode and latency

Goal from the user: input to execution under 200 ms (usable), 25 ms the aim (natural). False
positives inside sentences matter less, since cast mode gates everything.

- **Always in cast mode** (`VC_AlwaysOn` 0x814, default on): cast mode starts on every load, no idle
  timeout, "End after one cast" ignored. The power and hotkey still pause it until the next use or load.
- **Syllable tokens**: each incantation syllable is its own grammar word ("da fu mu si ki"), so the
  engine's running hypotheses grow a syllable at a time.
- **Firing from hypotheses** (`VC_CastTiming` 0x815): 0 = phrase finished (after the end-of-phrase
  silence, ResponseSpeed 250 ms); 1 = **whole phrase heard** (default: the first hypothesis that
  holds a complete phrase which no longer phrase starts with; prefixes wait for the final);
  2 = **fewest syllables** (≥ 2 syllables that fit only one spell). After an early fire, the rest of
  that utterance is ignored (reset on PHRASE_START); the final is logged as "after" for comparison.
- **Microphone**: the DLL opens the audio object itself and asks for 10 ms notifications (SAPI's
  default is 50).
- **Native cast**: fire-and-forget spells are cast in the DLL on the next main-thread task (≈ 1
  frame), mirroring VC_Cast.CastAsPlayer (effective cost × VC_CostMult, magicka check, crosshair
  target rules, CastSpellImmediate from the instant caster with the player as blame, magicka damage,
  XP = base cost × skill usage × VC_XPMult via AddSkillExperience). Papyrus only gets
  `VoiceCasting_Cast` afterwards for messages / narration. Concentration spells, powers and dry runs
  still go through Papyrus (`VoiceCasting_Heard`).
- **New spells while listening**: a 1 s watcher compares the player's spell counts and sends
  `VoiceCasting_SpellsChanged` → `SyncVocabulary`. The first incantation build also resyncs.
- **Measured offline** (`native/test/run.ps1 -Fire N`, 260 phrases, TTS voice, 58 tests; latency =
  engine's audio position at the report minus the last loud sample):

  | mode | correct | median | worst |
  |---|---|---|---|
  | 0 finished | 57/58 | +149 ms | +289 ms |
  | 1 whole phrase (default) | 58/58 | −43 ms | +133 ms |
  | 2 fewest syllables | 58/58 | −177 ms | +133 ms |

  Negative = fired before the final vowel had died away. Everyday sentences cast nothing in all
  modes. In game add capture buffering (~10 ms) and up to one frame for the main-thread cast. Not
  yet measured with a real microphone; VoiceCasting.log has a line per report ("N ms after its last
  sound") and per cast ("N ms after hearing") for that.

## 20. 0.6.1: Grimoire page fixes

- **Crash on the Grimoire page during "Rebuild incantations"** (MCM Helper, `MenuControl::GetShortText`
  reading a null string). The candidate list was refreshed in place: the rebuild's thread reset it
  while the page's thread was reading it, so the dropdown got empty (None) entries. The refresh now
  fills new arrays and swaps them in one step, only one refresh runs at a time, and every label is a
  real string. The page also resets its stored pick to 0 so it never points past a shorter list.
- **Slow page:** opening it reread every spell (about a dozen engine calls each, roughly one frame per
  call). `GrimoireLines` now returns the cached list at once and rereads in the background
  (`VoiceCasting_RefreshCandidates` mod event); a changed list shows next time the page opens.
- Author is Darkon47 (ESP header and DLL info), the Nexus name; was Shou before 0.8.5.

## 21. 0.6.2: key casts and what it heard

- In 0.6.0 a voice key could miss (`That spell is not one you know`) or find a None spell (concentration spells did nothing): the candidate list was being refilled in place while the cast read it. 0.6.1 swaps the list in whole; 0.6.2 also looks keys up in the list as it is and rereads only on a miss (`FindKey`), so a key cast no longer waits on a full reread.
- `VC_ShowHeard` (0x816, default on), MCM General: the DLL shows each settled phrase on screen as `Heard "ka me ro" -> Sparks (91%)`, `no spell` for ordinary talk, `unsure` below the certainty setting. Uses Debug.Notification's engine function (ID 52050 / 52933).


## 22. 0.6.3: concentration spells are a one-second burst

Both in-game freezes (16:31 and 16:40 on 2026-11-04) came right after "ka me ro" (Sparks), the
first concentration spells cast. The Papyrus channel cast them with `Spell.Cast` every half second;
a concentration spell cast that way does not end on its own, so each tick started another beam on
top of the last. Now the DLL channels: one tick (half the cost and XP) every 0.5 s for
VC_ChannelSeconds, and every tick and every stop first calls `InterruptCast` on the player's instant
caster, so at most one cast is ever running. Stop words, cast mode ending, running out of magicka and
the time limit all end it; Papyrus hears `VoiceCasting_ChannelEnded` (for End after one cast).
Concentration spells chosen in Papyrus (SkyrimNet input) go through `VoiceCastingNative.CastKey`
to the same channel; VC_ChannelAlias's own channel is only the fallback without the DLL.

Untested in game: whether `MagicCaster::InterruptCast` on the instant caster really ends a beam.
The log shows `channel: ... for N more ticks` and `channel: ended (why)`.

**Revised before release (user's call):** no channel at all. A concentration spell is one cast,
charged its per-second cost once, and the instant caster is told to end it after one second of
unpaused game (100 ms ticks) or on a stop word; nothing is recast while it runs. `VC_Concentration`
(0x817, MCM Casting page): 0 Off (concentration spells leave the vocabulary), 1 One-second burst
(default). Without the DLL they are always off. The Channel time slider (0x809) is gone from the MCM.
Log lines: `burst: <spell> for 1 s`, `burst: ended (why)`.

## 23. 0.6.4: burst length, spell swaps

- Bursts ran 0.73-1.0 s in game: the end was counted in free-running 100 ms ticks. Now the burst
  measures unpaused time on the clock from the cast (50 ms checks), lasts VC_ChannelSeconds (0x809,
  MCM "Burst length", 0.5-30 s, ESP default 5; old saves keep their value), and pays the per-second
  cost at the start of each second; running out of magicka ends it.
- A newly learned spell (Frost Skull, "ka ri la") was never listened for: the vocabulary stayed at
  15 phrases all session. Both the DLL's watcher and Papyrus' candidate signature counted spells, so
  a spell swapped for another (upgrade mods) changed nothing. `hearing::spell_signature` is now an
  FNV-1a hash of the spells' form ids, also used by Papyrus (`VoiceCastingNative.SpellSignature`).
- Every vocabulary change logs its phrases (`vocabulary: ...`).
- **Any incantation (0.6.4):** the grammar also holds one open path, weight 0.5: a root syllable
  (k l t z m x a e i o u) then 2-5 syllables from b d f k l m r s x a e i o u, the alphabet
  VC_Incant builds every code from. Listed phrases are the same words, so they still match by text
  and still fire early. A finished recognition that is no listed phrase but is all such syllables
  (`Heard::syllables`) is looked up in the whole table (`table::key_for`, spaces ignored): a spell
  the player has (`HasSpell`) casts, at the certainty setting; otherwise the screen says
  "unknown incantation" or "<spell>, not a spell you know". These fire only after the phrase-ending
  pause (~250 ms). `VC_AnyIncantation` (0x818, MCM General, default on). Not yet measured with
  run.ps1: the open path may pull ordinary speech away from the decoy and could cost accuracy.
- **Revised (user's design):** with VC_AnyIncantation on, chanted phrases are no longer in the
  grammar at all: it is the stop words, spell names, the decoy and the syllable pattern (root, then
  2-6 syllables; every real code is 3-6). The known codes only drive matching: exact text (early
  firing as before), else `Index::closest`, the known code of the same length nearest by syllable
  cost (vowel e~i / o~u 0.5, other vowel 0.75, consonant 1), accepted within 0.5 + 0.5 x syllables
  and at least 1 clear of the runner-up, else the whole-table lookup. Off: chanted phrases listed.
- **Test fix:** run.ps1 took its sample "incantations" from the table's `c|` index, which holds only
  the naming syllables without the school root, so every offline figure before 0.6.4 (58/58 etc.)
  was measured on codes no player says. It now uses the real codes (`k|` values). Real figures,
  fire mode 1, synthetic voice, 40 incantations + 4 names + 14 sentences:

  | grammar                          | known | right | wrong | unheard |
  |----------------------------------|-------|-------|-------|---------|
  | listed (old)                     | 250   | 43    | 6     | 9       |
  | whole table listed               | 1668  | 40    | 10    | 8       |
  | syllables, exact + table         | 250   | 37    | 0     | 21      |
  | syllables + nearest known        | 250   | 40    | 0     | 18      |
  | syllables + nearest known        | 50    | 43    | 0     | 15      |
  | listed (old)                     | 50    | 48    | 1     | 9       |

  No everyday sentence cast in any run. `run.ps1 -Listed` tests the old grammar.

## 24. 0.7.0: an alphabet the recogniser can tell apart

`test/confusion.ps1` had Windows' voice say 240 random syllable triples over 17 consonants x 5
vowels, heard as free syllables. Vowels were the weak point (e heard as i 14%, a/o and o/u swapped
10-15%); of the consonants, m (63%, heard as l) and t (83%, heard as s) were worst, and those were
two of the school roots. Only 32% of triples came back whole. With vowels a i u and consonants
b d f k l n r s w y z it was 61%, every one of b d f l r s z at 100%.

The new alphabet (VC_Incant, recog::Options defaults):

| part          | old                     | new                                   |
|---------------|-------------------------|---------------------------------------|
| school root   | k l t z m               | k l z d s (destruction, restoration, conjuration, alteration, illusion) |
| tier vowel    | a i u e o (5 tiers)     | a novice/apprentice, i adept, u expert/master |
| other syllables | b d f k l m r s x aeiou (40) | b d f k l r s z x a i u (24)     |

Element syllables: 39 names onto 24 syllables, so the 23 most common (ElementPriority) have their
own and the rest share a kindred one; techniques (19) all have their own. Hash words count in base
24 (`SylBase`, `PowSyl`); NameLen grows a group's naming length as needed. Tables are new files
(`incantations_v2_t*`), so every spell gets a new incantation on first load; the old tables stay.

The fuzzy match (`Index::closest`) is now an edit distance over syllables: vowel slip 0.5, a
consonant pair the engine confuses (m/l, t/s, g/d, v/b, n/l, w/l, p/b, h/k, n/r) 0.75, other
consonant 1, dropped or extra syllable 1 (the engine splits or merges about one phrase in five);
accepted within 0.5 + 0.5 x the code's syllables and `fuzzy_margin` (0.75) clear of the runner-up.

`test/alphabet.ps1`, 50 random known spells, 40 said, 10 everyday sentences, synthetic voice:

| alphabet | grammar | right | wrong | unheard | false |
|----------|---------|-------|-------|---------|-------|
| old      | syllables + nearest | 28 | 0 | 12 | 0 |
| old      | listed              | 35 | 1 | 4  | 0 |
| new (3 sets) | syllables + nearest | 38, 39, 38-40 | 0 | 0-2 | 0 |
| new (3 sets) | listed              | 40, 40, 40   | 0 | 0   | 0 |

## 25. 0.7.0: bind mode

The player binds their own phrase to a spell (§8, reworked for the built-in recogniser):

1. MCM Grimoire: pick the spell, then **Bind words** or **Bind a chant**.
2. The menu closes; a notification asks for the phrase. `VoiceCastingNative.CapturePhrase(mode)`
   switches the spell grammar off and either Windows dictation (words) or a free-chant grammar
   (any 1-8 syllables over b d f g h k l m n p r s t v w y z x a e i o u) on, opening the microphone
   even outside cast mode. The first phrase comes back once as `VoiceCasting_Captured`
   ("words|..." / "chant|..."). Dictation turns made-up chants into words ("zoo rah kee bah" ->
   "due rocky bought"), hence the two choices.
3. "Say it again to confirm": a second capture must match (same word count, at most one word or
   syllable different). Both takes are kept when they differ.
4. Rejected: under 4 letters, already bound to another spell, or the same as a known spell's name
   or incantation. 15 s of silence cancels.

What is stored is what the engine heard in the player's voice ("by winter's teeth" was heard as
"by winter steve"), which is what it hears again later. Storage: StorageUtil lists on the player,
VC_BindKeys / VC_BindPhrases (per save), at most three per spell. `SetBindings` lists them in the
grammar: words as words, chants with their own pronunciation (`Phrase::listed`), so they fire
early like spell names.

`test/bindtest.ps1`: 4 word phrases and 4 chants captured, bound next to 50 incantations and said
again at a slower and a faster rate: 16/16 cast the bound spell, 0 wrong; 6 everyday sentences
(including "burn the letter", "the north road") cast nothing.

Not yet: binding from a power or the equipped spell, a global (cross-save) store, export/import,
and the SkyrimNet path does not know bound phrases.

## 26. 0.7.1: capacity, illusion root, Grimoire rows, bindings outside the save

- **s and z.** They differ only in voicing. The synthetic voice rarely confused them (z heard as s
  1 time in 27, never with the a i u alphabet), and NearKey already folds them (with k~g, d~t,
  f~v, b~p), so no two codes differ only by s/z. But as roots that fold put conjuration (z) and
  illusion (s) in one pool of codes. Illusion's root is now **r** (100% in both confusion runs, not
  folded with anything). Roots: k l z d r. Tables move to `incantations_v3_t*` (rebuilt once).
- **Capacity.** GroupLen now counts in near-keys (7 consonant classes x 3 vowels = 21 per
  syllable, `PowNear`), not raw codes (24): a group is at most half full, so three syllables hold
  220 spells per group and four hold 4630. Regrouping the real 1671-spell table under the new
  roots, the largest three-syllable groups are conjuration novice/apprentice and expert/master
  (221 each): they get four syllables; everything else stays at three. At 4000+ spells the
  conjuration and destruction root groups are four syllables. The extension is per group, decided
  when the table is built, so lengths stay predictable; a late spell (GetOrAssign) uses its group's
  length.
- **Powers** no longer answer the voice at all (VC_IncludePowers is not read; MCM toggle gone).
- **MCM.** The Casting page (cost, XP, concentration) moved into a "Spells" page with the old
  Matching toggles. The Grimoire page is built by VC_MCM.OnPageReset (after MCM Helper's own,
  as Better Third Person Selection does): a header per school (by the code's root letter) and a
  menu row per known spell, incantation on the right ("+N" when it has bound phrases), the info
  text listing its phrases, and the menu offering Bind words / Bind a chant / Remove my phrases.
  Two columns, split evenly; SkyUI's 128-option page limit caps it at 124 rows. The dropdown and
  the message-box list are gone.
- **Bindings** are in `StorageUtilData/VoiceCasting/bindings.json` (JsonUtil, saved after every
  change), shared by every character and untouched by save corruption. 0.7.0's per-save lists are
  moved into the file on first load.

## 27. 0.7.2: the reread pile-up

In game on 0.7.1 nothing had an incantation (no v3 table was built, so no description line and
"vocabulary: (no spells)"). The save held about 40 suspended RefreshCandidates threads: the DLL's
watcher hashed every spell on the player, abilities included, mods toggle abilities constantly, so
it reported a change about every second, and each report queued another full reread behind the
`While refreshing` wait. Papyrus was busy rereading and the table build never got its turn.

- `spell_signature` counts castable spells only (SpellType kSpell).
- RefreshCandidates never waits: a request while one runs sets `refreshAgain`, the running one makes
  one more pass, and when the list changed it sends VoiceCasting_SpellsChanged so the recogniser
  gets it. At most one reread runs.
- The Grimoire takes its names from the labels (or the spells) when the list was read by older code
  without titles; that is why its rows showed no names.

The restored threads from the save still run once more with their old code; with the stable
signature each returns at once after the first.

**Revised before release: no polling at all.** The DLL's once-a-second watcher is gone. It
registers for the game's `SpellsLearned` event (sent when the player learns a spell: tomes,
trainers, quest and script grants with the "spell learned" message) and passes it on as
VoiceCasting_SpellsChanged; Papyrus rereads once (folded as above) and, when listening, hands the
recogniser the new list. The MCM's **Update my spells** (Spells page, and the Grimoire's first
row) forces a reread for spells a mod adds silently; such a spell casts meanwhile anyway, since a
heard incantation no phrase matches is looked up in the whole table.

## 28. 0.7.3: threads restored from saves

0.7.2 in game: still no table, list empty, Rebuild did nothing. The save held 103 suspended
OnSpellsChanged threads from 0.7.1's once-a-second rereads. A save keeps running threads with the
code they were started with, so each ran 0.7.1's RefreshCandidates ("differs from the in-game
resource files - using version from save"): it called the new AddCandidate with the old argument
count, failed, and wrote an empty list back. The build thread, also restored, sat behind them in
SyncListening with `building` still true, so every new build request (on load, the Rebuild button)
returned at once.

- VC_Core's list state is renamed (cand* -> known*, refreshing -> rereading); the old names stay as
  unused legacy variables, so old threads can no longer clobber the list. `DecoyOldRereads` keeps
  candSignature equal to what 0.7.1's code computes and clears `refreshing`, so each old thread
  finds "nothing changed" and returns at once.
- VC_PlayerAlias's flag is `buildRunning` (old `building` kept, unused). A build beats a heartbeat
  (`VC_Incant.Beat`, real hours played, every 50 spells); a new request takes over from one silent
  for two minutes of play.
- After the old threads drain, a fresh save is clean of them.

## 29. 0.8.0: the DLL builds the table, one file per plugin

The table is no longer built by Papyrus (VC_Incant.BuildAll was slow, and a save's restored threads
could hold it up for good). `incant_core` (plain C++, tested by `test/incanttest.cpp`) holds the
alphabet, meaning words, hashing, group sizing and assignment, ported unchanged; `incant.cpp`
gathers spells from the game (every spell a spell tome teaches, plus the player's own after a load,
plus any spell asked for by `CodeOf`), reads Heart of Magic's catalog for tags, and keeps one file
per plugin outside any save:

    Data/SKSE/Plugins/VoiceCasting/Incantations/mode<N>/<Plugin>.json
    { "plugin", "alphabet": 3, "mode", "fixed": { "0x012FCD": "ka dibi" }, "added": { ... } }

- Every file in the folder is read first (also for plugins not loaded), shipped `fixed` codes before
  this machine's `added` ones, and their near-keys reserved. Spells with no code are assigned in a
  fixed order (plugin name, then form id), so codes do not depend on load order, and only the
  plugins that gained codes are rewritten (MO2: overwrite). Codes never change once given.
- Group sizes count reserved plus new spells; a crowded group's new spells get one more syllable.
- Built at kDataLoaded (tome spells: descriptions work before a save loads) and again by Papyrus
  after a load (BuildTable, adds the player's spells). Rebuild drops this machine's `added` codes.
- Shipping: `tools/promote.ps1` copies the game's files into `Incantations/` with every code moved to
  `fixed`; build.ps1 -Package puts them under SKSE/Plugins/VoiceCasting/Incantations.
- incanttest, 1668 and 4500 made-up spells, both length modes: every spell coded, no near-key
  clash, identical codes for any input order, shipped codes unchanged with two plugins added.

Matcher fixes from play ("la duza" heard as "la di za", "la du si"; the player also knows la ziza,
la zidu, la ladu): a same-length phrase is compared slip by slip only (a dropped plus an extra
syllable let "la du si" slide onto "la la du" for 2, blocking the match); `fuzzy_margin` 0.5; s/z a
near pair (0.75). alphabet.ps1 at margin 0.5, four sets: 37-40/40, 0 wrong, 0 false.

## 30. 0.8.1: bursts renewed, concentration off means off

- Bursts ended early in game whatever their length: a concentration spell cast through the instant
  caster fades by itself after about a second (which is also why 0.6.3's one-second burst looked
  right). The burst now renews the cast every 0.9 s, ending the old cast first (InterruptCast), so
  one cast is ever live, as 0.6.2's freeze requires; renewals are free, the cost stays per second.
  The log says `burst: ended (why) after N s, M cast(s)`.
- With VC_Concentration off, concentration spells were already left out of the phrase list (so the
  nearest-spell match never considers them); the whole-table lookup for unlisted syllables now
  skips them too instead of finding one and failing to cast it.

## 31. 0.8.2: cards for spells no tome teaches

A spell from a quest or a mod's script (no spell tome, so not in the startup pool) had no code until
Papyrus reread the list after "spell learned", a moment after the learn message's card was drawn, so
its card showed no incantation. The description hook now asks `incant::code_for` when the table has
no code for a spell it is drawing: the spell is coded on the spot (milliseconds, saved to its
plugin's file like any other). Spells that cannot have a code (no school, not castable) are
remembered so they are not asked about again until the next build.

## 32. 0.8.3: voice casts as real casts for other mods

- **Skill XP** goes through `Actor::UseSkill(skill, points, spell)`, the game's own "skill used"
  call, instead of `PlayerCharacter::AddSkillExperience` (raw XP): it applies the skill's XP rate
  and learning bonuses (standing stones, "skills improve faster" effects), as a hand cast does.
  Points as before: base cost x skill usage multiplier x the MCM XP slider.
- **Spell-cast event**: custom skill frameworks (Pyromancy / Cryomancy / Electromancy) and the like
  listen for TESSpellCastEvent (Papyrus OnSpellCast). A sink watches it during each voice cast; if
  the game did not send one for the instant caster, Voice Casting sends it, so mods see it once.
  Burst renewals send none (one event per voice cast). The log says once which way it went:
  `spell cast event: the game sends it ...` / `... Voice Casting sends it`.

## 33. 0.8.4: MCM layout, IPA spelling

The pages filled left to right (MCM Helper takes `cursorFillMode` for the whole menu only), so
controls alternated columns: Burst length sat beside its enum, whose help said "below". Every
control now has an explicit `position` (SkyUI: row x 2 + column), labels are short enough for
half a page, and the one-line pronunciation note that ran off the edge is a Pronunciation list:
one row per sound, IPA symbol as the label, an English word as the value, details in the help.

Spelling (Incantations page, MCM Helper ModSettingInt `iSpelling:Incantations`, kept in
MCM\Settings\VoiceCasting.ini, so no ESP change): Plain "Ka Dibi" or IPA "/ka di.bi/", a broad
(phonemic) transcription: slashes, a dot between syllables, lowercase. `table::shown` converts for
display only (cards, Grimoire values; the Grimoire info text shows both); matching, keys and files
keep the plain letters. Broad on purpose: the narrow symbols ([ɑ] for father's a, [ɹ] for the
English r) are not in Skyrim's default UI font and would show as blanks, so /a/ and /r/ are
written, as English dictionaries do. The r is the English approximant, not a trill: the
recogniser's voice model is English. Concentration bursts keep pulsing (renewed every 0.9 s):
the user prefers that to a hand-held cast that would take over the player's hand.

## 34. 0.8.5: author Darkon47, match tolerance

Author is Darkon47 (the user's Nexus name) in the ESP header and the DLL info.

Match tolerance (General page, right column): how far a heard syllable sequence may be from the
nearest known incantation and still cast it. `recog::Options::fuzzy_tolerance` multiplies the
allowance in `closest()`: limit = tolerance x (0.5 x syllables + 0.5), so 1 keeps the old rule
(2 points for three syllables), 0 casts exact matches only, 2 doubles it. The margin over the
runner-up (`fuzzy_margin`, 0.5) is unchanged, so a wider tolerance never casts when two spells
are about as near. Stored as MCM Helper settings, no ESP change: `fTolerance:Recognizer` (slider,
0 to 2, step 0.05) and `sTolerance:Recognizer` (typed box; MCM Helper's input control stores only
text). VC_MCM.ToleranceSlid / ToleranceTyped keep the two in step and RefreshMenu; typed text that
is not a plain number is refused (Papyrus would read it as 0, exact-only). VC_Core passes the
number to SetRecognizerOptions on menu close; a negative (missing) value means 1.
recotest takes `--tolerance` for offline runs.
## 35. 0.9.0: the API, deregistering, Listen for

Hooks for other mods (docs/API.md is the reference). SKSE plugins get `IVoiceCasting`
(include/VoiceCastingAPI.h) through SKSE messaging at kPostPostLoad or the exported
`VoiceCasting_GetAPI`. There are three live hooks:
- pre-cast: swap the spell, scale its cost and XP, or cancel it with a reason;
- post-cast: hears the result;
- registration: sees each spell with its proposed incantation and the alphabet rules, and can
  override the incantation or deregister the spell.

Papyrus (VoiceCastingApi.psc) gets the same powers as settings made ahead of time (SwapSpell,
SetCostMultiplier, SetExperienceMultiplier, SetIncantation, Deregister), plus the events
VoiceCasting_PostCast and VoiceCasting_Registration. The spell is each event's sender. Papyrus
can't answer mid-cast without delaying it.

Every voice cast now goes through `hearing::cast_key` in the DLL (VC_Core.CastCandidate calls
CastKey whenever the DLL is present), so the hooks see SkyrimNet and API casts too. The order
inside a cast:
1. the deregistration check;
2. Papyrus swaps and multipliers;
3. the C++ pre-cast hooks;
4. the cast (Terms carry the multipliers into the burst's per-second charges);
5. the post-cast hooks and the Papyrus event.

Deregistration (api.cpp) is a set of owners per spell key: "player" from the Grimoire (saved in
SKSE/Plugins/VoiceCasting/deregistered.json, shared by all characters), a mod's name through the
API (for the session), or "registration hook" (decided again at every build). A deregistered
spell's code stays in the generator, so it stays reserved, but `incant::publish` leaves it out
of table::. That hides it from cards (describe), CodeOf and the Grimoire, and from
`table::key_for`, so heard_unlisted can't find it. listen.cpp's phrase list skips its
incantation, name and bound phrases. cast_key refuses it ("not voice-cast"). VC_Core blanks its
name and code in the known list, so neither matcher matches it, and keeps the row for the
Grimoire's "Not voice-cast" group, whose menu offers "Voice-cast this spell again". A change bumps
`api::epoch`, which is part of ReadCandidates' signature, and sends VoiceCasting_Registration,
which VC_Core answers by rereading and resyncing the vocabulary.

Overrides are validated by `incant::check_code`: alphabet syllables only, 3 to 8 of them, the
spell's own root first, and a near-key clashing with no other spell's code or override. A spell's
original code stays reserved while overridden. Overrides are runtime only: hooks decide again at
each build, and scripts set theirs again on each load. incant's lock became recursive, since a
registration hook may call the API mid-build.

The "Hear as syllables" toggle (0x818) is now the enum "Listen for: Only my spells / The whole
system". It keeps the same values, so a player's existing choice carries over.
### 35b. Strength and modifier words (for the two planned submods)

Checked against the two submods before the API ships. Triple casting is one stronger cast; the
empowering submod lengthens an incantation with words it chooses.
- PreCast gains magnitudeMultiplier, durationMultiplier and modifiers; PostCast reports them.
- **Magnitude** is CastSpellImmediate's effectiveness, as dual casting uses it.
- **Duration** is applied through TESActiveEffectApplyRemoveEvent. For 8 s after a voice cast
  with a duration multiplier, each of that spell's effects the player lands has its
  ActiveEffect::duration scaled. Concentration spells are left alone: their effects last as long
  as the burst.
- **Area and range** are not per cast. Copying a spell at runtime would need a dynamic form ID,
  which is unsafe for a projectile in flight across a save. Submods ship wider spells and swap to
  them in a pre-cast hook.
- **Modifier words** are registered by id (api::register_modifier). They are 1 to 4 ordinary words,
  with no incantation syllable, stop word or duplicate. Papyrus can give each word magnitude,
  duration and cost multipliers.
- **Grammar:** with modifiers, the root rule becomes up to 3 modifiers, the phrase, then up to 3
  more. recog::take_modifiers strips them from the result (longest first, leaving something for
  the spell) and reports their ids.
- **Early firing** is off while any modifier exists, so trailing words are heard. That costs about
  the 250 ms phrase-end pause.
- **Offline test** (test/modtest.ps1, TTS): all 7 incantations with 0 to 3 modifiers gave the
  right spell and modifiers, in both listen modes. "magna" alone cast nothing. "that was a long
  day" heard "long" as a modifier but matched no spell, so nothing cast.

Bind check: a new phrase is also checked against every code in the table
(incant::sound_owner, near-key, including reserved and overridden codes), not only the player's
spells. With incantations heard as syllables, a chant shaped like an unlearned spell's would
otherwise take its words.
## 36. 0.9.1: no limits for submods, recitations

Nothing caps what a submod can do:
- modifier words can be any length and any number of them can come on each side of an
  incantation (repeat "0-");
- multipliers have no upper bound, and only negative or non-finite values count as 1.

Recitations are for passages too long to say with a cast, such as a whole short story bound to a
spell:
- api::register_recitation splits the text into chunks (incant::chunk_text: 3 to 8 plain words,
  broken at punctuation; game-free, so recotest uses it too).
- The grammar's public rule becomes one of "[modifiers] phrase [modifiers]" or a run of one or
  more recitation chunks. recog::take_recitation splits a result back into chunk numbers and
  credits the recitation that owns most of them.
- Each chunk heard counts once, in any order. A recitation's progress (the share of chunks
  heard) is forgotten after its timeout with nothing more read.
- The next cast of its spell (or any spell) carries the charges in PreCast::recitations as
  "id=fraction", and Papyrus multipliers are interpolated by that fraction. A cast that goes off
  spends them.
- While any recitation exists, early firing is off, so a spell's name at the start of a sentence
  isn't cast mid-reading.

Offline (test/recitetest.ps1, TTS), in both listen modes:
- the opening of The Tell-Tale Heart (21 chunks) gave 21 of 21 heard and no casts while
  reading;
- casting beside it, with and without modifiers, gave 6 of 6;
- with a 2,500-word second recitation (457 chunks) registered, 8 of 8 casts and non-casts came
  out right.

A human reader's misread chunks won't count, since chunks are listened for word for word. That
is untested with a real voice.
## 37. 0.9.2: the submod decides about waiting and unfinished readings

Waiting for a phrase's end (no early firing) is `recog::Options::wait_for_end`. It is not part of
the grammar, so changing it is cheap. It is set only:
- while a recitation is being read: `api::reading_now`, a chunk heard in the last 8 s and not
  paused; or
- while a mod holds `SetWaitForPhraseEnd`.

listen's tick thread checks this every 250 ms and hands over new options when it changes.
Registered modifiers and recitations no longer force waiting.

Offline (test/modtest.ps1, TTS), early casts now counted:
- without the wait, 7 of 10: leading modifiers and plain casts work, fast, and trailing
  modifiers miss, since the spell fires first;
- with `--wait`, 9 of 10 (all but the long-day sentence, which casts nothing anyway);
- reading the passage with no wait at all (the worst case, before the first chunk turns it on)
  cast nothing, 21 of 21 chunks.

Unfinished recitations do nothing by themselves. The tools are:
- `quietSeconds`, the quiet notice once per stretch of silence (hook, Papyrus
  `VoiceCasting_RecitationQuiet`, sent from the tick thread through a main-thread task);
- the opt-in `kForgetWhenQuiet`;
- Pause and Resume: a paused passage leaves the grammar, keeps its progress and doesn't go quiet;
- `kDontChargeCasts`, so casts don't carry or spend it;
- `PreCast::keepRecitations`, so a cast leaves it unspent;
- the C++ `RecitationHook` for progress and quiet notices.

The old timeout that forgot a reading by itself is gone.
## 38. 0.9.3: the API's final layout (version 2)

The layout can no longer need changing between builds:
- **Opaque contexts.** Hooks get a `Context*` and read or set values by name through
  GetFloat/SetFloat/GetInt/SetInt/GetString/SetString/GetForm/SetForm. Internally (api.h) a
  context is a map of name to {type, number, text, form id, writable}. Forms are kept by id, so a
  parked context can't dangle. Names starting "x." are created on set, for mods' own values.
- **A sized table.** `IVoiceCasting` starts with `size` and `version` and is append-only.
  `VC_API_HAS` checks a function's offset against `size`. test/apicheck.cpp compiles the header
  alone and pins every offset with static_asserts.
- **One hook function.** `AddHook(event, hook, user, priority)` for every event: heard, command,
  precast, postcast, registration, recitation, bursttick, burstend, listening.
- **Query(what, argument)** answers read-only questions as text, so later DLLs can tell mods new
  things without a new function.

More freedom for submods:
- `heard` sees everything the recogniser settles on and can cancel it or name any spell. It runs
  as a main-thread task only while a hook exists; with none, on_heard routes as before.
- `precast` can set the spell, target (ObjectRefHandle in Terms), magnitude, duration, cost,
  costOverride, experience, count (repeat casts, capped at 100 a go), burstSeconds, cancel and
  reason, handled (the hook cast it itself), keepRecitations.
- `bursttick` can stop or re-length a burst each second.
- Commands (`RegisterCommand`) are phrases tied to no spell, listed with key "cmd:<id>". They
  never fire on a running guess and need confidence of at least max(MCM certainty, 0.8): offline
  the phrase scored 0.92 and near misses 0.68 to 0.78, and a running guess was forced onto them.
- `SetRecitationProgress`.

Papyrus gets the same reach through held casts: `HoldCasts(owner, true)` parks each cast after the
C++ hooks (api::park), sends VoiceCasting_PreCast with its id, and continues on ReleaseCast or
after the hold time (1 s, SetCastHoldSeconds; the tick thread releases overdue ones).
Get/SetCast{Float,Int,String,Form}(id, name) reach the same context; id 0 is the last finished
cast, frozen. cast_key is now two phases: build the context and run pre_cast, then finish_cast.

The 0.9.0 to 0.9.2 test builds reported version 1 with other layouts and were never published;
version 2 is the first public one.
## 39. 0.9.4: command certainty, area and range, the two add-ons

**Command certainty** is an MCM slider (General, right column; ModSettingFloat
`fCommandCertainty:Recognizer`, default 0.8) passed to the DLL by
VoiceCastingNative.SetCommandConfidence at load and on change. It replaces the fixed
max(MCM certainty, 0.8). A command that scores under it is logged.

**Area** (`precast` value `area`): `widened()` in listen.cpp makes a copy of the spell with the
factory (IFormFactory, a runtime form id) and each effect's EFIT area scaled, cached per spell
and per 0.05 step for the session (2000 at most). The game reads area from the spell when the
effect lands, so it can't be changed on the original for one cast. The copy shares the
original's EffectSettings, keywords, SPIT data and equip slot; its Effects are new objects sharing
the condition lists (nothing is ever freed). Cost, UseSkill, the spell-cast event and the API
contexts keep naming the original; the duration stretch watches the copy's id. Effects with area
0 are left alone, and a spell with none is cast as it is. A copy still live at a save isn't in
the save.

**Range** (`range`): each projectile base's `data.range` is scaled for the length of
CastSpellImmediate and restored after, on the assumption that the projectile takes its range at
launch.

Neither has been seen working in game yet.

**The add-ons** live in native/submods/ (sources) and submods/ (their Data files), built by the
same CMake project as separate plugins on the public header only. Both get the interface from
the exported VoiceCasting_GetAPI at kPostPostLoad, so load order doesn't matter.
- Metamagic: JSON modifiers (magna, longa, vasta, procul, gemini, tria, parva, eterna, docta),
  each scaling cast values, with maxPerCast, combatLimit, minSkill and repeatsStack.
  "gemina" and "perpetua" were dropped: offline the first was heard as "tria" and the second
  not at all.
- Recitations: JSON entries pointing at text files, with atFull multipliers, curve, minimum,
  requireWhole, whenQuiet (keep, pause, forget), resume and restart command words, and mishaps.
  It registers at kDataLoaded, when spell keys can be resolved.

Offline (test/submodtest.ps1, TTS): 9 of 9 shipped modifier words gave the right spell and
modifier; both command phrases scored 0.92 and "the heart is fine" matched nothing; the oath was
heard 7 of 7 chunks and the Tell-Tale Heart opening 31 of 33, with nothing set off while reading.
## 40. 0.9.5: magnitude and duration on the spell copy

In game (0.9.4), "magna magna magna ra fiba" logged magnitude x3.38 and cost x4.10 and hit like
a plain cast: CastSpellImmediate's effectiveness argument changes no damage for these casts. So
`widened()` became `shaped(spell, magnitude, duration, area)`: one copy of the spell with all
three scaled on its Effects' EFIT (magnitude float, duration and area rounded), keyed by the
spell and the three multipliers in steps (0.05 below 3, 0.25 below 10, 1 below 100, 10 above),
5000 copies at most. Whether anything would change is checked before a form is made. The cast
passes effectiveness 1. The duration stretch on TESActiveEffectApplyRemoveEvent is no longer
registered (its code is still in listen.cpp, unused). Each copy logs a `shape:` line with every
effect's numbers before and after, so a shaped cast can be checked from the log.
## 41. 0.9.6: add-ons' own settings pages, Show, and the add-ons rebuilt on them

So that Voice Casting never has to know a particular add-on, two things were appended to the
interface (offsets pinned in apicheck):
- `AddMenuPage` / `RemoveMenuPage` / `MenuOption`: an add-on describes a settings page as rows
  (header, text, toggle, slider, input, menu, color, empty, column) in its hook's "build" call and
  hears "change" and "select". VC_MCM's new static page "Add-ons" (config.json, content []) picks
  an add-on in its first row and draws its rows as state options "VCA_<i>", through the natives
  MenuPages / MenuBuild / MenuColumn / MenuChange. The page is redrawn after every change, so
  "build" is the single source of what it shows. These hooks run on the Papyrus thread with the
  menu open.
- `Show(text, where, seconds)`: a notification, or the HUD's subtitle line through its Flash
  functions (_root.HUDMovieBaseInstance.ShowSubtitle / HideSubtitle), with font markup passed
  through. Unverified in game.

The add-ons (1.1.0) now use only those and the rest of the public API:
- native/submods/common.h: API lookup, form keys, inventory and perks, `learned` (ids in the SKSE
  co-save, one unique id per add-on), the gain watcher (TESContainerChangedEvent into the player),
  and `Access`: learnFrom, needsPerk, autoWhenWorn, autoWhenCarried, autoWithPerk, with its page
  rows (menus of what the player carries, wears and has perks for).
- Metamagic: shows the words used (off, notification, subtitle; nine fonts; colour; size); words
  added, edited and removed on its page; unavailable words are ignored with a notice; automatic
  words apply once each outside the limits.
- Recitations: added on its page from an unused .txt, typed text, or a carried book
  (TESDescription::GetDescription with tags and [..] stripped, saved as a .txt); bound to any
  spell or to the right-hand, left-hand or last voice-cast spell; automatic lending of
  `autoShare` of the full effect. Both rewrite their JSON on every change (comments are lost).## 42. 0.9.7: shaped copies for other mods' scripts

Tiered Spheres' Prayer harms undead through a hidden spell its script casts at each of them, so a
"magna" Prayer cost more and hit the same. `ShapedLike(akCast, akOther)` (Papyrus, VoiceCastingApi)
gives akOther as a copy with the multipliers akCast was shaped with, found by the copy's form id
(`g_shapes` in listen.cpp); `ShapedCopy` takes multipliers directly. The copy cache moved to file
scope behind a lock, since these are asked from Papyrus threads. `Query("has", "ShapedLike")` is
"1" here and "" in older DLLs, so a script can test before calling. Not yet seen in game.

## 43. 0.10.0: feedback from the first Nexus week

**Not listening while paused.** `hearing::should_pause` (listen.cpp, every 50 ms on the tick
thread) closes the microphone while `UI::GameIsPaused()` (menus, the console) or while another
process owns the foreground window (Discord), and opens it again after; cast mode itself is
untouched. Both can be turned back on (MCM Listening; MCM Helper bools pushed with
`VoiceCastingNative.SetOption`). Bind mode's capture opens the microphone itself and isn't affected.

**Shouts and powers.** `refresh_extras` (main thread; after each vocabulary sync, spell learned,
unpause and setting change, skipped when a signature of shouts, unlocked words, powers and
settings is unchanged) lists the player's shouts (base and race shout lists) and powers (added,
base, race; Voice of the Arcane left out). A shout is listed once per strength: its words of
power as `recog::Phrase::dragon` (each word's SAPI pronunciations from its spelling,
`recog::dragon_prons`: Fus as foos, fuss or fahss; ei/ey as in day, Feim = "fame"), optionally its
English words (TNAM) and name (both `Phrase::wait`: ordinary words never fire on a running
guess). Words count only when unlocked (TESWordOfPower flag bit 0). Keys `shout:<key>#n`,
`power:<key>`; `named()` turns a key into the spell to cast, its kind, level and recovery.
`finish_cast`: no magicka or skill for either; a shout is refused while `GetVoiceRecoveryTime()`
> 0 and sets `HighProcessData::voiceRecoveryTime` to the variation's recovery x
ShoutRecoveryMult x the cast's cost multiplier; a greater power is refused when
`IsInCastPowerList` and added with `AddCastPower`. No shout animation. Bound phrases work for
both (MCM, Shouts and Powers page). test/shouttest.ps1 (Windows' voice): 13 of 14; the miss is
"wuld nah kest" heard as the everyday "would not just" (the voice's own reading of "wuld"; "woold
nah kest" works). Two romanised words are respelled for the voice ("yol" alone came out silent).

**Incantation off, per spell** (`api::set_incantation_off`, kept in deregistered.json as
`noIncantation`): `incant::publish` and `code_for` leave the code out, so it isn't listened for,
shown or looked up, while the spell's name and the player's phrases still cast it. Grimoire menu:
"Stop listening for its incantation"; such spells get their own group.

**Metamagic before the cast.** recog already reported `Kind::kHint` (leading modifier words in a
running guess); they now become the `modifiers` event. `Options::modifier_alone` (on while any
`SetModifierHold` is held) lets a phrase be modifier words alone: kept in `g_pending` for the
hold and prepended to the next cast's modifiers (`with_pending`). Metamagic shows both on the
subtitle line by default ("MAGNA ..." while waiting), then the final words at the cast.

**Linked casts.** 0.9.7 gave scripts `ShapedLike` (opt-in; Tiered Spheres' ts_meta uses it). For
scripts that don't, a vfunc hook on ActorMagicCaster::CastSpellImmediate (index 1) shapes, for
two seconds after a shaped voice cast, any spell from the same plugin that the player doesn't know
and that the player's caster casts (Papyrus Spell.Cast). Copies have no file, so a ShapedLike copy
is never shaped twice. MCM "Strengthen the spells a spell casts" (bLinkedCasts). Not yet seen in
game; Spell.Cast going through this vfunc is assumed.

**Add-ons never write their shipped JSON.** In-game changes are serialised into the SKSE co-save
(record EDIT, beside LRND) and restored on load; a save without one, or a new game, uses the
shipped file plus every .json dropped into the add-on's folder (other mods' entries). "Back to the
mod's settings" on each page. `vcsub::Access` gained learnFromPerk (taught for good while a perk
is held), usableWhileCarried / usableWhileWorn / usableWithPerk (usable only while held).

**MCM.** Every option renamed to say what it does; the "Spells" page (shown blank and in lower
case for one player, cause unknown) is now "Spell Casting"; "General" became "Listening"; a
"Check the microphone and recogniser" button shows the engine, microphone, state, phrase count
and last thing heard (`hearing::status`).

## 44. 0.10.1: switching shouts and powers off, and one-word shouts

**Groups.** "Shouts by voice (all of them)" and "Powers by voice (all of them)" now also silence
the player's own bound phrases for shouts and powers (`publish` drops `shout:`/`power:` keys
while the group is off), so off means never by voice.

**One at a time.** Each row of the Shouts and Powers list has "Turn it off (never by voice)" /
"Turn it back on". It is the Grimoire's deregistration under the player's name, by key
(`api::set_player_off`, native `SetVoiceOff`), kept in deregistered.json for all characters.
`ShoutsAndPowers` lines gained a state field: `key|name|kind|on/off|phrases`.

**One-word shouts.** A shout's first word alone ("tiid") fired from the engine's running guess,
and short words are easily forced onto by noise: it was being cast when nothing was said. Now a
one-word shout waits for the finished recognition (`Phrase::wait`), and any shout or power heard
as one word needs the command certainty (default 0.80, the slider renamed "Minimum certainty
for short commands") instead of the cast certainty.

## 45. 0.10.2: stop words from room noise

The stop words (stop, cease, enough, release) are single ordinary words, fired from the engine's
running guess at full confidence, so room sound was heard as "stop". Now they wait for the
finished recognition, need the short-command certainty, and are ignored when no concentration
spell is going (`g_bursting`; with the DLL every channel is its burst). A one-word shout, power
or stop under that certainty is taken for noise: logged only, never shown or sent to Papyrus
(0.10.1 still sent it, and Papyrus judged it by the lower cast certainty, so 0.6-0.8 got through).

## 46. 0.10.3: staggered multi-casts

`count` cast every copy in one loop in the same frame, so "gemini" looked like one cast. Now the
first is cast in `finish_cast` and `repeat_later` casts the rest from a detached thread, one main
thread task every `countInterval` seconds (precast value, default 0.4, 0 to 5; 0 keeps the old
loop). Each repeat is a full `cast_as_player` with the same Terms (charged, XP); it waits while
`UI::GameIsPaused`, and the first failure or the player's death drops the rest. The context's
`spent` covers only the first. The build moved with the workspace: native/build.ps1 defaults to
E:\ClaudeCoding's CommonLib and vcpkg and the build folder %LOCALAPPDATA%\vcast-build-e.

## 47. 0.10.4: accented letters in shout words

A load order where Unrelenting Force's third word came through as "D": the word's name held a
letter `clean` (refresh_extras) turned into a space, leaving a token with no vowel (pron "d").
Offline it still matched "fus ro dah", but showed wrong. `clean` now maps two-byte UTF-8 letters
U+00C0..017F (Latin-1 and Latin Extended-A: accents, macrons) and Windows-1252 bytes 0xC0..0xFF to
plain letters; longer UTF-8 characters and symbols become spaces. native/build.ps1 finds CommonLib
and vcpkg three folders up from itself, so the workspace can change drives.

## 48. 0.11.0: phrases in the Grimoire, binding in menus, the Magelight / Prisma UI page

**Every phrase on show.** The Grimoire lists each bound phrase as a greyed row under its spell
(the column split counts them); the Shouts and Powers list does the same. Spell rows are now text
options: selecting one opens the **editor** (VC_MCM.BuildEditor), drawn in place of the Grimoire's
list, or of the shouts list in that page's right column: incantation (shown spelling), "Its
incantation casts it" (SetIncantationOff), "Voice-cast this spell" (Deregister / Reregister, greyed
while a mod holds it), shouts' "Answers the voice" (SetVoiceOff), each phrase with Remove (one
phrase: VC_Core.RemoveBinding), "Type it" (VC_Core.BindTyped: TidyPhrase, BindProblem, AddBinding),
"Say it" for words or a chant, and a status row.

**Binding with menus open.** RequestBind no longer waits for the menus to close: recog's capture
opens the microphone by itself (listen.cpp `should_pause` only gates listening), so the game stays
paused. CaptureNext times out with WaitMenuMode (Utility.Wait never returns in a menu). Prompts are
notifications outside menus and always VC_Core.BindStatus(key) (the editor's row; SkyUI can't redraw
itself from an event) and PageEvent("vc_bind", "vc_listening|vc_done|key|text") for the page.

**VC_Settings** holds the actions both menus share and returns their messages: SkyUI's ShowMessage
waits for the MCM and would hang when the other page calls it.

**The page** (native/src/page.cpp, page/index.html, VC_Page.psc), optional, beside the MCM.
- Host: Magelight UI API v1 (CreateView of an absolute Data\Magelight\VoiceCasting\index.html path,
  RegisterJSListener, InteropCall, EnterUIMode / ExitUIMode, SetUIModeExitCallback) when
  Magelight.dll answers, else Prisma UI V1 (Data\PrismaUI\views\VoiceCasting, Focus with pause).
  Page.json `host` picks or switches it off; `menuKey` a hotkey. Risa's All In One Menu
  registration (Darkon47.VoiceCasting, fa-microphone) in kPostLoad.
- Pausing (0.12.1): Page.json `pause` = "risa" (default), "on" or "off". "risa" reads
  `pauseWhenOpen` from SKSE\Plugins\RisaAllInOneMenu\Settings\RisaAllInOneMenu_RisaUI.json, then
  ...\Defaults\ (Risa's integration API has no getter), at every opening. Magelight: API v3
  is requested (v1's members first, so it also serves as g_magelight) for EnterUIModeEx(view, pause);
  a host without v3 falls back to EnterUIMode (no pause). Prisma: Focus(view, pause).
- Game -> JS differs by host (0.11.1): Prisma's InteropCall calls window[name](arg); Magelight's
  dispatches to window.magelight.on(name) subscribers and buffers until one subscribes, never
  touching window[name]. 0.11.2: on Magelight the game calls window.vcReceive itself through
  InvokeJS ("window.vcReceive&&window.vcReceive(<JSON string literal>)", ASCII-escaped), which
  does not depend on the channel; Prisma keeps InteropCall. The page reports what it received
  and any script error back ({a:"log"}), and page.cpp logs each request and answer.
- Case (0.11.4): strings from Papyrus pass through the game's case-insensitive BSFixedString pool,
  so a literal like "state" or a split-off "off" can come back as "State" / "Off" (whichever
  spelling was interned first, by any mod). page::event / page::list lowercase the kind, and the
  page lowercases kinds, the state keys, bind phases, shout states and holders before comparing.
- Prefix (0.11.5): every tag the page reads starts "vc_" (kinds vc_state, vc_settings, vc_grimoire,
  vc_shouts, vc_bind, vc_message, vc_opened, vc_train, vc_addons; state keys vc_dll, vc_listening,
  vc_mcm; settings sources vc_global / vc_mod; bind phases vc_listening / vc_done; shout states
  vc_on / vc_off). Only this mod interns those spellings, so the string table keeps them lowercase.
  The page's requests to the game keep their plain names: Papyrus compares them case-blind.
- Voice training (0.11.3, train.cpp): recog::trial reports the next finished phrase once as
  Kind::kTrial, matched against the live grammar as in play (no running guess fires, nothing is
  cast), or a timed-out kTrial after 10 s; SPEI_FALSE_RECOGNITION is a miss. For ordinary words the
  result gets ISpRecoResult2::SetTextFeedback(expected text) with SPAO_RETAIN_AUDIO on while the trial
  runs, so Windows' speech profile adapts. No SetTrainingState (it could change how the engine
  recognises). Items come from hearing::spoken() (the same filters as publish()); a hit is the
  heard key equal to the item's key. The page gets "train" state messages and drives it with
  {a:"train", do:start/next/again/stop}; the MCM uses TrainStart/TrainNext/TrainStatus/TrainResults
  (no auto-advance). Bind mode's confirmation is one trial (BindTrial -> "VoiceCasting_Trial"):
  the first capture is bound at once, the second saying must be heard as that key, 3 tries, then
  the binding is removed.
- Name off (0.11.2): api g_nameOff beside g_incantationOff, saved as "noName" in the player's
  deregistration file; listen.cpp publish() drops a spell's name phrase (g_spellPhrases,
  chanted false) when it is off. Papyrus SetNameOff / IsNameOff; the Grimoire line gains name off
  and the spoken name before the phrases.
- Threads: host callbacks only queue; a thread of our own hands them to SKSE's AddTask (Magelight
  forbids AddTask inside its frame). Everything touching a host runs as a task.
- JS -> game: window.vcAction({a, args}). "close" and "addon" (api::menu_build / menu_change,
  served directly) stay in C++; the rest go to Papyrus as the mod event "VoiceCasting_Page"
  (strArg the action, numArg a request id; VoiceCastingNative.PageArgs gives its fields, kept for
  the last 64 requests). VC_Core.OnPage -> VC_Page.Handle.
- Game -> JS: PageEvent(kind, text), PageList(kind, lines) -> window.vcReceive({kind, text|lines}).
  Settings as "global|<form>|<value>" (VoiceCasting.esp globals 0x803-0x81F) and
  "mod|<id>|<value>" (MCM Helper's settings, via MCM.GetModSetting*); Grimoire and shouts lines
  tab-separated with the phrases last.
- The settings tabs are drawn from the MCM's own config.json, shipped as config.js beside
  index.html (build.ps1), so the two menus can't drift. Writes go through the same globals and
  MCM Helper settings, then the config's action function (VC_Page.Call, VC_Settings).
- The add-on row types gained "info", "button" (menu_change sends "select" for it; a question
  in its extra is asked first, by the MCM and the page alike) and "textarea" (the page shows a
  text box with Save, keeping drafts across redraws; the MCM shows text up to 250 characters as an
  input row, longer text greyed). The page's listener accepts up to 1 MB for these.
- Recitations 1.3.0 uses textarea (when Query("version") is 0.11.0 or later) to write new
  recitations and edit a selected one's text; a shipped or dropped-in text is saved as
  <id>_edited.txt and the recitation (kept per character) points at it. Renaming moves `learned`.

Not yet seen in game: the page on either host, Risa's entry, binding with the menu open.

## 49. 0.12.0: chosen shouts and powers, the prediction overlay

**Chosen.** api `g_chosen` (lowercase shout and power keys, a shout without "#n") and
`g_chosenPowers` / `g_chosenShouts`, saved in deregistered.json as "chosen", "onlyChosenPowers",
"onlyChosenShouts". `api::held_back(key)` is true for a shout or power whose group is "only chosen"
and that isn't chosen; publish(), spoken() and refresh_extras() leave such keys out (bound phrases
included), and refresh_extras' signature mixes held_back and chosen, so a change republishes.
The ShoutsAndPowers line format is unchanged (state stays vc_on / vc_off). Both settings are on a
settings page of Voice Casting's own, "Chosen Shouts and Powers", added at kDataLoaded through
api::add_menu_page (owner "Voice Casting"), so the MCM's Add-ons page and the web page draw it with
no script change. The web page also gets {a:"chosen", key, on} and {a:"chosenonly", group, on},
served in page.cpp, and "vc_chosen" {keys, powers, shouts} on opening and after each change.

**Running guesses.** recog reports every SPEI_HYPOTHESIS as `Kind::kGuess` (text so far, no key;
not while capturing or in a trial, and none after a phrase fired early). listen.cpp hands it to
predict::guess, and every other finished result (not kAfterEarly, kCapture or a recitation chunk)
to predict::heard(text, key).

**predict.cpp.** Predictor.json (enabled, show 0 cast mode / 1 speaking / 2 always, depth 1-8,
branches 2-16, hold, the five kinds, colours, scale, opacity, x, y as fractions), edited on the
"Spell Prediction" settings page (same mechanism). publish() queues one main-thread task that hands
hearing::spoken() and the API's modifier words to predict::set_vocabulary; only a changed list is
sent. update_pause / set_listening give it the state.

**The overlay view.** page.cpp creates a second view at kDataLoaded: Magelight
`CreateView(overlay.html, 0,0,0,0, clickThrough true, startVisible false)`, Prisma
`CreateView("VoiceCasting/overlay.html")`, shown but never focused. It is shown while the setting
is on and hidden while the page is open. Messages go to window.vcOverlay (InvokeJS / InteropCall):
vc_predict_settings, _vocab, _state, _guess, _heard; on its DOM ready predict::resend() sends them
all. page/predict.js (shared with index.html) builds a trie: incantations and bound chants as CV
syllables ("·" marks the second word), everything else as words. The heard text, less leading
modifier words, is walked down it (a word may be several syllables run together); from the node
reached, children by phrases beneath (most first), `branches` wide and `depth` deep, at most 48 rows;
a branch leading to one phrase only is drawn whole. After a slip the rest is shown red with the
expected branches. A trailing guess with no result resets after 3.5 s.

**Placing.** The page's button (or {a:"predict"}) sends "vc_place" {s, items, mods}: index.html hides
its frame and shows a draggable copy of the tree; Done sends {a:"predict", do:"placed", x, y}. From the
MCM, page::place_overlay waits on a thread until the game is unpaused, then opens the page.

**0.12.2: recitations and modifier words.** Predictor.json gains `recitations`, `metamagic` (both on)
and colours `recite` (A8E6A1), `meta` (C9A0FF). api::recitation_views() gives each recitation not
paused {id, chunks, heard}; predict::recitations(), on listen's quarter-second tick, sends
"vc_predict_recite" {recs} when that changed (and in resend and vc_place). In predict.js, walk()
returns the modifier words before (`lead`) and, after a node that ends a phrase, after (`tail`) the
phrase, drawn in the meta colour instead of dropped or marked red; the modifier list is offered as a
"✦" row at the start and as "+ …" after a finished phrase. Recitations: when the heard words are no
clean phrase and match a recitation's words from the start of one of its lines (running on into the
next), that line is drawn instead of the tree (said words in the heard colour, the rest and the next
two unread lines in the recite colour); otherwise a list under the tree gives each started
recitation's count and next unread line ("ready" when all read), and when idle, the first line of
the others.

Not built or seen in game yet.

## 50. 0.13.0: spell runes, broken words, mishaps

**runes.cpp.** Runes.json (enabled, script 0 plain / 1 dragon / 2 mage / 3 custom font, ghosts,
colours, scale, opacity, height, fx/fy for first person, hold; damage, measure 0 health lost /
1 per hit / 2 both, hitDamage, multiplier, base, perSkill, skill 0 best / 1 average / 2 none,
target 0 newest / 1 oldest / 2 random / 3 split / 4 every / 5 shared pool, carry, leftovers;
weights {id: w}, drain %, backlash %, tied s, notify), edited on the "Spell Runes" settings page
(api::add_menu_page, mishap weights as "w:<id>"). page::runes_wanted keeps the overlay view shown
while it is on, as predict does.

**A phrase.** listen.cpp hands every kGuess to runes::guess: plain words, one rune each (hp =
toughness = base + perSkill x skill; a word the recogniser changes keeps its wounds). A kFinal or
kEarly result calls runes::finish(text, early); after kEarly the guesses until kAfterEarly are the
same phrase. A phrase with no result for 4 s ends with nothing settled. A 33 ms thread queues
tick(): the skill, the player's health drop while a phrase is open (measure 0/2), and the head node
("NPC Head [Head]") + height projected by WorldRootCamera()->WorldPtToScreenPt3 for vc_rune_pos (none
in first person or behind the camera: the overlay uses fx/fy). A TESHitEvent sink on the player adds
hitDamage per hit (measure 1/2). hurt() applies the target mode; carry passes what is left after a
break to the next pick.

**Ending.** finish() matches the result's words to the runes greedily in order (the runes also hold
modifier words, which the result's text leaves out), word for word when the counts match but the
greedy match fails ("car ee la" -> "ka ri la"). It returns the result's words with a broken flag each,
plus the broken runes it did not use ("lost", modifier words). listen.cpp: modifiers with a broken
word are dropped; recitation chunks containing a broken word are dropped (split by each chunk's word
count); a spell phrase with any broken word of its own goes to broken_phrase() on the main thread.
There, a leftover that is exactly a phrase the player can cast (hearing::spoken(), a squashed chant,
or table::key_for for a known spell) is cast as that phrase through the heard hooks; else
runes::mishap(intended spell, ...).

**Mishaps.** Built in: fizzle, drain (drain % of the cost from magicka), backlash (backlash % of the
cost as health, never below 1), stagger (staggerMagnitude 0.5 + staggerStart), wild (a random known
non-concentration spell of the intended one's school, CastSpellImmediate with no target), misdirect
(aimed/touch/target-actor spells cast at the player; others fizzle), tonguetied (cast_now refuses for
`tied` s). Picked by weight; the "mishap" event's hooks may set "mishap" or "cancel". A registered
C++ mishap's hook gets a frozen copy of the values; a Papyrus one (null hook) gets
"VoiceCasting_Mishap" "id|key|left|broken", numArg cost, sender the spell. IVoiceCasting grows
RegisterMishap / UnregisterMishap at the end (kVersion stays 2; VC_API_HAS).

**The overlay.** overlay.html's #runes layer: vc_rune_settings, vc_rune_words {words [{t,h,b}],
broke}, vc_rune_end, vc_rune_pos, vc_rune_mishap. Words are kept in place (a hit shakes its rune and
shows a bar; a break throws six clipped shards and leaves the word struck through). Ghosts:
VCPredict.reading for a recitation's line, else a walk of a tree built with every kind on, shown
only when one path remains (syllable nodes, marked y, are joined into words). Smoothed to the
projected point. page/runes.js draws the scripts: dragon = 3 of 12 claw wedges on a 3x4 grid (the
220 combinations, letter i takes (37i + 11) mod 220, so all differ); mage = a stem with five marks
from the letter's number in bits; custom = @font-face fonts/custom.*, plain until it loads.
