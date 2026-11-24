Scriptname VC_Page Hidden
{0.11.0: the Papyrus half of the Magelight / Prisma UI page (native/src/page.cpp, Data/Magelight/
VoiceCasting/index.html). The page's requests arrive as the mod event "VoiceCasting_Page" (VC_Core
hands them here): strArg the action, numArg the request whose fields VoiceCastingNative.PageArgs
gives. Answers go back with PageEvent (one message) and PageList (one list). The settings are the
MCM's own (the VC_* globals and MCM Helper's file), so both menus always show the same values.}

; MCM Helper's settings the page shows (config.json ids); the first letter is the type
String Function ModSettings() Global
    Return "bListenPaused:Listening,bListenUnfocused:Listening,fTolerance:Recognizer,sTolerance:Recognizer,fCommandCertainty:Recognizer,bLinkedCasts:Casting,bShouts:Shouts,bDragonWords:Shouts,bEnglishWords:Shouts,bShoutNames:Shouts,bShoutCooldown:Shouts,bPowers:Powers,bPowerCooldown:Powers,iSpelling:Incantations,bTrainAdapt:Training,iTrainRepeats:Training"
EndFunction

Function Handle(String asAction, Int aiRequest) Global
    String[] args = VoiceCastingNative.PageArgs(aiRequest)
    If asAction == "opened" || asAction == "refresh"
        SendAll()
    ElseIf asAction == "closed"
        VC_Core.Rebind() ; as when the MCM closes
    ElseIf asAction == "set" && args.Length >= 4
        String fn = ""
        If args.Length >= 5
            fn = args[4]
        EndIf
        SetValue(args[0], args[1], args[2], args[3], fn)
    ElseIf asAction == "call" && args.Length >= 1
        Call(args[0], "")
    ElseIf asAction == "grimoire"
        SendGrimoire()
    ElseIf asAction == "shouts"
        SendShouts()
    ElseIf asAction == "bind" && args.Length >= 3
        VC_Settings.StartBind(args[0], args[1], args[2] as Int)
    ElseIf asAction == "cancelbind"
        VC_Core.Get().CancelBind()
    ElseIf asAction == "typed" && args.Length >= 3
        Message(VC_Core.Get().BindTyped(args[0], args[1], args[2]))
        SendLists()
    ElseIf asAction == "unbind" && args.Length >= 2
        VC_Core.Get().RemoveBinding(args[0], args[1])
        SendLists()
    ElseIf asAction == "incant" && args.Length >= 3
        Spell sp = SpellOf(args[0])
        If sp
            Message(VC_Settings.IncantationOn(sp, args[0], args[1], args[2] == "1"))
        EndIf
        SendGrimoire()
    ElseIf asAction == "name" && args.Length >= 3
        Spell sp = SpellOf(args[0])
        If sp
            Message(VC_Settings.NameOn(sp, args[0], args[1], args[2] == "1"))
        EndIf
        SendGrimoire()
    ElseIf asAction == "voice" && args.Length >= 3
        Spell sp = SpellOf(args[0])
        If sp && args[2] == "1"
            Message(VC_Settings.Reregister(sp, args[1]))
        ElseIf sp
            Message(VC_Settings.Deregister(sp, args[1]))
        EndIf
        SendGrimoire()
    ElseIf asAction == "shout" && args.Length >= 2
        VoiceCastingNative.SetVoiceOff(args[0], args[1] != "1")
        SendShouts()
    EndIf
EndFunction

Function Message(String asText) Global
    If asText != ""
        VoiceCastingNative.PageEvent("vc_message", asText)
    EndIf
EndFunction

Function SendAll() Global
    VC_Core core = VC_Core.Get()
    String dll = "0"
    If VC_Settings.HasDll()
        dll = "1"
    EndIf
    String listening = "0"
    If core.CastMode
        listening = "1"
    EndIf
    VoiceCastingNative.PageEvent("vc_state", "vc_dll=" + dll + ";vc_listening=" + listening + ";vc_mcm=" + (MCM.IsInstalled() as Int))
    SendSettings()
    SendLists()
EndFunction

Function SendLists() Global
    SendGrimoire()
    SendShouts()
EndFunction

