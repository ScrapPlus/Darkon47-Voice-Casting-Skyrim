Scriptname VC_MCM extends MCM_ConfigBase
{Voice Casting's MCM (MCM Helper). Most settings bind straight to the VC_* globals in
MCM/Config/VoiceCasting/config.json; this script handles the buttons, the cast-mode hotkey and
the Grimoire page, which it builds itself: one row per known spell, grouped by school, with its
incantation on the right and the bind actions in its menu.}

; settings changed in the menu (sources, alphabet options) apply to the next utterance
Event OnConfigClose()
    VC_Core.Rebind()
EndEvent

Function KeyToggleCastMode()
    If !Utility.IsInMenuMode()
        VC_Core.Toggle()
    EndIf
EndFunction

; each length mode has its own table; build it now if this is its first use
Function TagSlotsChanged(Int aiValue)
    (Game.GetFormFromFile(0x80C, "VoiceCasting.esp") as GlobalVariable).SetValue(aiValue as Float)
    VC_Core.Rebind()
    If VC_Incant.HasDll()
        ; each length mode has its own folder of files; the DLL switches to it in a moment
        Int total = VoiceCastingNative.BuildTable(aiValue, false)
        ShowMessage(total + " incantations for this setting.", false)
        VC_Core.Get().UpdateSpells()
    ElseIf !VC_Incant.IsBuilt()
        (VC_Core.Get().GetAlias(0) as VC_PlayerAlias).RequestBuild(false)
        ShowMessage("Building incantations for this setting in the background. You will see a message when they are ready.", false)
    EndIf
EndFunction

Function ShowTableStatus()
    If VC_Incant.HasDll()
        ShowMessage(VoiceCastingNative.TableStatus(), false)
        Return
    EndIf
    String file = VC_Incant.TableFile()
    If JsonUtil.GetIntValue(file, "meta.built") != 1
        ShowMessage("Incantations for this tag setting are not built yet. They build a few seconds after a save loads.", false)
        Return
    EndIf
    String tags = "Heart of Magic catalog"
    If JsonUtil.GetIntValue(file, "meta.catalog") == 0
        tags = "spell effects (Heart of Magic catalog not found)"
    EndIf
    String text = "Incantations: " + JsonUtil.GetIntValue(file, "meta.codes") + "\n"
    text += "Spells scanned: " + JsonUtil.GetIntValue(file, "meta.pool") + "\n"
    Int len = 2
    While len <= 8
        Int count = JsonUtil.GetIntValue(file, "meta.len" + len)
        If count > 0
            text += len + " syllables: " + count + "\n"
        EndIf
        len += 1
    EndWhile
    text += "Largest group: " + JsonUtil.GetIntValue(file, "meta.maxGroup") + "\n"
    text += "Tags from: " + tags
    ShowMessage(text, false)
EndFunction

Function RebuildTable()
    If VC_Incant.HasDll()
        If ShowMessage("Give new incantations to every spell this game assigned one to? Incantations that came with the mod stay as they are; the others may change.", true, "Rebuild", "Cancel")
            Int total = VoiceCastingNative.BuildTable(VC_Incant.LengthMode(), true)
            VC_Core.Get().UpdateSpells()
            ShowMessage("Rebuilt: " + total + " incantations.", false)
        EndIf
        Return
    EndIf
    If ShowMessage("Rebuild every incantation for this tag setting? Phrases you have learned may change.", true, "Rebuild", "Cancel")
        VC_Core.Rebuild()
        ShowMessage("Rebuilding in the background. You will see a message when it is done.", false)
    EndIf
EndFunction

Function ExportDSN()
    String path = VC_Core.ExportDSN()
    ShowMessage("Wrote your known spells' incantations for Dragonborn Speaks Naturally to\n" + path + "\n(in MO2's overwrite folder). Paste the lines under [ConsoleCommands] in DragonbornSpeaksNaturally.ini and restart DSN.", false)
EndFunction

Function DescriptionChanged(Int aiValue)
    (Game.GetFormFromFile(0x811, "VoiceCasting.esp") as GlobalVariable).SetValue(aiValue as Float)
    If SKSE.GetPluginVersion("VoiceCasting") <= 0
        ShowMessage("VoiceCasting.dll is not loaded, so spell descriptions can't show incantations.", false)
        Return
    EndIf
    VoiceCastingNative.SetDescriptionLine(aiValue != 0)
