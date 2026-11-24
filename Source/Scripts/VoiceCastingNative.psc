Scriptname VoiceCastingNative Hidden
{Functions VoiceCasting.dll gives to scripts. Check SKSE.GetPluginVersion("VoiceCasting") > 0 before
calling any of them: without the DLL they are unbound.}

; the DLL's version, e.g. "0.4.0.0"
String Function GetVersion() Global Native

; (re)reads the incantation table the description line shows; the path is relative to the game
; folder, e.g. "Data/SKSE/Plugins/StorageUtilData/VoiceCasting/incantations_v3_t3.json"
Bool Function LoadTable(String asPath) Global Native

; incantations the DLL currently holds
Int Function TableSize() Global Native

; "Incantation: Ka Dibi" under each spell's description in the magic menu
Function SetDescriptionLine(Bool abEnabled) Global Native
Bool Function IsDescriptionHooked() Global Native

; The built-in recogniser (Windows speech recognition): the phrases it listens for, per known spell
; its key ("Plugin.esp|0xLOCAL"), incantation and name; "" leaves that one out. The stop words are
; always in. What it hears arrives as the mod event "VoiceCasting_Heard", strArg "key|heard text",
; numArg the recogniser's confidence (0..1).
Function SetVocabulary(String[] asKeys, String[] asCodes, String[] asNames) Global Native

; opens (true) or releases (false) the microphone
Function SetListening(Bool abListening) Global Native

; when the built-in recogniser casts: 0 once the phrase is finished (after a short silence), 1 as soon
; as the whole phrase is heard (the default), 2 as soon as the syllables so far fit only one spell.
; Recognitions below afMinConfidence are reported as unsure instead (finished phrases only).
; afTolerance: MCM "Match tolerance", 0 (exact only) to 2, 1 the default; negative = default
Function SetRecognizerOptions(Int aiFire, Float afMinConfidence, Float afTolerance) Global Native

; Casts a known spell (by its "Plugin.esp|0xLOCAL" key) as the player on the next frame; asText is
; what was said, for the messages. Concentration spells channel in the DLL for VC_ChannelSeconds.
; The result arrives as the mod event "VoiceCasting_Cast", strArg "reason|key|text" (reason "" = cast);
; a channel's end as "VoiceCasting_ChannelEnded", strArg why.
Function CastKey(String asKey, String asText) Global Native
Function StopChannel() Global Native
Bool Function IsChanneling() Global Native

; the player's spells (their own, base and race spells) as one number that changes whenever any of
; them does, even when one is swapped for another
Int Function SpellSignature() Global Native

; Bind mode. The phrases bound to spells, as parallel lists of spell keys and phrases; they are
; listened for alongside the spells' own phrases.
Function SetBindings(String[] asKeys, String[] asPhrases) Global Native

; 1 = the next thing said is captured as ordinary words (Windows dictation), 2 = as a chant of
; syllables, 0 = stop. It arrives once as the mod event "VoiceCasting_Captured", strArg
; "words|by winter's teeth" or "chant|zu ra ki ba", numArg the recogniser's confidence.
Function CapturePhrase(Int aiMode) Global Native

; The incantation table (0.8.0), kept by the DLL in one file per plugin under
; Data/SKSE/Plugins/VoiceCasting/Incantations/mode<N>/, outside any save. BuildTable reads the files
; and gives codes to spells with none (spell tomes' and the player's); abReset first drops the codes
; this machine added (shipped ones stay). Returns how many codes the table has.
Int Function BuildTable(Int aiMode, Bool abReset) Global Native

; a spell's incantation ("Ka Dibi"), given now if it has none; "" for a spell with no school
String Function CodeOf(Spell akSpell) Global Native

; codes, files, syllable counts, for the MCM
String Function TableStatus() Global Native

; how incantations are written for the player: 0 plain ("Ka Dibi"), 1 IPA ("/ka di.bi/" with IPA letters)
Function SetSpelling(Int aiSpelling) Global Native
; a plain code in the current spelling (matching always uses the plain one)
String Function ShownCode(String asCode) Global Native

; MCM "Command certainty": the confidence a mod's command phrase needs to count (0 = the default 0.8)
Function SetCommandConfidence(Float afConfidence) Global Native