; "vc_global|<form>|<value>" for VoiceCasting.esp's globals, "vc_mod|<id>|<value>" for MCM Helper's settings.
; Every tag the page reads starts "vc_": Papyrus strings share the game's case-blind string table,
; so a plain word like "state" comes back spelled however another mod spelled it first.
Function SendSettings() Global
    String[] lines = PapyrusUtil.StringArray(0)
    Int formId = 0x803
    While formId <= 0x81F
        GlobalVariable g = Game.GetFormFromFile(formId, "VoiceCasting.esp") as GlobalVariable
        If g
            lines = PapyrusUtil.PushString(lines, "vc_global|" + formId + "|" + g.GetValue())
        EndIf
        formId += 1
    EndWhile
    String[] ids = StringUtil.Split(ModSettings(), ",")
    Int i = 0
    While i < ids.Length
        String id = ids[i]
        String kind = StringUtil.GetNthChar(id, 0)
        String value
        If kind == "b"
            value = MCM.GetModSettingBool("VoiceCasting", id) as Int
        ElseIf kind == "i"
            value = MCM.GetModSettingInt("VoiceCasting", id)
        ElseIf kind == "f"
            value = MCM.GetModSettingFloat("VoiceCasting", id)
        Else
            value = MCM.GetModSettingString("VoiceCasting", id)
        EndIf
        lines = PapyrusUtil.PushString(lines, "vc_mod|" + id + "|" + value)
        i += 1
    EndWhile
    VoiceCastingNative.PageList("vc_settings", lines)
EndFunction

