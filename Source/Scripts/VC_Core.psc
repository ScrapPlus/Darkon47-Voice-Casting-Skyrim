Scriptname VC_Core extends Quest
{Voice Casting's state: cast mode, the known-spell candidate cache, and the one entry point the
input side calls with every speech-to-text line:

    VC_Core.Hear(String asText)

SkyrimNet's speech arrives through OnSkyrimNetSpeech below, the DLL's built-in recogniser through
OnNativeHeard; other recognisers call Hear.

Console helpers (cgf "VC_Core.<name>" ...): Hear "text", Toggle, Grimoire, Rebuild, Rebind.
Settings are the VC_* globals in VoiceCasting.esp (set VC_Hotkey to 47, etc.).}

Bool Property CastMode = false Auto Hidden

Float lastHeard = 0.0
Int boundKey = 0
Int dataVersion = 0

; known, voice-castable spells and their match forms; rebuilt when the spell list changes
Form[] knownSpells
String[] knownNames
String[] knownIncSyl
String[] knownCodes
String[] knownKeys
String[] knownLabels  ; "Name - incantation", for messages
String[] knownTitles  ; the spell's name, for the MCM Grimoire
Int knownCount = 0
Bool rereading = false
Bool rereadAgain = false
Int knownSignature = -1
Int vocabSignature = -2

; Legacy (0.7.3): what VC_Core used to call the list above. A save keeps its running threads, and
; one from 0.7.1 or older still runs its old RefreshCandidates against these names: 0.7.1's
; once-a-second rereads left ~100 such threads in saves, which emptied the list and held up the
; table build. The new code never reads these. candSignature is kept equal to what the old code
; computes (DecoyOldRereads), so each old thread finds "nothing changed" and returns at once.
Form[] candSpells
String[] candNames
String[] candIncSyl
String[] candCodes
String[] candKeys
String[] candLabels
String[] candTitles
Int candCount = 0
Int candSignature = -1
Bool refreshing = false
Bool refreshAgain = false
Float lastNativeHeard = -100.0

; =============================================================================
; global entry points
; =============================================================================

VC_Core Function Get() Global
    Return Game.GetFormFromFile(0x800, "VoiceCasting.esp") as VC_Core
EndFunction

; every speech-to-text line goes here; ignored unless cast mode is on
Function Hear(String asText) Global
    VC_Core core = Get()
    If core
        core.OnPlayerUtterance(asText)
    EndIf
EndFunction

Function Toggle() Global
    VC_Core core = Get()
    If core
        core.ToggleCastMode()
    EndIf
EndFunction

; regenerate every incantation for the current length mode (VC_TagSlots); every generated phrase may
; change, so it is a deliberate console command until the MCM can ask first
Function Rebuild() Global
    VC_Core core = Get()
    If core
        (core.GetAlias(0) as VC_PlayerAlias).RequestBuild(true)
    EndIf
EndFunction

; re-read the hotkey after `set VC_Hotkey to <DX scan code>`
Function Rebind() Global
    VC_Core core = Get()
    If core
        core.Maintenance()
    EndIf
EndFunction

; console / Dragonborn Speaks Naturally: cast a known spell by its "Plugin.esp|0xLOCAL" key
Function CastKey(String asKey) Global
    VC_Core core = Get()
    If core
        core.OnVoiceKey(asKey)
    EndIf
EndFunction

; console / DSN: end a voice-cast concentration spell
Function StopChannel() Global
    VC_Core core = Get()
    If core
        (core.GetAlias(1) as VC_ChannelAlias).StopChannel()
    EndIf
EndFunction

