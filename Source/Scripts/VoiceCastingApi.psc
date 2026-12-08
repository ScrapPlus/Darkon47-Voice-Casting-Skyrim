Scriptname VoiceCastingApi Hidden
{Voice Casting's API for other mods' scripts (VoiceCasting.dll 0.9.3 and later). Compile against
this file; call the functions directly (VoiceCastingApi.IsRegistered(akSpell)). Check first that
SKSE.GetPluginVersion("VoiceCasting") >= 0x00090300 and VoiceCastingApi.GetApiVersion() >= 2.

STABILITY. Functions here are only ever added, never changed. A cast's details are read and set
by NAME (GetCastFloat(id, "magnitude")), so new details are new names. Event strings only ever
gain fields at the end; prefer the named getters to splitting them.

Two ways to shape a cast from Papyrus:
  - Standing settings made ahead of time, with no delay to casts: SwapSpell, SetCostMultiplier,
    RegisterModifier's and RegisterRecitation's multipliers, Deregister, SetIncantation.
  - Holding casts (HoldCasts): each cast pauses, you get "VoiceCasting_PreCast" with its id,
    change anything by name (SetCastFloat / SetCastForm / ...) and call ReleaseCast. It costs the
    time your script takes, so hold only while you need to.
SKSE plugins get the same through live hooks with no delay (VoiceCastingAPI.h).

EVENTS (RegisterForModEvent; the spell is the event's sender: akSender as Spell)

  "VoiceCasting_PreCast"       only while someone holds casts: a cast is waiting for you
      strArg  the heard spell's key
      numArg  the cast's id (as Int), for Get/SetCast... and ReleaseCast
      sender  the spell heard

  "VoiceCasting_Command"       one of your RegisterCommand phrases was said
      strArg  the command's id        numArg  the recogniser's confidence, 0.0 to 1.0

  "VoiceCasting_Listening"     the microphone opened (numArg 1.0) or closed (0.0): cast mode

  "VoiceCasting_PostCast"      after every voice cast, whether it went off or not
      strArg  "failure|key|incantation|heard|modifiers"   failure "" on success, else why
              ("not enough magicka", "not voice-cast", a hook's reason, ...); heard is what
              was said for the spell; modifiers the ids of the modifier words heard, "a,b"
      numArg  the magicka spent (a concentration burst: its first second)
      sender  the spell cast (after any swap)

  "VoiceCasting_Recitation"    as the player reads a recitation aloud
      strArg  "id|chunks read|chunks in all"
      numArg  the fraction read, 0.0 to 1.0
      sender  the recitation's spell, or None when it is for any spell

  "VoiceCasting_RecitationQuiet"   once a recitation has gone afQuietSeconds with nothing read
      strArg  "id|chunks read|chunks in all|forgotten"   forgotten 1 when abForgetWhenQuiet
              cleared it, else 0
      numArg  the fraction read when it went quiet
      sender  as above

  "VoiceCasting_Registration"  when a spell's place in voice casting changes during play:
      strArg  "what|key|incantation"   what is "registered", "deregistered" or "changed"
              (an incantation set or cleared); incantation "" when it has none
      sender  the spell
      Not sent for the table built at every game start (every spell at once); read
      GetIncantation when you need one.

  "VoiceCasting_Mishap"        0.13.0: one of your RegisterMishap mishaps was chosen (see there)
      strArg  "id|key|left|broken|magicka|difficulty|severity|wordsBroken|wordsTotal|modifiers|skill"
              (0.14.0 added the fields after broken)
      numArg  the spell's magicka cost    sender  the spell

KEYS are "Plugin.esp|0x012FCD": the spell's defining plugin, then its local form id.

INCANTATIONS are written lowercase with spaces between words, as the player says them:
"ka dibi". Each syllable is a consonant then a vowel. The first is the spell's root: its
consonant names the school (k destruction, l restoration, z conjuration, d alteration,
r illusion), its vowel the tier (a novice/apprentice, i adept, u expert/master).}

; this API's version: 2 for VoiceCasting.dll 0.9.3, the first published one
Int Function GetApiVersion() Global Native

; Read-only questions by name, answered as text: "version" ("0.9.3"), "events", "rules" (asArgument
; a spell key, or ""), "modifiers", "commands", "recitations". Unknown questions answer "".
String Function Query(String asWhat, String asArgument = "") Global Native

; cast mode is on with the built-in recogniser listening
Bool Function IsListening() Global Native

; Text on the player's screen (0.9.6). asWhere: "notification" (the corner messages) or "subtitle"
; (the subtitle line, for afSeconds). The text may carry the game's markup for a colour, a size or
; one of its scripts: "<font color='#FFAA33' size='26' face='$DragonFont'>MAGNA</font>". Faces:
; $EverywhereFont $EverywhereBoldFont $DragonFont $DaedricFont $FalmerFont $DwemerFont
; $MageScriptFont $HandwrittenFont $SkyrimBooks.
Bool Function Show(String asText, String asWhere = "notification", Float afSeconds = 3.0) Global Native

; ---- holding casts: Papyrus's pre-cast ------------------------------------------------------

; While any owner holds casts, every voice cast waits after the SKSE hooks: you get
; "VoiceCasting_PreCast" with its id, and it goes ahead when someone calls ReleaseCast(id) or
; after the hold time (1 second unless SetCastHoldSeconds changed it; 0.1 to 30).
Bool Function HoldCasts(String asOwner, Bool abHold) Global Native
Function SetCastHoldSeconds(Float afSeconds) Global Native
Bool Function ReleaseCast(Int aiCast) Global Native

; A cast's values by name. aiCast is the id from "VoiceCasting_PreCast" (values can be set until it
; is released) or 0 for the last finished cast (read only). A wrong name reads as 0, "" or None;
; a Set returns false for a wrong or read-only name.
;   Settable while held:
;     "spell" (Form)         the spell to cast: any castable spell
;     "target" (Form)        an object reference to aim at; None: the crosshair's, as usual
;     "magnitude" "duration" "cost" "experience" (Float)   multipliers, no upper limit
;     "area" "range" (Float)   multipliers on area of effect and projectile range (experimental:
;                            area casts a widened copy that still counts as the original spell)
;     "costOverride" (Float) the magicka to charge whatever the spell costs; -1: none
;     "count" (Int)          cast it this many times, each charged (100 at most), one after another
;     "countInterval" (Float)   seconds between those casts (default 0.4; 0: all at once)
;     "burstSeconds" (Float) a concentration spell's burst length
;     "cancel" (Int 1) with "reason" (String)   don't cast; the player sees "<spell>: <reason>"
;     "handled" (Int 1)      you did the casting yourself: nothing is cast or charged, counts as a success
;     "keepRecitations" (Int 1)   don't spend the recitation charges on this cast
;     "x.<anything>"         your own values: later hooks and the finished cast carry them
;   Read only: "requested" (Form, the spell heard), "key", "requestedKey", "heard", "incantation",
;     "modifiers" ("a,b"), "recitations" ("id=0.850,..."), "baseCost" (Float), "source" (Int: 0
;     the recogniser, 1 a script)
;   On a finished cast also: "success" (Int), "failure" (String), "magickaSpent" (Float),
;     "concentration" (Int), "latencyMs" (Float)
Float Function GetCastFloat(Int aiCast, String asName) Global Native
Bool Function SetCastFloat(Int aiCast, String asName, Float afValue) Global Native
Int Function GetCastInt(Int aiCast, String asName) Global Native
Bool Function SetCastInt(Int aiCast, String asName, Int aiValue) Global Native
String Function GetCastString(Int aiCast, String asName) Global Native
Bool Function SetCastString(Int aiCast, String asName, String asValue) Global Native
Form Function GetCastForm(Int aiCast, String asName) Global Native
Bool Function SetCastForm(Int aiCast, String asName, Form akValue) Global Native

; ---- registration --------------------------------------------------------------------------

; Takes a spell out of voice casting entirely: no incantation on its card or in the Grimoire,
; not listened for, not matched by name or incantation, not cast by voice. Its incantation stays
; reserved, so no other spell is given one like it, and comes back on Reregister.
; asOwner is your mod's name: each owner holds its own deregistration, and the spell is voice-cast
; again only when no owner holds it. A mod's deregistration lasts until the game is closed, so
; deregister again on each load (OnPlayerLoadGame). The player's own, from the Grimoire (owner
; "player"), are kept outside saves.
Bool Function Deregister(Spell akSpell, String asOwner) Global Native