EndFunction

; -----------------------------------------------------------------------------
; Match tolerance: a slider (fTolerance:Recognizer) and a typed box (sTolerance:Recognizer, text,
; since MCM Helper's input control only stores text). Each keeps the other in step; the DLL gets
; the number when the menu closes (VC_Core.Rebind -> SetRecognizerOptions).
; -----------------------------------------------------------------------------
Float Property ToleranceMax = 2.0 AutoReadOnly

; 1.5 -> "1.50"
String Function TwoPlaces(Float afValue)
    Int hundredths = Math.Floor(afValue * 100.0 + 0.5)
    Int cents = hundredths % 100
    String tail = cents
    If cents < 10
        tail = "0" + cents
    EndIf
    String whole = hundredths / 100
    Return whole + "." + tail
EndFunction

; "1.25", ".5", "2" -> the number; -1.0 when it is not a plain number (Papyrus reads "abc" as 0.0)
Float Function ParseTolerance(String asText)
    Int n = StringUtil.GetLength(asText)
    If n == 0
        Return -1.0
    EndIf
    Int digits = 0
    Int dots = 0
    Int i = 0
    While i < n
        String c = StringUtil.GetNthChar(asText, i)
        If c == "."
            dots += 1
        ElseIf StringUtil.IsDigit(c)
            digits += 1
        ElseIf c != " "
            Return -1.0
        EndIf
        i += 1
    EndWhile
    If digits == 0 || dots > 1
        Return -1.0
    EndIf
    Return asText as Float
EndFunction

Function ToleranceSlid(Float afValue)
    SetModSettingString("sTolerance:Recognizer", TwoPlaces(afValue))
    RefreshMenu()
EndFunction

Function ToleranceTyped(String asValue)
    Float value = ParseTolerance(asValue)
    If value < 0.0
        ShowMessage("Type a number from 0 to 2, like 1.25.", false)
        value = GetModSettingFloat("fTolerance:Recognizer")
    ElseIf value > ToleranceMax
        value = ToleranceMax
    EndIf
    SetModSettingFloat("fTolerance:Recognizer", value)
    SetModSettingString("sTolerance:Recognizer", TwoPlaces(value))
    RefreshMenu()
EndFunction

Function CommandCertaintyChanged(Float afValue)
    If SKSE.GetPluginVersion("VoiceCasting") > 0
        VoiceCastingNative.SetCommandConfidence(afValue)
    EndIf
EndFunction

; the Listening, Spell Casting and Shouts and Powers toggles kept in MCM Helper's file
Function OptionsChanged()
    VC_Core.PushOptions()
    ForcePageReset() ; the shouts list on the Shouts and Powers page follows the toggles
EndFunction

Function ShowRecognizerStatus()
    If SKSE.GetPluginVersion("VoiceCasting") <= 0
        ShowMessage("VoiceCasting.dll is not loaded, so the built-in recogniser isn't running. Check that SKSE, Address Library and powerofthree's Papyrus Extender are installed and that your game version is supported.", false)
        Return
    EndIf
    String text = VoiceCastingNative.RecognizerStatus()
    If VC_Core.Get().CastMode == false
        text += "\n\nListening is off: use the Voice of the Arcane power or your hotkey, or turn on Always listening."
    EndIf
    If VC_Cast.GetFloat(0x812, 1.0) == 0.0
        text += "\n\nThe speech recognition engine is set to SkyrimNet, so the built-in recogniser doesn't listen."
    EndIf
    ShowMessage(text, false)
EndFunction

Function SpellingChanged(Int aiValue)
    If SKSE.GetPluginVersion("VoiceCasting") > 0
        VoiceCastingNative.SetSpelling(aiValue)
    EndIf
EndFunction

; =============================================================================
; Grimoire page: built here, not in config.json
; =============================================================================
; Each spell is a menu row whose state is "VCG_<index>" (the Better Third Person Selection way:
; the ST events run in whatever state SkyUI went to, and GetState() names the row).

String[] gKeys          ; the rows' spells, as the page was built
String[] gTitles
String[] gCodes
String[] gBindKeys      ; every binding, read once per build
String[] gBindPhrases
Form[] gSpells
String[] gHolders       ; who took each row's spell out of voice casting, "" when it is in (0.9.0)
Bool[] gNoIncant        ; the row's generated incantation is switched off (0.10.0)

Event OnPageReset(String a_page)
    parent.OnPageReset(a_page)
    If a_page == "Grimoire"
        BuildGrimoire()
    ElseIf a_page == "Add-ons"
        BuildAddons()
    ElseIf a_page == "Shouts and Powers"
        BuildShoutsAndPowers()
    EndIf
EndEvent

; schools in incantation-root order (VC_Incant.SchoolConsonant), then spells with no incantation
String Function SchoolOfRow(Int aiGroup)
    If aiGroup == 0
        Return "Destruction"
    ElseIf aiGroup == 1
        Return "Restoration"
    ElseIf aiGroup == 2
        Return "Alteration"
    ElseIf aiGroup == 3
        Return "Conjuration"
    ElseIf aiGroup == 4
        Return "Illusion"
    ElseIf aiGroup == 6
        Return "Not voice-cast"
    ElseIf aiGroup == 7
        Return "Incantation off (your phrases only)"
    EndIf
    Return "Names only (no incantation)"
EndFunction

; a row's group: its school by incantation root, 5 for no incantation, 6 when deregistered
Int Function RowGroup(Int aiRow)
    If gHolders[aiRow] != ""
        Return 6
    EndIf
    If gNoIncant[aiRow]
        Return 7
    EndIf
    Return GroupOf(gCodes[aiRow])
EndFunction

Int Function GroupOf(String asCode)
    If asCode == ""
        Return 5
    EndIf
    Int g = StringUtil.Find("kldzr", StringUtil.GetNthChar(asCode, 0)) ; Papyrus compares letters case-blind
    If g < 0
        Return 5
    EndIf
    Return g
EndFunction

Function BuildGrimoire()
    VC_Core core = VC_Core.Get()
    core.GrimoireLines() ; rereads the spell list in the background; this shows it as last read
    gKeys = core.GrimoireKeys()
    gTitles = core.GrimoireTitles()
    gCodes = core.GrimoireCodes()
    gBindKeys = core.BindKeys()
    gBindPhrases = core.BindPhraseList()
    gSpells = core.GrimoireSpells()
    gHolders = PapyrusUtil.StringArray(gKeys.Length)
    gNoIncant = Utility.CreateBoolArray(gKeys.Length)
    If SKSE.GetPluginVersion("VoiceCasting") > 0
        Int r = 0
        While r < gKeys.Length && r < gSpells.Length
            gHolders[r] = VoiceCastingNative.DeregisteredBy(gSpells[r] as Spell)
            gNoIncant[r] = VoiceCastingNative.IsIncantationOff(gSpells[r] as Spell)
            r += 1
        EndWhile
    EndIf
    SetCursorFillMode(TOP_TO_BOTTOM)
    SetCursorPosition(0)
    AddTextOptionST("VCU_UPDATE", "Update my spells", "")

    Int n = gKeys.Length
    If n == 0
        AddHeaderOption("Your grimoire")
        If core.CandidatesRead()
            AddTextOption("No voice-castable spells known", "", OPTION_FLAG_DISABLED)
        Else
            AddTextOption("Reading your spells: open this page again", "", OPTION_FLAG_DISABLED)
        EndIf
        Return
    EndIf

    ; how many rows each school needs (a header + its spells), to split the two columns evenly
    Int[] sizes = new Int[8]
    Int i = 0
    While i < n
        sizes[RowGroup(i)] = sizes[RowGroup(i)] + 1
        i += 1
    EndWhile
    Int rows = 0
    Int g = 0
    While g < 8
        If sizes[g] > 0
            rows += sizes[g] + 1
        EndIf
        g += 1
    EndWhile
    Int limit = 124 ; SkyUI holds 128 options a page
    Int half = (rows + 2) / 2
    Int placed = 1 ; the Update row
    Bool right = false
    Int shown = 0
    Bool dll = SKSE.GetPluginVersion("VoiceCasting") > 0 ; for the incantations' spelling (plain or IPA)

    g = 0
    While g < 8
        If sizes[g] > 0 && placed < limit
            If !right && placed > 1 && placed + sizes[g] / 2 >= half
                SetCursorPosition(1)
                right = true
            EndIf
            AddHeaderOption(SchoolOfRow(g) + " (" + sizes[g] + ")")
            placed += 1
            i = 0
            While i < n && placed < limit
                If RowGroup(i) == g
                    String value = gCodes[i]
                    If dll && value != ""
                        value = VoiceCastingNative.ShownCode(value)
                    EndIf
                    Int bound = BoundCount(gKeys[i])
                    If bound > 0 && g != 6
                        value += "  +" + bound
                    EndIf
                    If g == 7
                        value = bound + " phrase(s)"
                    EndIf
                    If g == 6
                        ; no incantation shown: the spell is out of voice casting
                        value = "off"
                        If gHolders[i] != "player"
                            value = "off (" + gHolders[i] + ")"
                        EndIf
                    EndIf
                    AddMenuOptionST("VCG_" + i, gTitles[i], value)
                    placed += 1
                    shown += 1
                EndIf
                i += 1
            EndWhile
        EndIf
        g += 1
    EndWhile
    If shown < n
        AddTextOption("... and " + (n - shown) + " more (SkyUI's page limit)", "", OPTION_FLAG_DISABLED)
    EndIf
EndFunction

Int Function BoundCount(String asKey)
    Int count = 0
    Int i = 0
    While i < gBindKeys.Length
        If gBindKeys[i] == asKey
            count += 1
        EndIf
        i += 1
    EndWhile
    Return count
EndFunction

; the row the current ST event is for, or -1
Int Function RowIndex()
    String s = GetState()
    If StringUtil.Find(s, "VCG_") != 0 || !gKeys
        Return -1
    EndIf
    Int i = StringUtil.Substring(s, 4) as Int
    If i < 0 || i >= gKeys.Length
        Return -1
    EndIf
    Return i
EndFunction

; "Update my spells" (the Grimoire's first row)
Event OnSelectST()
    parent.OnSelectST()
    If IsAddonState()
        AddonSelect()
        Return
    EndIf
    If GetState() == "VCU_UPDATE"
        UpdateSpells()
        ForcePageReset()
    EndIf
EndEvent

; also the Spells page's button: rereads the spell list now
Function UpdateSpells()
    Int n = VC_Core.Get().UpdateSpells()
    ShowMessage(n + " of your spells answer the voice. Spells you learn are picked up by themselves; this is for ones a mod added without the \"spell learned\" message.", false)
EndFunction

Event OnHighlightST()
    If IsAddonState()
        AddonHighlight()
        Return
    EndIf
    If ExtraIndex() >= 0
        ExtraHighlight()
        Return
    EndIf
    If GetState() == "VCU_UPDATE"
        SetInfoText("Rereads your spells now. Spells you learn are picked up by themselves; use this when a mod added one silently and it is missing here.")
        Return
    EndIf
    Int i = RowIndex()
    If i < 0
        Return
    EndIf
    String text = gTitles[i]
    If gHolders[i] != ""
        If gHolders[i] == "player"
            SetInfoText(text + " is out of voice casting: it isn't listened for and shows no incantation. Select it to voice-cast it again.")
        ElseIf StringUtil.Find(gHolders[i], "player") >= 0
            SetInfoText(text + " is out of voice casting (held by " + gHolders[i] + "). Select it to release your part; it stays out while a mod holds it.")
        Else
            SetInfoText(text + " was taken out of voice casting by " + gHolders[i] + ". It comes back when that mod releases it.")
        EndIf
        Return
    EndIf
    If gCodes[i] != ""
        text += ". Incantation: " + gCodes[i]
        If SKSE.GetPluginVersion("VoiceCasting") > 0
            String ipa = VoiceCastingNative.ShownCode(gCodes[i])
            If ipa != gCodes[i]
                text += " " + ipa ; both spellings side by side while IPA is on
            EndIf
        EndIf
    EndIf
    String bound = VC_Core.Get().BoundPhrases(gKeys[i], gBindKeys, gBindPhrases)
    If bound != ""
        text += ". Your phrases: " + bound
    EndIf
    If gNoIncant[i]
        text += ". Its incantation is switched off: only its name and your own phrases cast it"
    EndIf
    SetInfoText(text + ". Select it to bind your own words or chant, switch its incantation off or on, or stop voice-casting it.")
EndEvent

; the row's spell is out of voice casting and the player holds part of that
Bool Function PlayerHolds(Int aiRow)
    Return StringUtil.Find(gHolders[aiRow], "player") >= 0
EndFunction

Event OnMenuOpenST()
    parent.OnMenuOpenST()
    If IsAddonState()
        AddonMenuOpen()
        Return
    EndIf
    If ExtraIndex() >= 0
        ExtraMenuOpen()
        Return
    EndIf
    Int i = RowIndex()
    If i < 0
        Return
    EndIf
    String[] options
    If gHolders[i] != ""
        options = new String[2]
        options[0] = "Voice-cast this spell again"
        If !PlayerHolds(i)
            options[0] = "Held by " + gHolders[i]
        EndIf
        options[1] = "Cancel"
    Else
        options = new String[6]
        options[0] = "Bind words to it"
        options[1] = "Bind a chant to it"
        options[2] = "Remove my phrases for it"
        options[3] = "Don't voice-cast this spell"
        If gNoIncant[i]
            options[4] = "Listen for its incantation again"
        Else
            options[4] = "Stop listening for its incantation"
        EndIf
        options[5] = "Cancel"
    EndIf
    SetMenuDialogOptions(options)
    SetMenuDialogStartIndex(options.Length - 1)
    SetMenuDialogDefaultIndex(options.Length - 1)
EndEvent

Event OnMenuAcceptST(Int a_index)
    parent.OnMenuAcceptST(a_index)
    If IsAddonState()
        AddonMenuAccept(a_index)
        Return
    EndIf
    If ExtraIndex() >= 0
        ExtraMenuAccept(a_index)
        Return
    EndIf
    Int i = RowIndex()
    If i < 0
        Return
    EndIf
    If gHolders[i] != ""
        If a_index == 0 && PlayerHolds(i)
            VoiceCastingApi.Reregister(gSpells[i] as Spell, "player")
            If VoiceCastingApi.IsRegistered(gSpells[i] as Spell)
                ShowMessage(gTitles[i] + " answers the voice again, with its old incantation.", false)
            Else
                ShowMessage("Released. " + gTitles[i] + " stays out of voice casting while " + VoiceCastingNative.DeregisteredBy(gSpells[i] as Spell) + " holds it.", false)
            EndIf
            ForcePageReset()
        EndIf
        Return
    EndIf
    If a_index == 0 || a_index == 1
        StartBind(i, a_index + 1)
    ElseIf a_index == 2
        Int removed = VC_Core.Get().RemoveBindings(gKeys[i])
        ShowMessage("Removed " + removed + " phrase(s) from " + gTitles[i] + ".", false)
        ForcePageReset()
    ElseIf a_index == 3
        If SKSE.GetPluginVersion("VoiceCasting") <= 0
            ShowMessage("This needs VoiceCasting.dll, which is not loaded.", false)
            Return
        EndIf
        If ShowMessage("Stop voice-casting " + gTitles[i] + "?\n\nIt won't be listened for, and its incantation is hidden from its card and here. Its incantation stays reserved, so you get the same one back if you turn it on again. This applies to all your characters.", true, "Stop", "Cancel")
            VoiceCastingApi.Deregister(gSpells[i] as Spell, "player")
            ForcePageReset()
        EndIf
    ElseIf a_index == 4
        If SKSE.GetPluginVersion("VoiceCasting") <= 0
            ShowMessage("This needs VoiceCasting.dll, which is not loaded.", false)
            Return
        EndIf
        If gNoIncant[i]
            VoiceCastingNative.SetIncantationOff(gSpells[i] as Spell, false)
            ShowMessage(gTitles[i] + " answers to its incantation again: " + VoiceCastingNative.CodeOf(gSpells[i] as Spell) + ".", false)
        ElseIf ShowMessage("Stop listening for " + gTitles[i] + "'s incantation?\n\nIts name and any phrases you bound to it still cast it. The incantation stays reserved, so you get the same one back if you switch it on again. This applies to all your characters.", true, "Stop", "Cancel")
            VoiceCastingNative.SetIncantationOff(gSpells[i] as Spell, true)
            If BoundCount(gKeys[i]) == 0
                ShowMessage("Done. " + gTitles[i] + " has no phrase of your own yet: bind one from its menu, or it answers only to its name.", false)
            EndIf
        EndIf
        ForcePageReset()
    EndIf
EndEvent

Function StartBind(Int aiRow, Int aiMode)
    If SKSE.GetPluginVersion("VoiceCasting") <= 0
        ShowMessage("Binding phrases needs VoiceCasting.dll, which is not loaded.", false)
        Return
    EndIf
    String what = "your own words"
    If aiMode == 2
        what = "a chant of syllables (like zu ra ki ba)"
    EndIf
    If ShowMessage("Bind " + what + " to " + gTitles[aiRow] + "?\n\nClose the menu, then say it when asked, and once more to confirm. A spell keeps up to three phrases; they are kept for every character, outside your saves.", true, "Bind", "Cancel")
        VC_Core.Get().RequestBind(gKeys[aiRow], gTitles[aiRow], aiMode)
    EndIf
EndFunction

; =============================================================================
; Add-ons page: settings pages other plugins registered through the API
; =============================================================================
; Voice Casting knows nothing about the add-ons: each one describes its options to the DLL
; (IVoiceCasting::AddMenuPage / MenuOption) and is told when the player changes one. This page
; draws whichever add-on is chosen in its first row; option i's state is "VCA_<i>".

Int aPage = 0
String[] aTypes
String[] aLabels
String[] aValues
String[] aExtras
String[] aHelps

Function BuildAddons()
    SetCursorFillMode(TOP_TO_BOTTOM)
    SetCursorPosition(0)
    If SKSE.GetPluginVersion("VoiceCasting") <= 0
        AddTextOption("VoiceCasting.dll is not loaded", "", OPTION_FLAG_DISABLED)
        Return
    EndIf
    String[] pages = VoiceCastingNative.MenuPages()
    If pages.Length == 0
        AddHeaderOption("Add-ons")
        AddTextOption("No add-on has settings here", "", OPTION_FLAG_DISABLED)
        aTypes = PapyrusUtil.StringArray(0)
        Return
    EndIf
    If aPage < 0 || aPage >= pages.Length
        aPage = 0
    EndIf
    AddMenuOptionST("VCA_PAGE", "Add-on", pages[aPage])
    Int n = VoiceCastingNative.MenuBuild(aPage)
    aTypes = VoiceCastingNative.MenuColumn("type")
    aLabels = VoiceCastingNative.MenuColumn("label")
    aValues = VoiceCastingNative.MenuColumn("value")
    aExtras = VoiceCastingNative.MenuColumn("extra")
    aHelps = VoiceCastingNative.MenuColumn("help")
    Int i = 0
    While i < n && i < 122 ; SkyUI holds 128 options a page
        String t = aTypes[i]
        String s = "VCA_" + i
        If t == "header"
            AddHeaderOption(aLabels[i])
        ElseIf t == "empty"
            AddEmptyOption()
        ElseIf t == "column"
            SetCursorPosition(1)
        ElseIf t == "toggle"
            AddToggleOptionST(s, aLabels[i], aValues[i] == "1")
        ElseIf t == "slider"
            AddSliderOptionST(s, aLabels[i], aValues[i] as Float, AddonSliderPart(i, 3, "{2}"))
        ElseIf t == "input"
            AddInputOptionST(s, aLabels[i], aValues[i], OPTION_FLAG_NONE)
        ElseIf t == "menu"
            AddMenuOptionST(s, aLabels[i], aValues[i])
        ElseIf t == "color"
            AddColorOptionST(s, aLabels[i], aValues[i] as Int)
        Else
            AddTextOptionST(s, aLabels[i], aValues[i])
        EndIf
        i += 1
    EndWhile
EndFunction

; the add-on option the current ST event is for, or -1
Int Function AddonIndex()
    String s = GetState()
    If StringUtil.Find(s, "VCA_") != 0 || s == "VCA_PAGE" || !aTypes
        Return -1
    EndIf
    Int i = StringUtil.Substring(s, 4) as Int
    If i < 0 || i >= aTypes.Length
        Return -1
    EndIf
    Return i
EndFunction

Bool Function IsAddonState()
    Return StringUtil.Find(GetState(), "VCA_") == 0
EndFunction

; a slider's extra is "min,max,step,format"
String Function AddonSliderPart(Int aiOption, Int aiPart, String asDefault)
    String[] parts = StringUtil.Split(aExtras[aiOption], ",")
    If aiPart < parts.Length && parts[aiPart] != ""
        Return parts[aiPart]
    EndIf
    Return asDefault
EndFunction

; tells the add-on, shows what it has to say, and draws its page again
Function AddonChanged(Int aiOption, String asValue)
    String reply = VoiceCastingNative.MenuChange(aPage, aiOption, asValue)
    If reply != ""
        ShowMessage(reply, false)
    EndIf
    ForcePageReset()
EndFunction

Event OnSliderOpenST()
    Int i = AddonIndex()
    If i < 0
        Return
    EndIf
    SetSliderDialogStartValue(aValues[i] as Float)
    SetSliderDialogDefaultValue(aValues[i] as Float)
    SetSliderDialogRange(AddonSliderPart(i, 0, "0") as Float, AddonSliderPart(i, 1, "1") as Float)
    SetSliderDialogInterval(AddonSliderPart(i, 2, "0.05") as Float)
EndEvent

Event OnSliderAcceptST(Float a_value)
    Int i = AddonIndex()
    If i >= 0
        AddonChanged(i, a_value as String)
    EndIf
EndEvent

Event OnInputOpenST()
    Int i = AddonIndex()
    If i >= 0
        SetInputDialogStartText(aValues[i])
    EndIf
EndEvent

Event OnInputAcceptST(String a_input)
    Int i = AddonIndex()
    If i >= 0
        AddonChanged(i, a_input)
    EndIf
EndEvent

Event OnColorOpenST()
    Int i = AddonIndex()
    If i >= 0
        SetColorDialogStartColor(aValues[i] as Int)
        SetColorDialogDefaultColor(aValues[i] as Int)
    EndIf
EndEvent

Event OnColorAcceptST(Int a_color)
    Int i = AddonIndex()
    If i >= 0
        AddonChanged(i, a_color as String)
    EndIf
EndEvent

; the four events the Grimoire uses too hand their add-on rows here
Function AddonSelect()
    Int i = AddonIndex()
    If i < 0
        Return
    EndIf
    If aTypes[i] == "toggle"
        If aValues[i] == "1"
            AddonChanged(i, "0")
        Else
            AddonChanged(i, "1")
        EndIf
    Else
        AddonChanged(i, "")
    EndIf
EndFunction

Function AddonHighlight()
    If GetState() == "VCA_PAGE"
        SetInfoText("Which add-on's settings to show. Add-ons for Voice Casting put their settings here.")
        Return
    EndIf
    Int i = AddonIndex()
    If i >= 0
        SetInfoText(aHelps[i])
    EndIf
EndFunction

Function AddonMenuOpen()
    If GetState() == "VCA_PAGE"
        SetMenuDialogOptions(VoiceCastingNative.MenuPages())
        SetMenuDialogStartIndex(aPage)
        SetMenuDialogDefaultIndex(aPage)
        Return
    EndIf
    Int i = AddonIndex()
    If i < 0
        Return
    EndIf
    String[] options = StringUtil.Split(aExtras[i], "|")
    Int start = options.Find(aValues[i])
    If start < 0
        start = 0
    EndIf
    SetMenuDialogOptions(options)
    SetMenuDialogStartIndex(start)
    SetMenuDialogDefaultIndex(start)
EndFunction

Function AddonMenuAccept(Int aiIndex)
    If aiIndex < 0
        Return
    EndIf
    If GetState() == "VCA_PAGE"
        aPage = aiIndex
        ForcePageReset()
        Return
    EndIf
    Int i = AddonIndex()
    If i >= 0
        AddonChanged(i, aiIndex as String)
    EndIf
EndFunction

; =============================================================================
; Shouts and Powers page (0.10.0): the settings come from config.json; the list of the player's
; shouts and powers in the right column is built here. Row i's state is "VCS_<i>".
; =============================================================================

String[] sKeys    ; "shout:Skyrim.esm|0x013E07", "power:..."
String[] sNames
String[] sKinds   ; "shout", "power", "lesser power"
String[] sSaid    ; what Voice Casting listens for, "; " between phrases ("" when off)
Bool[] sOff       ; switched off by the player (this row only)

Function BuildShoutsAndPowers()
    SetCursorFillMode(TOP_TO_BOTTOM)
    SetCursorPosition(1)
    If SKSE.GetPluginVersion("VoiceCasting") <= 0
        AddTextOption("Needs VoiceCasting.dll", "", OPTION_FLAG_DISABLED)
        Return
    EndIf
    String[] lines = VoiceCastingNative.ShoutsAndPowers()
    Int n = lines.Length
    sKeys = PapyrusUtil.StringArray(n)
    sNames = PapyrusUtil.StringArray(n)
    sKinds = PapyrusUtil.StringArray(n)
    sSaid = PapyrusUtil.StringArray(n)
    sOff = PapyrusUtil.BoolArray(n)
    String[] bindKeys = VC_Core.Get().BindKeys()
    AddHeaderOption("Yours (select one to bind or switch off)")
    If n == 0
        AddTextOption("No shouts or powers yet", "", OPTION_FLAG_DISABLED)
        Return
    EndIf
    Int i = 0
    While i < n && i < 60
        String[] parts = StringUtil.Split(lines[i], "|")
        ; "shout:Plugin.esp|0x013E07|name|kind|state|phrases": the key holds a bar of its own
        If parts.Length >= 5
            sKeys[i] = parts[0] + "|" + parts[1]
            sNames[i] = parts[2]
            sKinds[i] = parts[3]
            sOff[i] = parts[4] == "off"
            If parts.Length >= 6
                sSaid[i] = parts[5]
            EndIf
        EndIf
        Int bound = 0
        Int b = 0
        While b < bindKeys.Length
            If bindKeys[b] == sKeys[i]
                bound += 1
            EndIf
            b += 1
        EndWhile
        String value = sKinds[i]
        If sOff[i]
            value = "off"
        EndIf
        If bound > 0
            value += "  +" + bound
        EndIf
        AddMenuOptionST("VCS_" + i, sNames[i], value)
        i += 1
    EndWhile
    If n > 60
        AddTextOption("... and " + (n - 60) + " more", "", OPTION_FLAG_DISABLED)
    EndIf
EndFunction

Int Function ExtraIndex()
    String s = GetState()
    If StringUtil.Find(s, "VCS_") != 0 || !sKeys
        Return -1
    EndIf
    Int i = StringUtil.Substring(s, 4) as Int
    If i < 0 || i >= sKeys.Length
        Return -1
    EndIf
    Return i
EndFunction

Function ExtraHighlight()
    Int i = ExtraIndex()
    String text = sNames[i] + " (" + sKinds[i] + ")"
    If sOff[i]
        text += ". Switched off: select it to turn it back on"
    ElseIf sSaid[i] != ""
        text += ". Say: " + sSaid[i]
    Else
        text += ". Not listened for: turn it on in the settings on the left"
    EndIf
    String bound = VC_Core.Get().BoundPhrases(sKeys[i], VC_Core.Get().BindKeys(), VC_Core.Get().BindPhraseList())
    If bound != ""
        text += ". Your phrases: " + bound
    EndIf
    SetInfoText(text + ".")
EndFunction

Function ExtraMenuOpen()
    Int i = ExtraIndex()
    String[] options = new String[5]
    options[0] = "Bind words to it"
    options[1] = "Bind a chant to it"
    options[2] = "Remove my phrases for it"
    If i >= 0 && sOff[i]
        options[3] = "Turn it back on"
    Else
        options[3] = "Turn it off (never by voice)"
    EndIf
    options[4] = "Cancel"
    SetMenuDialogOptions(options)
    SetMenuDialogStartIndex(4)
    SetMenuDialogDefaultIndex(4)
EndFunction

Function ExtraMenuAccept(Int aiIndex)
    Int i = ExtraIndex()
    If aiIndex == 0 || aiIndex == 1
        String what = "your own words"
        If aiIndex == 1
            what = "a chant of syllables (like zu ra ki ba)"
        EndIf
        If ShowMessage("Bind " + what + " to " + sNames[i] + "?\n\nClose the menu, then say it when asked, and once more to confirm. A shout bound this way is used at the strongest level you have unlocked.", true, "Bind", "Cancel")
            VC_Core.Get().RequestBind(sKeys[i], sNames[i], aiIndex + 1)
        EndIf
    ElseIf aiIndex == 2
        Int removed = VC_Core.Get().RemoveBindings(sKeys[i])
        ShowMessage("Removed " + removed + " phrase(s) from " + sNames[i] + ".", false)
        ForcePageReset()
    ElseIf aiIndex == 3 && i >= 0
        VoiceCastingNative.SetVoiceOff(sKeys[i], !sOff[i])
        ForcePageReset()
    EndIf
EndFunction