; Writes a [ConsoleCommands] block for Dragonborn Speaks Naturally: one phrase per known spell's
; incantation (respelled so Windows' recogniser reads it: "kah doh bee"), plus the stop words.
; Paste it into DragonbornSpeaksNaturally.ini and restart DSN. Returns the file it wrote.
String Function ExportDSN() Global
    VC_Core core = Get()
    If !core
        Return ""
    EndIf
    Return core.WriteDSN()
EndFunction

; known spells and their incantations, also shown on the MCM Grimoire page
Function Grimoire() Global
    VC_Core core = Get()
    If core
        core.ShowGrimoire()
    EndIf
EndFunction

; =============================================================================
; setup
; =============================================================================

Event OnInit()
    Maintenance()
EndEvent

Function Maintenance()
    ; 0.3.0: saves from 0.2.x hold the old fixed 5-syllable setting; move them to the cast-time
    ; lengths once (their old table stays on disk if they switch back)
    If dataVersion < 3
        (Game.GetFormFromFile(0x80C, "VoiceCasting.esp") as GlobalVariable).SetValue(3.0)
        dataVersion = 3
    EndIf
    Actor player = Game.GetPlayer()
    Spell power = Game.GetFormFromFile(0x802, "VoiceCasting.esp") as Spell
    If power && !player.HasSpell(power)
        player.AddSpell(power, false)
    EndIf
    If boundKey > 0
        UnregisterForKey(boundKey)
    EndIf
    boundKey = VC_Cast.GetFloat(0x803, 0.0) as Int
    If boundKey > 0
        RegisterForKey(boundKey)
    EndIf
    ; mod event registrations don't survive a save load; Maintenance runs on every load
    RegisterForModEvent("SkyrimNet_SpeechStarted", "OnSkyrimNetSpeech")
    RegisterForModEvent("VoiceCasting_Heard", "OnNativeHeard")
    RegisterForModEvent("VoiceCasting_Cast", "OnNativeCast")
    RegisterForModEvent("VoiceCasting_SpellsChanged", "OnSpellsChanged")
    RegisterForModEvent("VoiceCasting_RefreshCandidates", "OnRefreshCandidates")
    RegisterForModEvent("VoiceCasting_ChannelEnded", "OnNativeChannelEnded")
    RegisterForModEvent("VoiceCasting_Captured", "OnCaptured")
    RegisterForModEvent("VoiceCasting_Trial", "OnTrial")
    RegisterForModEvent("VoiceCasting_BindStart", "OnBindStart")
    RegisterForModEvent("VoiceCasting_Registration", "OnRegistrationChanged")
    RegisterForModEvent("VoiceCasting_Page", "OnPage")
    If SKSE.GetPluginVersion("VoiceCasting") > 0
        MigrateBindings()
        SyncBindings()
    EndIf
    knownSignature = -1
    rereading = false
    rereadAgain = false
    DecoyOldRereads()
    vocabSignature = -2
    SyncNative()
    ; the DLL starts with the microphone closed; a save made in cast mode reopens it
    SyncListening()
    If AlwaysOn() && !CastMode
        EnterCastMode()
    EndIf
EndFunction

; VoiceCasting.dll (optional): hand it the current table for the spell description line
Function SyncNative() Global
    If SKSE.GetPluginVersion("VoiceCasting") <= 0
        Return
    EndIf
    VoiceCastingNative.SetDescriptionLine(VC_Cast.GetFloat(0x811, 1.0) != 0.0)
    ; spelling lives in MCM Helper's settings file (MCM\Settings\VoiceCasting.ini), not the save
    VoiceCastingNative.SetSpelling(MCM.GetModSettingInt("VoiceCasting", "iSpelling:Incantations"))
    VoiceCastingNative.SetCommandConfidence(MCM.GetModSettingFloat("VoiceCasting", "fCommandCertainty:Recognizer"))
    PushOptions()
    ; the DLL builds its own table (startup, VC_Incant.BuildAll); nothing to load from Papyrus
EndFunction

; 0.10.0: the settings kept in MCM Helper's file (MCM\Settings\VoiceCasting.ini) that the DLL reads
Function PushOptions() Global
    If SKSE.GetPluginVersion("VoiceCasting") <= 0
        Return
    EndIf
    PushOption("listenPaused", "bListenPaused:Listening")
    PushOption("listenUnfocused", "bListenUnfocused:Listening")
    PushOption("linkedCasts", "bLinkedCasts:Casting")
    PushOption("shouts", "bShouts:Shouts")
    PushOption("dragonWords", "bDragonWords:Shouts")
    PushOption("englishWords", "bEnglishWords:Shouts")
    PushOption("shoutNames", "bShoutNames:Shouts")
    PushOption("shoutCooldown", "bShoutCooldown:Shouts")
    PushOption("powers", "bPowers:Powers")
    PushOption("powerCooldown", "bPowerCooldown:Powers")
EndFunction

Function PushOption(String asName, String asSetting) Global
    VoiceCastingNative.SetOption(asName, MCM.GetModSettingBool("VoiceCasting", asSetting) as Float)
EndFunction

Event OnKeyDown(Int aiKeyCode)
    If aiKeyCode == boundKey && !Utility.IsInMenuMode()
        ToggleCastMode()
    EndIf
EndEvent

; =============================================================================
; input: SkyrimNet speech (Phase 0, route A)
; =============================================================================

; SkyrimNet sends this the moment a player line is spoken, voiced or typed, with the player as
; sender and strArg {"isNarration":false,"speakerFormId":20,"text":"Sunfire.",...}. The player's
; private thoughts come through with sender None, so the sender check drops them.
Event OnSkyrimNetSpeech(String asEventName, String asStrArg, Float afNumArg, Form akSender)
    If akSender != Game.GetPlayer()
        Return
    EndIf
    If BuiltInInput() && (SpeechInput() == 1 || Utility.GetCurrentRealTime() - lastNativeHeard < 8.0)
        ; built-in only, or both and the built-in one just answered (whisper's copy of the same words
        ; arrives seconds later)
        Return
    EndIf
    If !CastMode && !(GetAlias(1) as VC_ChannelAlias).IsChanneling()
        Return
    EndIf
    String text = SpeechText(asStrArg)
    If text != ""
        OnPlayerUtterance(text)
    EndIf
EndEvent

; the "text" field of SkyrimNet's speech JSON; "" for narration
String Function SpeechText(String asJson)
    If SKSE.GetPluginVersion("JContainers64") > 0
        Int obj = JValue.objectFromPrototype(asJson)
        If obj
            If JMap.getInt(obj, "isNarration") != 0
                Return ""
            EndIf
            Return JMap.getStr(obj, "text")
        EndIf
    EndIf
    ; without JContainers: plain search (an escaped quote inside the line ends it early)
    If StringUtil.Find(asJson, "\"isNarration\":true") >= 0
        Return ""
    EndIf
    Int start = StringUtil.Find(asJson, "\"text\":\"")
    If start < 0
        Return ""
    EndIf
    start += 8
    Int stop = StringUtil.Find(asJson, "\"", start)
    If stop < start
        Return ""
    EndIf
    Return StringUtil.Substring(asJson, start, stop - start)
EndFunction

; =============================================================================
; input: the built-in recogniser (VoiceCasting.dll, Windows speech recognition)
; =============================================================================

; VC_SpeechInput: 0 SkyrimNet only, 1 built-in only, 2 both. Without the DLL it is SkyrimNet only.
Int Function SpeechInput()
    Return VC_Cast.GetFloat(0x812, 1.0) as Int
EndFunction

Bool Function BuiltInInput()
    Return SpeechInput() != 0 && SKSE.GetPluginVersion("VoiceCasting") > 0
EndFunction

; microphone open exactly while cast mode is on (and the built-in recogniser is chosen)
Function SyncListening()
    If SKSE.GetPluginVersion("VoiceCasting") <= 0
        SendModEvent("VoiceCasting_RefreshCandidates")  ; keeps the Grimoire page's list current
        Return
    EndIf
    Bool listening = CastMode && BuiltInInput()
    If listening
        ; match tolerance lives in MCM Helper's settings file (MCM\Settings\VoiceCasting.ini)
        VoiceCastingNative.SetRecognizerOptions(VC_Cast.GetFloat(0x815, 1.0) as Int, VC_Cast.GetFloat(0x813, 0.6), MCM.GetModSettingFloat("VoiceCasting", "fTolerance:Recognizer"))
        SyncVocabulary()
    Else
        SendModEvent("VoiceCasting_RefreshCandidates")  ; keeps the Grimoire page's list current
    EndIf
    VoiceCastingNative.SetListening(listening)
EndFunction

; hands the DLL the known spells' phrases, when they changed since last time
Function SyncVocabulary()
    RefreshCandidates()
    Bool useNames = VC_Cast.GetFloat(0x80A, 1.0) != 0.0
    Bool useIncant = VC_Cast.GetFloat(0x80B, 1.0) != 0.0
    Int signature = knownSignature * 4 + (useNames as Int) * 2 + (useIncant as Int)
    If signature == vocabSignature
        Return
    EndIf
    String[] codes = PapyrusUtil.StringArray(knownCount)
    String[] names = PapyrusUtil.StringArray(knownCount)
    String[] keys = PapyrusUtil.StringArray(knownCount)
    Int i = 0
    While i < knownCount
        keys[i] = knownKeys[i]
        If useIncant
            codes[i] = knownCodes[i]
        EndIf
        If useNames
            names[i] = (knownSpells[i] as Spell).GetName()
        EndIf
        i += 1
    EndWhile
    VoiceCastingNative.SetVocabulary(keys, codes, names)
    vocabSignature = signature
EndFunction

; strArg "key|heard text" (a spell key holds a | itself: "Skyrim.esm|0x012FCD"), numArg the
; recogniser's confidence
Event OnNativeHeard(String asEventName, String asStrArg, Float afNumArg, Form akSender)
    Int cut = StringUtil.Find(asStrArg, "|0x")
    If cut < 0
        cut = StringUtil.Find(asStrArg, "|")
    Else
        cut = StringUtil.Find(asStrArg, "|", cut + 1)
    EndIf
    String spellKey = StringUtil.Substring(asStrArg, 0, cut)
    String heard = StringUtil.Substring(asStrArg, cut + 1)
    If afNumArg < VC_Cast.GetFloat(0x813, 0.6)
        If CastMode
            Notify("The words fail (heard \"" + heard + "\", unsure)")
        EndIf
        Return
    EndIf
    lastNativeHeard = Utility.GetCurrentRealTime()
    If spellKey == "stop"
        (GetAlias(1) as VC_ChannelAlias).StopChannel()
        Return
    EndIf
    OnVoiceKey(spellKey)
EndEvent

; The DLL cast a spell itself (fire-and-forget spells, the fast path): strArg "reason|key|heard
; text", reason "" when it was cast, numArg ms from hearing to cast. Only the messages are left.
Event OnNativeCast(String asEventName, String asStrArg, Float afNumArg, Form akSender)
    Int bar = StringUtil.Find(asStrArg, "|")
    String reason = StringUtil.Substring(asStrArg, 0, bar)
    String rest = StringUtil.Substring(asStrArg, bar + 1)
    Int cut = StringUtil.Find(rest, "|", StringUtil.Find(rest, "|0x") + 1)
    String spellKey = StringUtil.Substring(rest, 0, cut)
    String heard = StringUtil.Substring(rest, cut + 1)
    lastNativeHeard = Utility.GetCurrentRealTime()
    lastHeard = lastNativeHeard
    If StringUtil.Find(spellKey, "shout:") == 0 || StringUtil.Find(spellKey, "power:") == 0
        Return ; shouts and powers: the DLL shows its own messages
    EndIf
    Int idx = FindKey(spellKey)
    If idx < 0
        Return
    EndIf
    If reason != ""
        Notify((knownSpells[idx] as Spell).GetName() + ": " + reason)
        Return
    EndIf
    AfterCast(idx, heard)
EndEvent

; the DLL's concentration channel stopped (time, stop word, magicka, cast mode ended)
Event OnNativeChannelEnded(String asEventName, String asStrArg, Float afNumArg, Form akSender)
    If VC_Cast.GetFloat(0x805, 0.0) != 0.0 && !AlwaysOn() && CastMode
        ExitCastMode()
    EndIf
EndEvent

; 0.11.0: a request from the Magelight / Prisma UI page (VC_Page)
Event OnPage(String asEventName, String asStrArg, Float afNumArg, Form akSender)
    VC_Page.Handle(asStrArg, afNumArg as Int)
EndEvent

; read the spell list on a thread nothing waits on (the MCM's Grimoire page asks for this)
Event OnRefreshCandidates(String asEventName, String asStrArg, Float afNumArg, Form akSender)
    RefreshCandidates()
EndEvent

; a spell was deregistered or registered again, or its incantation changed (the Grimoire or another
; mod, through the API): reread the list, and hand the recogniser the new phrases while listening
Event OnRegistrationChanged(String asEventName, String asStrArg, Float afNumArg, Form akSender)
    RefreshCandidates()
    If CastMode && BuiltInInput()
        SyncVocabulary()
    EndIf
EndEvent

; the player learned a spell (the DLL passes on the game's SpellsLearned event): reread the list,
; which also hands the recogniser the new phrases when it is listening
Event OnSpellsChanged(String asEventName, String asStrArg, Float afNumArg, Form akSender)
    RefreshCandidates()
EndEvent

; the MCM's "Update my spells": reread even if nothing seems to have changed (spells some mods add
; without the "spell learned" message); returns how many spells answer the voice
Int Function UpdateSpells()
    knownSignature = -1
    RefreshCandidates()
    If CastMode && BuiltInInput()
        vocabSignature = -2
        SyncVocabulary()
    EndIf
    Return knownCount
EndFunction

; =============================================================================
; cast mode
; =============================================================================

; VC_AlwaysOn: cast mode is on from every load; the power and hotkey still pause it until the next
Bool Function AlwaysOn()
    Return VC_Cast.GetFloat(0x814, 1.0) != 0.0
EndFunction
Float Function IdleTimeout()
    Return VC_Cast.GetFloat(0x804, 30.0)
EndFunction

Function ToggleCastMode()
    If CastMode
        ExitCastMode()
    Else
        EnterCastMode()
    EndIf
EndFunction

Function EnterCastMode()
    CastMode = true
    lastHeard = Utility.GetCurrentRealTime()
    RefreshCandidates()
    Notify("You ready the words of power (" + knownCount + " spells answer)")
    SyncListening()
    If IdleTimeout() > 0.0 && !AlwaysOn()
        RegisterForSingleUpdate(IdleTimeout())
    EndIf
EndFunction

Function ExitCastMode()
    If !CastMode
        Return
    EndIf
    CastMode = false
    UnregisterForUpdate()
    SyncListening()
    (GetAlias(1) as VC_ChannelAlias).StopChannel()
    If AlwaysOn()
        Notify("The words of power fade (until you call them again or load)")
    Else
        Notify("The words of power fade")
    EndIf
EndFunction

Event OnUpdate()
    If !CastMode || AlwaysOn()
        Return
    EndIf
    Float timeout = IdleTimeout()
    If timeout <= 0.0
        Return
    EndIf
    Float idleFor = Utility.GetCurrentRealTime() - lastHeard
    If idleFor >= timeout - 0.05
        ExitCastMode()
    Else
        RegisterForSingleUpdate(timeout - idleFor)
    EndIf
EndEvent

; =============================================================================
; hearing
; =============================================================================

Bool Function IsStopWord(String asText)
    String[] words = StringUtil.Split(asText, " ")
    Int i = 0
    While i < words.Length
        String w = VC_Matcher.NameLetters(words[i], false)
        If w == "stop" || w == "cease" || w == "enough" || w == "release"
            Return true
        EndIf
        i += 1
    EndWhile
    Return false
EndFunction

Function OnPlayerUtterance(String asText)
    VC_ChannelAlias channel = GetAlias(1) as VC_ChannelAlias
    If channel.IsChanneling() && IsStopWord(asText)
        channel.StopChannel()
        Return
    EndIf
    If !CastMode || Utility.IsInMenuMode()
        Return
    EndIf
    lastHeard = Utility.GetCurrentRealTime()

    RefreshCandidates()
    If knownCount == 0
        Notify("No spell you know answers to the voice")
        Return
    EndIf

    Bool useNames = VC_Cast.GetFloat(0x80A, 1.0) != 0.0
    Bool useIncant = VC_Cast.GetFloat(0x80B, 1.0) != 0.0
    String[] parts = StringUtil.Split(VC_Matcher.BestMatch(asText, knownNames, knownIncSyl, knownCount, useNames, useIncant), "|")
    Int idx = parts[0] as Int
    If idx < 0
        String msg = "The words fail (heard \"" + asText + "\")"
        Int guess = parts[1] as Int
        If guess >= 0
            msg += " - " + Describe(guess) + "?"
        EndIf
        Notify(msg)
        Return
    EndIf

    If VC_Cast.GetFloat(0x80E, 0.0) != 0.0
        Notify("[dry run] " + Describe(idx) + " (" + parts[1] + ", off by " + parts[2] + ")")
        Return
    EndIf
    CastCandidate(idx, asText)
EndFunction

; A recogniser that already knows which spell was said (Dragonborn Speaks Naturally phrases, a
; native recogniser) names it by its "Plugin.esp|0xLOCAL" key instead of passing text.
Function OnVoiceKey(String asKey)
    If !CastMode || Utility.IsInMenuMode()
        Return
    EndIf
    lastHeard = Utility.GetCurrentRealTime()
    Int idx = FindKey(asKey)
    If idx < 0
        Notify("That spell is not one you know")
        Return
    EndIf
    If VC_Cast.GetFloat(0x80E, 0.0) != 0.0
        Notify("[dry run] " + Describe(idx) + " (by key)")
        Return
    EndIf
    String spoken = knownCodes[idx]
    If spoken == ""
        spoken = (knownSpells[idx] as Spell).GetName()
    EndIf
    CastCandidate(idx, spoken)
EndFunction

; the candidate index for a "Plugin.esp|0xLOCAL" key, or -1. Uses the list as it is (a key comes
; from that list, so it is almost always there) and rereads it only on a miss.
Int Function FindKey(String asKey)
    Int idx = knownKeys.Find(asKey)
    If idx < 0 || idx >= knownCount
        RefreshCandidates()
        idx = knownKeys.Find(asKey)
    EndIf
    If idx >= knownCount || !knownSpells[idx]
        Return -1
    EndIf
    Return idx
EndFunction

Function CastCandidate(Int idx, String asSpoken)
    VC_ChannelAlias channel = GetAlias(1) as VC_ChannelAlias
    Spell sp = knownSpells[idx] as Spell
    If !sp
        Return
    EndIf
    String fail
    If VC_ChannelAlias.HasNative()
        ; every cast goes through the DLL (0.9.0), so other mods' hooks see each one; OnNativeCast
        ; reports the result
        VoiceCastingNative.CastKey(knownKeys[idx], asSpoken)
        Return
    ElseIf VC_Cast.IsConcentration(sp)
        fail = channel.StartChannel(sp)
    Else
        fail = VC_Cast.CastAsPlayer(sp)
    EndIf
    If fail != ""
        Notify(sp.GetName() + ": " + fail)
        Return
    EndIf

    AfterCast(idx, asSpoken)
EndFunction

; messages and cast-mode upkeep after a successful cast (Papyrus or the DLL's fast path)
Function AfterCast(Int idx, String asSpoken)
    Notify(Describe(idx))
    Narrate(knownSpells[idx] as Spell, asSpoken)
    If AlwaysOn()
        Return
    EndIf
    If VC_Cast.GetFloat(0x805, 0.0) != 0.0 && !(GetAlias(1) as VC_ChannelAlias).IsChanneling()
        ; a channel ends cast mode itself when it stops (VC_ChannelAlias.StopChannel)
        ExitCastMode()
    ElseIf IdleTimeout() > 0.0
        RegisterForSingleUpdate(IdleTimeout())
    EndIf
EndFunction

; NPCs hear the chant as dialogue anyway; this tells them the magic happened too
Function Narrate(Spell akSpell, String asText)
    If VC_Cast.GetFloat(0x80F, 1.0) == 0.0
        Return
    EndIf
    Actor player = Game.GetPlayer()
    Actor target = Game.GetCurrentCrosshairRef() as Actor
    SkyrimNetApi.RegisterShortLivedEvent("vc_voice_cast", "spell_cast", player.GetDisplayName() + " intones \"" + asText + "\" and casts " + akSpell.GetName() + " without lifting a hand.", "", 20000, player, target)
EndFunction

Function Notify(String asText)
    If VC_Cast.GetFloat(0x80D, 1.0) != 0.0
        Debug.Notification(asText)
    EndIf
EndFunction

String Function Describe(Int aiIndex)
    Return knownLabels[aiIndex]
EndFunction

; =============================================================================
; candidates
; =============================================================================

; Slow (a dozen engine calls per spell), so it only rereads when the spell list changed, and it
; fills new arrays that replace the old ones in one step: the build thread, the recogniser's sync
; and the MCM can all ask at once, and each of them sees either the old list or the new one.
; Only one reread runs at a time. A request while one runs does not wait (0.7.1 queued them, and a
; mod toggling abilities every second piled up dozens of threads that starved Papyrus): it asks the
; running one for one more pass and uses the list as it is.
Function RefreshCandidates()
    If rereading
        rereadAgain = true
        Return
    EndIf
    rereading = true
    Bool changed = false
    Bool again = true
    While again
        rereadAgain = false
        If ReadCandidates()
            changed = true
        EndIf
        again = rereadAgain
    EndWhile
    rereading = false
    DecoyOldRereads()
    If changed && CastMode && BuiltInInput()
        SyncVocabulary() ; hands the recogniser the new list (its own reread finds nothing new)
    EndIf
EndFunction

; Lets threads restored from older saves finish at once (see the legacy variables at the top):
; 0.7.1's RefreshCandidates waits while `refreshing`, then returns early when its signature,
; SpellSignature() * 2 + IsBuilt, equals candSignature.
Function DecoyOldRereads()
    Int sig = 0
    If VC_ChannelAlias.HasNative()
        sig = VoiceCastingNative.SpellSignature() * 2 + (VC_Incant.IsBuilt() as Int)
    EndIf
    If sig == -1
        sig = 0
    EndIf
    candSignature = sig
    refreshing = false
    refreshAgain = false
EndFunction

; true when the list was reread (it had changed)
Bool Function ReadCandidates()
    Actor player = Game.GetPlayer()
    Race playerRace = player.GetRace()
    ActorBase base = player.GetActorBase()
    Int own = player.GetSpellCount()
    Int fromRace = playerRace.GetSpellCount()
    Int fromBase = base.GetSpellCount()
    Int signature
    If VC_ChannelAlias.HasNative()
        ; by the spells themselves: an upgraded spell swapped for its old one keeps the count
        signature = VoiceCastingNative.SpellSignature() * 2 + (VC_Incant.IsBuilt() as Int)
        ; and which spells are deregistered, and their incantations (the API, 0.9.0)
        signature += VoiceCastingNative.RegistrationEpoch() * 7919
    Else
        signature = own * 1000000 + fromRace * 10000 + fromBase * 10 + (VC_Incant.IsBuilt() as Int)
    EndIf
    If signature == -1
        signature = 0  ; -1 means "not read yet"
    EndIf
    If signature == knownSignature
        Return false
    EndIf

    Int total = own + fromRace + fromBase
    Form[] spells = PapyrusUtil.FormArray(total)
    String[] names = PapyrusUtil.StringArray(total)
    String[] incSyl = PapyrusUtil.StringArray(total)
    String[] codes = PapyrusUtil.StringArray(total)
    String[] keys = PapyrusUtil.StringArray(total)
    String[] labels = PapyrusUtil.StringArray(total)
    String[] titles = PapyrusUtil.StringArray(total)
    Int count = 0
    Int i = 0
    While i < own
        count = AddCandidate(player.GetNthSpell(i), count, spells, names, incSyl, codes, keys, labels, titles)
        i += 1
    EndWhile
    i = 0
    While i < fromRace
        count = AddCandidate(playerRace.GetNthSpell(i), count, spells, names, incSyl, codes, keys, labels, titles)
        i += 1
    EndWhile
    i = 0
    While i < fromBase
        count = AddCandidate(base.GetNthSpell(i), count, spells, names, incSyl, codes, keys, labels, titles)
        i += 1
    EndWhile

    knownSpells = spells
    knownNames = names
    knownIncSyl = incSyl
    knownCodes = codes
    knownKeys = keys
    knownLabels = labels
    knownTitles = titles
    knownCount = count
    knownSignature = signature
    Return true
EndFunction

Int Function AddCandidate(Spell akSpell, Int aiCount, Form[] spells, String[] names, String[] incSyl, String[] codes, String[] keys, String[] labels, String[] titles)
    If !VC_Cast.IsVoiceCastable(akSpell) || spells.Find(akSpell) >= 0
        Return aiCount
    EndIf
    String name = akSpell.GetName()
    String code = VC_Incant.GetOrAssign(akSpell) ; "" for a deregistered spell (the DLL hides it)
    spells[aiCount] = akSpell
    names[aiCount] = VC_Matcher.NameLetters(name, false)
    If VC_Incant.HasDll() && !VoiceCastingApi.IsRegistered(akSpell)
        ; kept in the list for the Grimoire's "Not voice-cast" rows, but nothing matches it
        names[aiCount] = ""
        code = ""
    EndIf
    codes[aiCount] = code
    keys[aiCount] = VC_Incant.SpellKey(akSpell)
    incSyl[aiCount] = ""
    If code != ""
        incSyl[aiCount] = VC_Matcher.Syllabify(code)
    EndIf
    If name == ""
        name = "(unnamed spell)"
    EndIf
    titles[aiCount] = name
    If code != ""
        labels[aiCount] = name + " - " + code
    Else
        labels[aiCount] = name
    EndIf
    Return aiCount + 1
EndFunction

Function ShowGrimoire()
    RefreshCandidates()
    If knownCount == 0
        Debug.MessageBox("You know no voice-castable spells.")
        Return
    EndIf
    Int page = 0
    While page * 15 < knownCount
        String text = "Grimoire (" + (page * 15 + 1) + "-"
        Int last = page * 15 + 15
        If last > knownCount
            last = knownCount
        EndIf
        text += last + " of " + knownCount + ")\n"
        Int i = page * 15
        While i < last
            text += "\n" + Describe(i)
            i += 1
        EndWhile
        Debug.MessageBox(text)
        page += 1
    EndWhile
EndFunction

; "Name - incantation" per known spell, for the MCM Grimoire dropdown
; Never makes the menu wait: returns the list as last read (empty before the first read) and
; rereads it in the background, so a changed list shows the next time the page opens.
String[] Function GrimoireLines()
    SendModEvent("VoiceCasting_RefreshCandidates")
    If knownCount <= 0
        Return PapyrusUtil.StringArray(0)
    EndIf
    Return PapyrusUtil.SliceStringArray(knownLabels, 0, knownCount - 1)
EndFunction

; true once the spell list has been read since this save loaded
Bool Function CandidatesRead()
    Return knownSignature != -1
EndFunction

String Function WriteDSN()
    RefreshCandidates()
    String path = "Data/SKSE/Plugins/VoiceCasting/DSN_ConsoleCommands.ini"
    String text = "; Voice Casting phrases for Dragonborn Speaks Naturally (" + knownCount + " known spells).\n"
    text += "; Paste these lines under [ConsoleCommands] in DragonbornSpeaksNaturally.ini, then restart DSN.\n"
    text += "; Spells still only cast while cast mode is on. Export again after learning new spells.\n"
    text += "[ConsoleCommands]\n"
    text += "voice of the arcane=cgf \"VC_Core.Toggle\"\n"
    text += "cease=cgf \"VC_Core.StopChannel\"\n"
    Int i = 0
    While i < knownCount
        If knownCodes[i] != ""
            text += VC_Matcher.Respell(knownCodes[i]) + "=cgf \"VC_Core.CastKey\" \"" + knownKeys[i] + "\"\n"
        EndIf
        i += 1
    EndWhile
    MiscUtil.WriteToFile(path, text, false, false)
    Return path
EndFunction

; =============================================================================
; bind mode: the player's own phrases (DESIGN.md sections 8 and 25)
; =============================================================================
; Stored outside the save in BindFile() as parallel string lists "keys" / "phrases", at most
; three phrases per spell. A phrase is kept as the built-in recogniser heard it in the
; player's voice, which is what it hears again when they cast, and both takes of the confirmation
; are kept when they differ slightly.

String bindKey = ""        ; the spell being bound, "" when no binding is under way
String bindSpellName = ""
Int bindMode = 0           ; 1 words, 2 chant (VoiceCastingNative.CapturePhrase)
String bindFirst = ""      ; the first take, waiting for the confirmation
Int bindTry = 0            ; counts captures, so a stale timeout can tell it is stale
String bindStatus = ""     ; 0.11.0: how the last binding went, for the menus (notifications don't show in them)
String bindStatusKey = ""  ; the spell bindStatus is about
Int bindChecks = 0         ; 0.11.3: tries of the check so far (OnTrial)

; 0.11.0: binding starts at once, menus open or not (the game paused): the recogniser's capture opens
; the microphone by itself. Out of menus the prompts are notifications, as before; in a menu they are
; BindStatus(), which the MCM shows on the spell's page and the Magelight/Prisma page gets as it changes.
Function RequestBind(String asKey, String asName, Int aiMode)
    bindKey = asKey
    bindSpellName = asName
    bindMode = aiMode
    bindFirst = ""
    String what = "words"
    If bindMode == 2
        what = "chant"
    EndIf
    bindStatusKey = asKey
    SendModEvent("VoiceCasting_BindStart", "Say the " + what + " that will cast " + asName)
EndFunction

Event OnBindStart(String asEventName, String asStrArg, Float afNumArg, Form akSender)
    If bindKey == ""
        Return
    EndIf
    CaptureNext(asStrArg)
EndEvent

; one capture, given up after 15 seconds of silence (real seconds, in menus too)
Function CaptureNext(String asPrompt)
    bindTry += 1
    Int myTry = bindTry
    BindSay(asPrompt, false)
    VoiceCastingNative.CapturePhrase(bindMode)
    Int waited = 0
    While waited < 30 && bindKey != "" && bindTry == myTry
        Utility.WaitMenuMode(0.5)
        waited += 1
    EndWhile
    If bindKey != "" && bindTry == myTry
        VoiceCastingNative.CapturePhrase(0)
        bindKey = ""
        BindSay("Nothing was heard: binding cancelled.", true)
    EndIf
EndFunction

; strArg "chant|zu ra ki ba" or "words|by winter's teeth"
Event OnCaptured(String asEventName, String asStrArg, Float afNumArg, Form akSender)
    If bindKey == ""
        Return
    EndIf
    String heard = StringUtil.Substring(asStrArg, StringUtil.Find(asStrArg, "|") + 1)
    String problem = BindProblem(heard)
    If problem != ""
        EndBind("Heard \"" + heard + "\": " + problem + ". Binding cancelled.")
        Return
    EndIf
    If bindFirst != ""
        Return ; already checking
    EndIf
    ; 0.11.3: the second saying is no second dictation (two takes of free speech rarely agree); the
    ; phrase goes on the list now and the second saying is matched against the whole list, as when
    ; casting. Heard as this spell: kept. Otherwise up to three tries, then it comes off again.
    bindFirst = heard
    bindChecks = 0
    AddBinding(bindKey, heard)
    SyncBindings()
    String feedback = ""
    If bindMode == 1
        feedback = heard ; ordinary words: Windows adapts to them (a chant's syllables it can't spell)
    EndIf
    CheckNext("Heard \"" + heard + "\". Say it again to check it casts " + bindSpellName + ".", feedback)
EndEvent

; one check of a new phrase, given up after 12 seconds (the DLL ends it after 10)
Function CheckNext(String asPrompt, String asFeedback)
    bindTry += 1
    Int myTry = bindTry
    BindSay(asPrompt, false)
    VoiceCastingNative.BindTrial(asFeedback)
    Int waited = 0
    While waited < 24 && bindKey != "" && bindTry == myTry
        Utility.WaitMenuMode(0.5)
        waited += 1
    EndWhile
    If bindKey != "" && bindTry == myTry
        FailBind("Nothing was heard")
    EndIf
EndFunction

; strArg "key|heard text" ("|" when nothing was said), numArg the confidence
Event OnTrial(String asEventName, String asStrArg, Float afNumArg, Form akSender)
    If bindKey == "" || bindFirst == ""
        Return
    EndIf
    String heardKey = ""
    String heard = ""
    Int cut = StringUtil.Find(asStrArg, "|0x")
    If cut >= 0
        cut = StringUtil.Find(asStrArg, "|", cut + 1)
    Else
        cut = StringUtil.Find(asStrArg, "|")
    EndIf
    If cut >= 0
        heardKey = StringUtil.Substring(asStrArg, 0, cut)
        heard = StringUtil.Substring(asStrArg, cut + 1)
    EndIf
    If heardKey != "" && heardKey == bindKey
        EndBind("\"" + bindFirst + "\" now casts " + bindSpellName + ". The recogniser heard it right.")
        Return
    EndIf
    String what = "Nothing was heard"
    If heard != "" && heardKey != ""
        what = "Heard \"" + heard + "\", which casts something else"
    ElseIf heard != ""
        what = "Heard \"" + heard + "\", which casts nothing"
    EndIf
    FailBind(what)
EndEvent

; a check that missed: again, or after three the phrase comes off
Function FailBind(String asWhat)
    bindChecks += 1
    If bindChecks < 3
        String feedback = ""
        If bindMode == 1
            feedback = bindFirst
        EndIf
        Int left = 3 - bindChecks
        String tries = left + " tries left"
        If left == 1
            tries = "last try"
        EndIf
        CheckNext(asWhat + ". Say \"" + bindFirst + "\" again (" + tries + ").", feedback)
        Return
    EndIf
    RemoveBinding(bindKey, bindFirst)
    EndBind(asWhat + ". The recogniser didn't hear \"" + bindFirst + "\" as " + bindSpellName + " in three tries, so it wasn't kept. Try other words, or type them on the spell's page.")
EndFunction

Function EndBind(String asMessage)
    bindTry += 1 ; the pending timeout is stale now
    bindKey = ""
    bindFirst = ""
    VoiceCastingNative.CapturePhrase(0)
    VoiceCastingNative.TrainStop() ; ends a check still listening
    BindSay(asMessage, true)
EndFunction

; a prompt or result: a notification outside menus, and always the status the menus show
Function BindSay(String asText, Bool abDone)
    bindStatus = asText
    If !Utility.IsInMenuMode()
        Debug.Notification(asText)
    EndIf
    If SKSE.GetPluginVersion("VoiceCasting") > 0
        String phase = "vc_listening"
        If abDone
            phase = "vc_done"
        EndIf
        VoiceCastingNative.PageEvent("vc_bind", phase + "|" + bindStatusKey + "|" + asText)
    EndIf
EndFunction

; the last binding's prompt or result for asKey ("" when the last one was for another spell)
String Function BindStatus(String asKey)
    If asKey != bindStatusKey
        Return ""
    EndIf
    Return bindStatus
EndFunction

Bool Function IsBinding()
    Return bindKey != ""
EndFunction

Function CancelBind()
    If bindKey != ""
        EndBind("Binding cancelled.")
    EndIf
EndFunction

; 0.11.0: a phrase typed in a menu, bound at once; returns what happened
String Function BindTyped(String asKey, String asName, String asPhrase)
    String phrase = TidyPhrase(asPhrase)
    If phrase == ""
        Return "Type the words that should cast " + asName + "."
    EndIf
    String was = bindKey
    bindKey = asKey ; BindProblem compares with the spell being bound
    String problem = BindProblem(phrase)
    bindKey = was
    If problem != ""
        Return "\"" + phrase + "\" can't be bound: " + problem + "."
    EndIf
    If PhraseCount(asKey) >= 3
        AddBinding(asKey, phrase)
        SyncBindings()
        Return "\"" + phrase + "\" now casts " + asName + ". It keeps three phrases, so its oldest was dropped."
    EndIf
    AddBinding(asKey, phrase)
    SyncBindings()
    Return "\"" + phrase + "\" now casts " + asName + "."
EndFunction

; single spaces, no punctuation but apostrophes (Papyrus compares strings case-blind)
String Function TidyPhrase(String asText)
    String out = ""
    Bool space = false
    Int n = StringUtil.GetLength(asText)
    Int i = 0
    While i < n
        String c = StringUtil.GetNthChar(asText, i)
        If StringUtil.IsLetter(c) || StringUtil.IsDigit(c) || c == "'"
            If space && out != ""
                out += " "
            EndIf
            space = false
            out += c
        Else
            space = true
        EndIf
        i += 1
    EndWhile
    Return out
EndFunction

; removes one phrase from a spell; true when it was there
Bool Function RemoveBinding(String asKey, String asPhrase)
    Int i = JsonUtil.StringListCount(BindFile(), "keys") - 1
    While i >= 0
        If JsonUtil.StringListGet(BindFile(), "keys", i) == asKey && JsonUtil.StringListGet(BindFile(), "phrases", i) == asPhrase
            JsonUtil.StringListRemoveAt(BindFile(), "keys", i)
            JsonUtil.StringListRemoveAt(BindFile(), "phrases", i)
            JsonUtil.Save(BindFile())
            SyncBindings()
            Return true
        EndIf
        i -= 1
    EndWhile
    Return false
EndFunction

; the phrases bound to one spell, oldest first
String[] Function PhrasesFor(String asKey)
    String[] keys = BindKeys()
    String[] phrases = BindPhraseList()
    String[] out = PapyrusUtil.StringArray(0)
    Int i = 0
    While i < keys.Length && i < phrases.Length
        If keys[i] == asKey
            out = PapyrusUtil.PushString(out, phrases[i])
        EndIf
        i += 1
    EndWhile
    Return out
EndFunction

Int Function PhraseCount(String asKey)
    Return PhrasesFor(asKey).Length
EndFunction

; "" when the phrase can be bound, else why not
String Function BindProblem(String asPhrase)
    String letters = VC_Matcher.NameLetters(asPhrase, false)
    If StringUtil.GetLength(letters) < 4
        Return "too short"
    EndIf
    Actor player = Game.GetPlayer()
    Int i = JsonUtil.StringListFind(BindFile(), "phrases", asPhrase)
    If i >= 0 && JsonUtil.StringListGet(BindFile(), "keys", i) != bindKey
        Return "already bound to another spell"
    EndIf
    i = 0
    While i < knownCount
        If knownKeys[i] != bindKey && (knownNames[i] == letters || VC_Matcher.NameLetters(knownCodes[i], false) == letters)
            Return "that is already how " + (knownSpells[i] as Spell).GetName() + " is cast"
        EndIf
        i += 1
    EndWhile
    ; and every incantation in the table, learned or not, z counted as s: a chant shaped like an
    ; unlearned spell's incantation would take its words once that spell is learned
    If SKSE.GetPluginVersion("VoiceCasting") > 0
        String clash = VoiceCastingNative.IncantationClash(asPhrase)
        Int bar = StringUtil.Find(clash, "|", StringUtil.Find(clash, "|0x") + 1)
        If clash != "" && StringUtil.Substring(clash, 0, bar) != bindKey
            String other = StringUtil.Substring(clash, bar + 1)
            If other == ""
                other = "a spell from a mod that isn't loaded"
            EndIf
            Return "that sounds like the incantation of " + other
        EndIf
    EndIf
    Return ""
EndFunction

; the confirmation may differ by one word or syllable, as long as the count is the same
Bool Function SamePhrase(String asA, String asB)
    If asA == asB
        Return true
    EndIf
    String[] a = StringUtil.Split(asA, " ")
    String[] b = StringUtil.Split(asB, " ")
    If a.Length != b.Length || a.Length < 2
        Return false
    EndIf
    Int differ = 0
    Int i = 0
    While i < a.Length
        If a[i] != b[i]
            differ += 1
        EndIf
        i += 1
    EndWhile
    Return differ <= 1
EndFunction

; Bindings live in their own file, Data/SKSE/Plugins/StorageUtilData/VoiceCasting/bindings.json
; (MO2's overwrite folder), not in the save: they survive a bad save, and every character shares
; them (a phrase bound to a spell a character doesn't know just waits).
String Function BindFile() Global
    Return "VoiceCasting/bindings"
EndFunction

; 0.7.0 kept bindings in the save (StorageUtil on the player); move any into the file once
Function MigrateBindings()
    Actor player = Game.GetPlayer()
    Int count = StorageUtil.StringListCount(player, "VC_BindKeys")
    If count <= 0
        Return
    EndIf
    Int i = 0
    While i < count
        AddBinding(StorageUtil.StringListGet(player, "VC_BindKeys", i), StorageUtil.StringListGet(player, "VC_BindPhrases", i))
        i += 1
    EndWhile
    StorageUtil.StringListClear(player, "VC_BindKeys")
    StorageUtil.StringListClear(player, "VC_BindPhrases")
EndFunction

; adds a phrase to a spell, dropping the spell's oldest when it already has three
Function AddBinding(String asKey, String asPhrase)
    Int count = JsonUtil.StringListCount(BindFile(), "keys")
    Int mine = 0
    Int oldest = -1
    Int i = 0
    While i < count
        If JsonUtil.StringListGet(BindFile(), "keys", i) == asKey
            If JsonUtil.StringListGet(BindFile(), "phrases", i) == asPhrase
                Return
            EndIf
            If oldest < 0
                oldest = i
            EndIf
            mine += 1
        EndIf
        i += 1
    EndWhile
    If mine >= 3
        JsonUtil.StringListRemoveAt(BindFile(), "keys", oldest)
        JsonUtil.StringListRemoveAt(BindFile(), "phrases", oldest)
    EndIf
    JsonUtil.StringListAdd(BindFile(), "keys", asKey)
    JsonUtil.StringListAdd(BindFile(), "phrases", asPhrase)
    JsonUtil.Save(BindFile())
EndFunction

; removes every phrase bound to a spell; returns how many
Int Function RemoveBindings(String asKey)
    Int removed = 0
    Int i = JsonUtil.StringListCount(BindFile(), "keys") - 1
    While i >= 0
        If JsonUtil.StringListGet(BindFile(), "keys", i) == asKey
            JsonUtil.StringListRemoveAt(BindFile(), "keys", i)
            JsonUtil.StringListRemoveAt(BindFile(), "phrases", i)
            removed += 1
        EndIf
        i -= 1
    EndWhile
    JsonUtil.Save(BindFile())
    SyncBindings()
    Return removed
EndFunction

; hands the DLL the bound phrases
Function SyncBindings()
    String[] keys = JsonUtil.StringListToArray(BindFile(), "keys")
    String[] phrases = JsonUtil.StringListToArray(BindFile(), "phrases")
    If !keys || !phrases
        keys = PapyrusUtil.StringArray(0)
        phrases = PapyrusUtil.StringArray(0)
    EndIf
    VoiceCastingNative.SetBindings(keys, phrases)
EndFunction

; the phrases bound to one spell, quoted and comma-separated ("" when none)
String Function BoundPhrases(String asKey, String[] akKeys, String[] akPhrases)
    String text = ""
    Int i = 0
    While i < akKeys.Length
        If akKeys[i] == asKey
            If text != ""
                text += ", "
            EndIf
            text += "\"" + akPhrases[i] + "\""
        EndIf
        i += 1
    EndWhile
    Return text
EndFunction

; for the MCM Grimoire rows: all bindings in one read
String[] Function BindKeys()
    String[] list = JsonUtil.StringListToArray(BindFile(), "keys")
    If !list
        Return PapyrusUtil.StringArray(0)
    EndIf
    Return list
EndFunction

String[] Function BindPhraseList()
    String[] list = JsonUtil.StringListToArray(BindFile(), "phrases")
    If !list
        Return PapyrusUtil.StringArray(0)
    EndIf
    Return list
EndFunction

; the Grimoire rows' names and incantations, in GrimoireKeys' order
String[] Function GrimoireTitles()
    If knownCount <= 0
        Return PapyrusUtil.StringArray(0)
    EndIf
    If knownTitles && knownTitles.Length >= knownCount && knownTitles[0] != ""
        Return PapyrusUtil.SliceStringArray(knownTitles, 0, knownCount - 1)
    EndIf
    ; a list read by older code (a stack restored from the save) has no titles: take the names from
    ; the labels ("Name - incantation"), or from the spells
    String[] titles = PapyrusUtil.StringArray(knownCount)
    Int i = 0
    While i < knownCount
        String label = ""
        If knownLabels && i < knownLabels.Length
            label = knownLabels[i]
        EndIf
        Int dash = StringUtil.Find(label, " - ")
        If dash > 0
            label = StringUtil.Substring(label, 0, dash)
        EndIf
        If label == "" && knownSpells[i]
            label = (knownSpells[i] as Spell).GetName()
        EndIf
        titles[i] = label
        i += 1
    EndWhile
    Return titles
EndFunction

String[] Function GrimoireCodes()
    If knownCount <= 0
        Return PapyrusUtil.StringArray(0)
    EndIf
    Return PapyrusUtil.SliceStringArray(knownCodes, 0, knownCount - 1)
EndFunction

; the Grimoire's spells themselves, in the same order as GrimoireKeys
Form[] Function GrimoireSpells()
    If knownCount <= 0
        Return PapyrusUtil.FormArray(0)
    EndIf
    Return PapyrusUtil.SliceFormArray(knownSpells, 0, knownCount - 1)
EndFunction

; the Grimoire dropdown's spells, in its order (the keys of GrimoireLines)
String[] Function GrimoireKeys()
    If knownCount <= 0
        Return PapyrusUtil.StringArray(0)
    EndIf
    Return PapyrusUtil.SliceStringArray(knownKeys, 0, knownCount - 1)
EndFunction