; releases asOwner's deregistration; false if asOwner held none
Bool Function Reregister(Spell akSpell, String asOwner) Global Native

Bool Function IsRegistered(Spell akSpell) Global Native

; the spell's incantation, "ka dibi"; "" when it has none or is deregistered
String Function GetIncantation(Spell akSpell) Global Native

; The alphabet, and the spell's place in it, as "name=value" pairs separated by ";":
;   roots=klzdr;consonants=bdfklrsz;vowels=aiu;mode=3;min=3;max=8
;   and for a spell: ;school=destruction;tier=novice;element=fire;technique=none;root=ka;meaning=kafa
; mode is the MCM's Incantation length (0-2 fixed with that many tag syllables, 3 by cast time);
; meaning is the root plus the spell's tag syllables. akSpell None gives the alphabet only.
String Function GetIncantationRules(Spell akSpell) Global Native

; ---- metamagic for spells your scripts cast (added after 0.9.6) --------------------------------
; A voice cast made stronger, longer or wider casts a copy of its spell with those numbers changed.
; A script effect of that spell that casts a second spell (at each target, from a placed object,
; later on a timer) can pass the same change on:
;   Spell cast = PO3_SKSEFunctions.GetActiveEffectSpell(self) as Spell   ; the spell this effect came from
;   Spell shot = VoiceCastingApi.ShapedLike(cast, MyShot)
; ShapedLike gives akOther with the multipliers akCast was cast with, or akOther itself when akCast
; was a plain cast. The copy lasts until the game is closed and is not in saves: ask again each time,
; and never store it across a load. Test first with Query("has", "ShapedLike") == "1" (an older
; DLL answers ""), after checking SKSE.GetPluginVersion("VoiceCasting") > 0.
Spell Function ShapedLike(Spell akCast, Spell akOther) Global Native
; a copy of akSpell with these multipliers (1.0: unchanged); akSpell itself when none changes anything
Spell Function ShapedCopy(Spell akSpell, Float afMagnitude = 1.0, Float afDuration = 1.0, Float afArea = 1.0) Global Native