; asSource "global" (asId the form, decimal) or "mod" (asId MCM Helper's id); asType bool, int, float
; or string; asFunction the MCM's action for it (config.json), run after
Function SetValue(String asSource, String asId, String asType, String asValue, String asFunction) Global
    If asSource == "global"
        GlobalVariable g = Game.GetFormFromFile(asId as Int, "VoiceCasting.esp") as GlobalVariable
        If g
            g.SetValue(asValue as Float)
        EndIf
    ElseIf asSource == "mod"
        If asType == "bool"
            MCM.SetModSettingBool("VoiceCasting", asId, asValue == "1")
        ElseIf asType == "int"
            MCM.SetModSettingInt("VoiceCasting", asId, asValue as Int)
        ElseIf asType == "float"
            MCM.SetModSettingFloat("VoiceCasting", asId, asValue as Float)
        Else
            MCM.SetModSettingString("VoiceCasting", asId, asValue)
        EndIf
    EndIf
    If asFunction != ""
        Call(asFunction, asValue)
    EndIf
EndFunction

; the MCM's actions (config.json "function"), without SkyUI's message box
Function Call(String asFunction, String asValue) Global
    If asFunction == "TagSlotsChanged"
        Message(VC_Settings.TagSlots(asValue as Int))
        SendGrimoire()
    ElseIf asFunction == "DescriptionChanged"
        Message(VC_Settings.Description(asValue as Int))
    ElseIf asFunction == "SpellingChanged"
        VC_Settings.Spelling(asValue as Int)
        SendGrimoire()
    ElseIf asFunction == "CommandCertaintyChanged"
        VC_Settings.CommandCertainty(asValue as Float)
    ElseIf asFunction == "OptionsChanged"
        VC_Core.PushOptions()
        SendShouts()
    ElseIf asFunction == "ToleranceSlid"
        MCM.SetModSettingString("VoiceCasting", "sTolerance:Recognizer", VC_MCM.TwoPlaces(asValue as Float))
        SendSettings()
    ElseIf asFunction == "ToleranceTyped"
        Float value = VC_MCM.ParseTolerance(asValue)
        If value < 0.0
            Message("Type a number from 0 to 2, like 1.25.")
            value = MCM.GetModSettingFloat("VoiceCasting", "fTolerance:Recognizer")
        ElseIf value > 2.0
            value = 2.0
        EndIf
        MCM.SetModSettingFloat("VoiceCasting", "fTolerance:Recognizer", value)
        MCM.SetModSettingString("VoiceCasting", "sTolerance:Recognizer", VC_MCM.TwoPlaces(value))
        SendSettings()
    ElseIf asFunction == "ShowRecognizerStatus"
        Message(VC_Settings.RecognizerStatus())
    ElseIf asFunction == "UpdateSpells"
        Message(VC_Settings.UpdateSpells())
        SendGrimoire()
    ElseIf asFunction == "ShowTableStatus"
        Message(VC_Settings.TableStatus())
    ElseIf asFunction == "RebuildTable"
        Message(VC_Settings.RebuildTable()) ; the page asked first
        SendGrimoire()
    ElseIf asFunction == "ExportDSN"
        Message(VC_Settings.ExportDSN())
    EndIf
EndFunction

Spell Function SpellOf(String asKey) Global
    VC_Core core = VC_Core.Get()
    Int i = core.GrimoireKeys().Find(asKey)
    If i < 0
        Return None
    EndIf
    Return core.GrimoireSpells()[i] as Spell
EndFunction

; one line per known spell: key, name, incantation as shown, its plain form, group, held by,
; incantation off (0/1), name off (0/1), the name said aloud, then its bound phrases, tab separated
Function SendGrimoire() Global
    VC_Core core = VC_Core.Get()
    core.GrimoireLines() ; rereads in the background when the spells changed
    String[] keys = core.GrimoireKeys()
    String[] titles = core.GrimoireTitles()
    String[] codes = core.GrimoireCodes()
    Form[] spells = core.GrimoireSpells()
    String[] bindKeys = core.BindKeys()
    String[] bindPhrases = core.BindPhraseList()
    Bool dll = VC_Settings.HasDll()
    String[] lines = PapyrusUtil.StringArray(keys.Length)
    Int i = 0
    While i < keys.Length
        String holder = ""
        String off = "0"
        String nameOff = "0"
        String said = ""
        String shown = codes[i]
        If i < spells.Length && spells[i]
            said = spells[i].GetName()
        EndIf
        If dll && i < spells.Length
            holder = VoiceCastingNative.DeregisteredBy(spells[i] as Spell)
            If VoiceCastingNative.IsIncantationOff(spells[i] as Spell)
                off = "1"
            EndIf
            If VoiceCastingNative.IsNameOff(spells[i] as Spell)
                nameOff = "1"
            EndIf
            If shown != ""
                shown = VoiceCastingNative.ShownCode(shown)
            EndIf
        EndIf
        String line = keys[i] + "\t" + titles[i] + "\t" + shown + "\t" + codes[i] + "\t" + GroupOf(codes[i]) + "\t" + holder + "\t" + off + "\t" + nameOff + "\t" + said
        Int b = 0
        While b < bindKeys.Length && b < bindPhrases.Length
            If bindKeys[b] == keys[i]
                line += "\t" + bindPhrases[b]
            EndIf
            b += 1
        EndWhile
        lines[i] = line
        i += 1
    EndWhile
    VoiceCastingNative.PageList("vc_grimoire", lines)
EndFunction

; school by incantation root (VC_MCM.GroupOf): 0-4, 5 for no incantation
Int Function GroupOf(String asCode) Global
    If asCode == ""
        Return 5
    EndIf
    Int g = StringUtil.Find("kldzr", StringUtil.GetNthChar(asCode, 0))
    If g < 0
        Return 5
    EndIf
    Return g
EndFunction

; one line per shout or power: key, name, kind, on/off, what is listened for, then its bound phrases
Function SendShouts() Global
    If !VC_Settings.HasDll()
        VoiceCastingNative.PageList("vc_shouts", PapyrusUtil.StringArray(0))
        Return
    EndIf
    VC_Core core = VC_Core.Get()
    String[] bindKeys = core.BindKeys()
    String[] bindPhrases = core.BindPhraseList()
    String[] raw = VoiceCastingNative.ShoutsAndPowers()
    String[] lines = PapyrusUtil.StringArray(raw.Length)
    Int i = 0
    While i < raw.Length
        String[] parts = StringUtil.Split(raw[i], "|")
        If parts.Length >= 5
            String k = parts[0] + "|" + parts[1]
            String said = ""
            If parts.Length >= 6
                said = parts[5]
            EndIf
            String line = k + "\t" + parts[2] + "\t" + parts[3] + "\t" + parts[4] + "\t" + said
            Int b = 0
            While b < bindKeys.Length && b < bindPhrases.Length
                If bindKeys[b] == k
                    line += "\t" + bindPhrases[b]
                EndIf
                b += 1
            EndWhile
            lines[i] = line
        EndIf
        i += 1
    EndWhile
    VoiceCastingNative.PageList("vc_shouts", lines)
EndFunction