; The MCM's Add-ons page: settings pages other plugins registered through the API (AddMenuPage).
; MenuBuild asks page aiPage's plugin for its options and returns how many; MenuColumn gives one
; field of each ("type", "label", "value", "extra", "help"); MenuChange tells the plugin the player
; changed or clicked option aiOption and returns a message to show ("" for none).
String[] Function MenuPages() Global Native
Int Function MenuBuild(Int aiPage) Global Native
String[] Function MenuColumn(String asField) Global Native
String Function MenuChange(Int aiPage, Int aiOption, String asValue) Global Native

; bumps whenever a spell is deregistered or registered again, or an incantation changes (0.9.0)
Int Function RegistrationEpoch() Global Native
; who took a spell out of voice casting ("player", a mod's name), comma separated; "" = registered
String Function DeregisteredBy(Spell akSpell) Global Native
; bind mode: "key|name" of the spell whose incantation asPhrase sounds like (any spell in the table,
; z counted as s), or "" when none does; name "" when that spell's plugin isn't loaded
String Function IncantationClash(String asPhrase) Global Native

; ---- 0.10.0 ----
; the MCM's settings that live in MCM Helper's file (MCM\Settings\VoiceCasting.ini), by name:
; listenPaused, listenUnfocused, shouts, dragonWords, englishWords, shoutNames, shoutCooldown,
; powers, powerCooldown, linkedCasts (0 off, 1 on)
Function SetOption(String asName, Float afValue) Global Native
; the recogniser's engine, microphone, whether it is listening, and what it last heard
String Function RecognizerStatus() Global Native
; the player's shouts and powers, one per entry: "key|name|kind|state|phrases" (kind "shout", "power"
; or "lesser power"; state "on", or "off" when switched off with SetVoiceOff; phrases "" when it isn't
; listened for). The key binds phrases like a spell's.
String[] Function ShoutsAndPowers() Global Native
; one shout or power not listened for at all, its bound phrases included (all characters; undo with False)
Bool Function SetVoiceOff(String asKey, Bool abOff) Global Native
; a spell keeps its name and the player's own phrases, but its generated incantation is not listened
; for, shown or looked up (all characters; undo with False)
Bool Function SetIncantationOff(Spell akSpell, Bool abOff) Global Native
Bool Function IsIncantationOff(Spell akSpell) Global Native
; 0.11.1: a spell not cast by saying its name (its incantation and the player's phrases still cast it)
Bool Function SetNameOff(Spell akSpell, Bool abOff) Global Native
Bool Function IsNameOff(Spell akSpell) Global Native

; 0.11.3, voice training (native/src/train.h). asMode "all", "words", "incantations" or "missed";
; aiReps tries of each (1 to 3); abAdapt tells Windows what was said, so it adapts to the voice.
; Returns why it can't start, "" when it started. The MCM steps through it: TrainNext after each try.
String Function TrainStart(String asMode, Int aiReps, Bool abAdapt) Global Native
Function TrainNext() Global Native
Function TrainAgain() Global Native
Function TrainStop() Global Native
Bool Function IsTraining() Global Native
; what to say now, or what was heard; "" when no run yet
String Function TrainStatus() Global Native
; one line per item of the last run: "label\tkind\ttext\ttries\thits\theard\theard as"
String[] Function TrainResults() Global Native
; bind mode's check: the next phrase said, matched against every phrase, comes back as the mod event
; "VoiceCasting_Trial", strArg "key|heard text" ("|" when nothing was said), numArg the confidence
Function BindTrial(String asFeedback) Global Native

; ---- 0.11.0: the Magelight / Prisma UI page (VC_Page) ----
; to the page: one message (kinds "message", "bind", "state") or one list ("settings", "grimoire", "shouts")
Function PageEvent(String asKind, String asText) Global Native
Function PageList(String asKind, String[] asLines) Global Native
; the fields of the page's request aiRequest (the "VoiceCasting_Page" mod event's numArg)
String[] Function PageArgs(Int aiRequest) Global Native
; open or close the page; nothing happens without Magelight UI or Prisma UI
Function OpenPage() Global Native
Function ClosePage() Global Native
Bool Function IsPageOpen() Global Native