; Gives a spell your incantation instead of its own, until the game is closed (set it again on
; each load). It must start with the spell's root, use only the alphabet's syllables, have 3 to 8
; of them and not sound like any other spell's (z counts as s). Returns "" when it was set, else
; why not. "" as asIncantation gives the spell its own back. The spell must have an incantation
; already (every spell taught by a spell tome does).
String Function SetIncantation(Spell akSpell, String asIncantation) Global Native

; ---- modifier words ------------------------------------------------------------------------

; Modifier words are spoken in the same breath before or after any incantation or spell name, as
; many as the player likes: "magna ka zuka", "ka zuka longa magna". Each is heard as itself and
; changes the cast (none of the multipliers has an upper limit):
;   afMagnitude  the cast's effectiveness, as dual casting uses it: scales each effect's
;                magnitude, or its duration for effects marked "power affects duration"
;   afDuration   scales each effect's duration as it lands (not for concentration spells, whose
;                effects last as long as the burst)
;   afCost       scales the magicka cost
; Several modifiers multiply. Area and range can't change per cast: ship a wider or
; longer-reaching version of a spell in your plugin and SwapSpell to it, or use an SKSE plugin's
; pre-cast hook to choose a version by the modifiers heard.
; asWords: any number of ordinary words, none of them an incantation syllable (two letters, one of
; b d f k l r s z then a i u: those belong to spells) or a stop word, and not another modifier's.
; For a passage too long to say in one breath, use a recitation instead.
; A voice cast fires the moment its last syllable is recognised, so words said after the
; incantation would come too late: say modifiers before it, or hold SetWaitForPhraseEnd while
; yours may come after it.
; Returns "" when registered, else why not. Registering asId again replaces it. Lasts until the
; game is closed: register on each load. For a limit (in combat, per fight), unregister it when
; the limit is reached and register it again later, or count casts in VoiceCasting_PostCast.
String Function RegisterModifier(String asId, String asWords, Float afMagnitude = 1.0, Float afDuration = 1.0, Float afCost = 1.0) Global Native
Bool Function UnregisterModifier(String asId) Global Native

; Casts wait for the short pause after a phrase (about a quarter second) while any owner holds
; this, so words after an incantation are heard; abWait false releases yours.
Bool Function SetWaitForPhraseEnd(String asOwner, Bool abWait) Global Native

; A command is a phrase of its own, not tied to any spell: when the player says it in cast mode you
; get "VoiceCasting_Command" with asId. For anything: resuming a recitation, switching a stance,
; toggling your mod. Words as for a modifier. Returns "" when registered, else why not. Lasts
; until the game is closed: register on each load.
String Function RegisterCommand(String asId, String asWords) Global Native
Bool Function UnregisterCommand(String asId) Global Native

; ---- recitations ---------------------------------------------------------------------------

; A recitation is a passage of any length (a poem, an oath, a whole short story) the player reads
; aloud while in cast mode, at their own pace, pausing where they like. The text is split into
; short chunks at its punctuation; each chunk heard counts once, in any order.
;
; An unfinished reading is yours to handle: nothing happens to it unless you ask. Your tools:
;   - "VoiceCasting_Recitation" as each part is read, and "VoiceCasting_RecitationQuiet" once
;     afQuietSeconds pass with nothing read (0: never). Fade it, scold the player, cause a mishap.
;   - abForgetWhenQuiet: forget the reading at that moment, without your script doing anything.
;   - PauseRecitation / ResumeRecitation: paused, it isn't listened for and keeps its progress
;     (resume on a word of yours: a modifier, a spell's cast, anything).
;   - abChargeCasts: the next voice cast of akSpell (None: any spell) carries the fraction read
;     and is empowered by it: at the full text afMagnitude / afDuration / afCost (no upper
;     limit), for part of it that much of the way from 1 (half read at afMagnitude 5.0: 3.0). The
;     charge is spent when that cast goes off. False: casts leave it alone, and you read
;     GetRecitationProgress yourself (VoiceCastingApi.Cast your empowered spell, for one).
;   - ResetRecitation, GetRecitationProgress, GetRecitationIdleSeconds, at any time.
; While a recitation is being read (a part heard in the last 8 seconds), casts wait for the
; phrase's end, so a spell's name at the start of a sentence isn't cast mid-reading.
; Registering asId again replaces it and clears its progress. Lasts until the game is closed:
; register on each load. Returns "" when registered, else why not.
String Function RegisterRecitation(String asId, String asText, Spell akSpell = None, Float afQuietSeconds = 30.0, Bool abForgetWhenQuiet = false, Bool abChargeCasts = true, Float afMagnitude = 1.0, Float afDuration = 1.0, Float afCost = 1.0) Global Native

; The same, with the text read from a file (a path from the game folder, such as
; "Data/SKSE/Plugins/MyMod/TellTaleHeart.txt"): for passages longer than a Papyrus string holds.
String Function RegisterRecitationFile(String asId, String asPath, Spell akSpell = None, Float afQuietSeconds = 30.0, Bool abForgetWhenQuiet = false, Bool abChargeCasts = true, Float afMagnitude = 1.0, Float afDuration = 1.0, Float afCost = 1.0) Global Native

Bool Function UnregisterRecitation(String asId) Global Native
; forgets what was read of it
Bool Function ResetRecitation(String asId) Global Native
; 0.0 to 1.0 read so far, -1.0 when no such recitation
Float Function GetRecitationProgress(String asId) Global Native
; as if that much of it (0.0 to 1.0) had been read: restore a saved reading, grant or take some
Bool Function SetRecitationProgress(String asId, Float afFraction) Global Native
; seconds since a part of it was heard; -1.0 when nothing of it is read
Float Function GetRecitationIdleSeconds(String asId) Global Native
; paused: not listened for, its progress kept as it is; resumed: listened for again
Bool Function PauseRecitation(String asId) Global Native
Bool Function ResumeRecitation(String asId) Global Native

; ---- casting -------------------------------------------------------------------------------

; When the player voice-casts akFrom, akTo is cast instead (a castable spell, not a power or
; ability). None as akTo ends the swap. Lasts until the game is closed.
Bool Function SwapSpell(Spell akFrom, Spell akTo) Global Native

; Scales the magicka a voice cast of akSpell costs (on top of the MCM's Magicka cost), or the skill
; experience it gives. 1.0 ends it. Apply to the spell that is cast, after any swap.
Bool Function SetCostMultiplier(Spell akSpell, Float afMultiplier) Global Native
Bool Function SetExperienceMultiplier(Spell akSpell, Float afMultiplier) Global Native

; A voice cast of akSpell by the player, as if it had been said: costs, XP, every hook, the
; VoiceCasting_PostCast event. asSaid is what to report as heard ("" = the spell's name).
; False when akSpell is None or has no plugin; the cast's own result comes as the event.
Bool Function Cast(Spell akSpell, String asSaid = "") Global Native

; ends a running concentration burst; false when none is running
Bool Function StopBurst() Global Native

; ---- 0.10.0 ----
; Modifier words said by themselves ("magna", a pause, then the spell) are kept for afSeconds and go
; with the next voice cast in that time. The event "VoiceCasting_Modifiers" (strArg the words' ids
; "a,b", numArg 1 when they were kept for the next cast, 0 while a phrase is still being said) lets a
; script show them before the cast. 0 gives your hold up. Test with Query("has", "SetModifierHold").
Bool Function SetModifierHold(String asOwner, Float afSeconds) Global Native

; ---- 0.13.0: spell-rune mishaps ----
; With Spell Runes' damage on, a cast whose broken words leave nothing castable goes wrong in a way
; chosen by weight (fizzle 40, drain 20, backlash 15, stagger 10, wild 10, tonguetied 10, misdirect 5).
; RegisterMishap adds one of your own to that list: asName shows on the Spell Runes page (where the
; player can change its weight; afWeight, 0 to 100, is its default) and over the runes when it happens.
; When yours is chosen you get the event "VoiceCasting_Mishap" and do whatever it is yourself:
;     strArg  "id|key|left|broken"   your mishap's id, the spell's key, the words that were left
;             ("" when none) and the words that broke
;     numArg  the spell's magicka cost
;     sender  the spell that was being cast (None when it was not known)
; asId: no spaces or | , = : (it is lowercased). Registering the same id again changes it. Returns "" when
; added, else why not. Lasts until the game is closed, so register on each load. Test with
; Query("has", "RegisterMishap").
String Function RegisterMishap(String asId, String asName, Float afWeight) Global Native
Bool Function UnregisterMishap(String asId) Global Native

; ---- 0.14.0: how bad a mishap is, and blocked casting ----
; Every failed cast is measured before its mishap is picked, and the event's strArg carries it after
; the 0.13.0 fields: "id|key|left|broken|magicka|difficulty|severity|wordsBroken|wordsTotal|modifiers|skill"
;     magicka      what went into it: the cost, times the meant modifiers' cost multipliers
;     difficulty   the spell's skill level (0 novice .. 100 master), plus 15 for each modifier word
;                  (and what metamagic adds)
;     severity     0 to 2, from all of the above and how far the spell was beyond your skill:
;                  under 0.35 minor, 0.35 to 0.75 moderate, 0.75 and over severe
;     wordsBroken, wordsTotal   of the whole phrase;  modifiers  "wide,long", the ones meant
; GetMishapFloat/GetMishapString read the same values (and key, left, broken, heard, cost, mishap) of
; the last mishap, so a script needn't split strArg. Test with Query("has", "GetMishapFloat").
Float Function GetMishapFloat(String asName) Global Native
String Function GetMishapString(String asName) Global Native

; Your mishap is only picked when the severity is within afMin..afMax (0 to 2; 0, 2 is any, the
; default). Can be called before RegisterMishap. Test with Query("has", "SetMishapSeverity").
Bool Function SetMishapSeverity(String asId, Float afMin, Float afMax) Global Native

; While any owner blocks casting, the voice casts nothing (spells, shouts and powers) and the player
; is told asReason ("" a plain line). Cast() from a script still works. abBlock False lifts your block;
; blocks last until the game is closed. Test with Query("has", "BlockCasting").
Bool Function BlockCasting(String asOwner, Bool abBlock, String asReason = "") Global Native

; ---- 0.15.0 ----
; What the Spell Runes page says of your mishap (its weight slider's help); "" puts the default back.
; Can be called before RegisterMishap. Test with Query("has", "SetMishapDescription").
Bool Function SetMishapDescription(String asId, String asText) Global Native

; Your MCM Helper settings on Voice Casting's Add-ons page as well: asModName is your config.json's
; modName (Data/MCM/Config/<asModName>/config.json); every MCM page becomes an Add-ons page
; ("asTitle: page" when there are several). Call it on every load. A change made there goes to MCM
; Helper (MCM.SetModSetting*), then comes to you as the mod event "VoiceCasting_McmChange" with
; strArg "<asModName>|<setting id>". Test with Query("has", "AddMcmHelperPage").
Bool Function AddMcmHelperPage(String asOwner, String asTitle, String asModName) Global Native
