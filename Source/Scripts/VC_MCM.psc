Scriptname VC_MCM extends MCM_ConfigBase
{Voice Casting's MCM (MCM Helper). Most settings bind straight to the VC_* globals in
MCM/Config/VoiceCasting/config.json; this script handles the buttons, the cast-mode hotkey, and the
pages it builds itself: the Grimoire (every known spell with its incantation and every phrase bound
to it; select one to edit it), the shouts and powers list, and the add-ons' pages. The actions
themselves are in VC_Settings, shared with the Magelight / Prisma UI page.}

; settings changed in the menu (sources, alphabet options) apply to the next utterance
Event OnConfigClose()
    VC_Core.Rebind()
EndEvent

Event OnConfigOpen()
    parent.OnConfigOpen()
    eKey = "" ; each visit starts on the lists
EndEvent

Function KeyToggleCastMode()
    If !Utility.IsInMenuMode()
        VC_Core.Toggle()
    EndIf
EndFunction

Function TagSlotsChanged(Int aiValue)
    Say(VC_Settings.TagSlots(aiValue))
EndFunction

Function ShowTableStatus()
    Say(VC_Settings.TableStatus())
EndFunction

Function RebuildTable()
    If ShowMessage("Give new incantations to every spell this game assigned one to? Incantations that came with the mod stay as they are; the others may change.", true, "Rebuild", "Cancel")
        Say(VC_Settings.RebuildTable())
    EndIf
EndFunction

Function ExportDSN()
    Say(VC_Settings.ExportDSN())
EndFunction

Function DescriptionChanged(Int aiValue)
    Say(VC_Settings.Description(aiValue))
EndFunction

Function Say(String asText)
    If asText != ""
        ShowMessage(asText, false)
    EndIf
EndFunction

; -----------------------------------------------------------------------------
; Match tolerance: a slider (fTolerance:Recognizer) and a typed box (sTolerance:Recognizer, text,
; since MCM Helper's input control only stores text). Each keeps the other in step; the DLL gets
; the number when the menu closes (VC_Core.Rebind -> SetRecognizerOptions).
; -----------------------------------------------------------------------------
Float Property ToleranceMax = 2.0 AutoReadOnly

; 1.5 -> "1.50"
String Function TwoPlaces(Float afValue) Global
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
Float Function ParseTolerance(String asText) Global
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
    VC_Settings.CommandCertainty(afValue)
EndFunction

; the Listening, Spell Casting and Shouts and Powers toggles kept in MCM Helper's file
Function OptionsChanged()
    VC_Core.PushOptions()
    ForcePageReset() ; the shouts list on the Shouts and Powers page follows the toggles
EndFunction

Function ShowRecognizerStatus()
    Say(VC_Settings.RecognizerStatus())
EndFunction

Function SpellingChanged(Int aiValue)
    VC_Settings.Spelling(aiValue)
EndFunction

; also the Spells page's button: rereads the spell list now
Function UpdateSpells()
    Say(VC_Settings.UpdateSpells())
EndFunction

Event OnPageReset(String a_page)
    parent.OnPageReset(a_page)
    If a_page == "Grimoire"
        If eKey != "" && ePage == "Grimoire"
            BuildEditor()
        Else
            BuildGrimoire()
        EndIf
    ElseIf a_page == "Add-ons"
        BuildAddons()
    ElseIf a_page == "Shouts and Powers"
        BuildShoutsAndPowers()
    ElseIf a_page == "Voice Training"
        BuildTraining()
    EndIf
EndEvent

; =============================================================================
; Voice Training page (0.11.3, native/src/train.h): say each thing that casts your spells while the
; recogniser listens as in play. Rows "VCT_*". The Magelight / Prisma page runs it live; here each
; try is one step: say it, Refresh, Next.
; =============================================================================

Bool Function IsTrainState()
    Return StringUtil.Find(GetState(), "VCT_") == 0
EndFunction

Function BuildTraining()
    SetCursorFillMode(TOP_TO_BOTTOM)
    If !VC_Settings.HasDll()
        SetCursorPosition(6)
        AddTextOption("Needs VoiceCasting.dll", "", OPTION_FLAG_DISABLED)
        Return
    EndIf
    SetCursorPosition(6)
    If VoiceCastingNative.IsTraining()
        AddHeaderOption("Training")
        AddTextOptionST("VCT_STATUS", VoiceCastingNative.TrainStatus(), "Refresh")
        AddTextOptionST("VCT_NEXT", "Next", "")
        AddTextOptionST("VCT_AGAIN", "Say this one again", "")
        AddTextOptionST("VCT_STOP", "Stop training", "")
    Else
        AddHeaderOption("Start")
        AddTextOptionST("VCT_ALL", "Everything", "Start")
        AddTextOptionST("VCT_WORDS", "Names and your phrases", "Start")
        AddTextOptionST("VCT_INCANT", "Incantations and dragon words", "Start")
        String last = VoiceCastingNative.TrainStatus()
        If last != ""
            AddTextOptionST("VCT_MISSED", "Only what was missed last time", "Start")
            AddTextOption(last, "", OPTION_FLAG_DISABLED)
        EndIf
    EndIf
    String[] lines = VoiceCastingNative.TrainResults()
    If lines.Length == 0
        Return
    EndIf
    SetCursorPosition(1)
    AddHeaderOption("Heard right / tries")
    Int i = 0
    While i < lines.Length && i < 60
        String[] p = StringUtil.Split(lines[i], "\t")
        If p.Length >= 5
            String value = p[4] + "/" + p[3]
            If p[3] == "0"
                value = "-"
            ElseIf p[4] != p[3] && p.Length >= 6 && p[5] != ""
                value = "heard \"" + p[5] + "\" " + value
            EndIf
            AddTextOption(p[0] + ": " + p[2], value, OPTION_FLAG_DISABLED)
        EndIf
        i += 1
    EndWhile
EndFunction

Function TrainSelect()
    String s = GetState()
    If s == "VCT_ALL" || s == "VCT_WORDS" || s == "VCT_INCANT" || s == "VCT_MISSED"
        String mode = "all"
        If s == "VCT_WORDS"
            mode = "words"
        ElseIf s == "VCT_INCANT"
            mode = "incantations"
        ElseIf s == "VCT_MISSED"
            mode = "missed"
        EndIf
        Int reps = MCM.GetModSettingInt("VoiceCasting", "iTrainRepeats:Training") + 1
        String problem = VoiceCastingNative.TrainStart(mode, reps, MCM.GetModSettingBool("VoiceCasting", "bTrainAdapt:Training"))
        If problem != ""
            Say(problem)
        EndIf
    ElseIf s == "VCT_NEXT"
        VoiceCastingNative.TrainNext()
    ElseIf s == "VCT_AGAIN"
        VoiceCastingNative.TrainAgain()
    ElseIf s == "VCT_STOP"
        VoiceCastingNative.TrainStop()
    EndIf
    Utility.WaitMenuMode(0.2)
    ForcePageReset()
EndFunction

Function TrainHighlight()
    String s = GetState()
    If s == "VCT_STATUS"
        SetInfoText("Say it now; the microphone is open with the game paused. Then select this row to see what was heard, and Next for the next one. (The Magelight / Prisma UI page does this by itself.)")
    ElseIf s == "VCT_NEXT"
        SetInfoText("On to the next one. While it is still listening, this skips it.")
    ElseIf s == "VCT_AGAIN"
        SetInfoText("Listen for this one once more.")
    ElseIf s == "VCT_STOP"
        SetInfoText("Ends training. What Windows learned so far is kept.")
    ElseIf s == "VCT_ALL"
        SetInfoText("Everything that casts your spells, shouts and powers: their names, your phrases, incantations and dragon words. You say each one in turn; nothing is cast.")
    ElseIf s == "VCT_WORDS"
        SetInfoText("Spell names, your own phrases, and power names: the ordinary words, which the recogniser finds hardest and which Windows can learn your voice from.")
    ElseIf s == "VCT_INCANT"
        SetInfoText("Incantations and dragon words. These are listened for by their sounds, so this checks them; Windows doesn't learn from them.")
    ElseIf s == "VCT_MISSED"
        SetInfoText("Only the ones the recogniser got wrong last time.")
    EndIf
EndFunction

; =============================================================================
; Grimoire page: every known spell by school, its incantation, and every phrase bound to it
; =============================================================================
; Spell rows are "VCG_<index>", their phrases "VCP_<index>_<n>" (the Better Third Person Selection
; way: the ST events run in whatever state SkyUI went to, and GetState() names the row).

String[] gKeys          ; the rows' spells, as the page was built
String[] gTitles
String[] gCodes
String[] gBindKeys      ; every binding, read once per build
String[] gBindPhrases
Form[] gSpells
String[] gHolders       ; who took each row's spell out of voice casting, "" when it is in (0.9.0)
Bool[] gNoIncant        ; the row's generated incantation is switched off (0.10.0)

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

Function ReadGrimoire()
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
    If VC_Settings.HasDll()
        Int r = 0
        While r < gKeys.Length && r < gSpells.Length
            gHolders[r] = VoiceCastingNative.DeregisteredBy(gSpells[r] as Spell)
            gNoIncant[r] = VoiceCastingNative.IsIncantationOff(gSpells[r] as Spell)
            r += 1
        EndWhile
    EndIf
EndFunction

Function BuildGrimoire()
    ReadGrimoire()
    VC_Core core = VC_Core.Get()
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

    ; how many rows each school needs (a header + its spells + their phrases), to split the columns evenly
    Int[] sizes = new Int[8]
    Int[] rowsOf = new Int[8]
    Int i = 0
    While i < n
        Int gi = RowGroup(i)
        sizes[gi] = sizes[gi] + 1
        rowsOf[gi] = rowsOf[gi] + 1 + BoundCount(gKeys[i])
        i += 1
    EndWhile
    Int rows = 0
    Int g = 0
    While g < 8
        If sizes[g] > 0
            rows += rowsOf[g] + 1
        EndIf
        g += 1
    EndWhile
    Int limit = 124 ; SkyUI holds 128 options a page
    Int half = (rows + 2) / 2
    Int placed = 1 ; the Update row
    Bool right = false
    Int shown = 0
    Bool dll = VC_Settings.HasDll() ; for the incantations' spelling (plain or IPA)

    g = 0
    While g < 8
        If sizes[g] > 0 && placed < limit
            If !right && placed > 1 && placed + rowsOf[g] / 2 >= half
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
                    If g == 7
                        value = "incantation off"
                    ElseIf g == 6
                        value = "off"
                        If gHolders[i] != "player"
                            value = "off (" + gHolders[i] + ")"
                        EndIf
                    EndIf
                    AddTextOptionST("VCG_" + i, gTitles[i], value)
                    placed += 1
                    shown += 1
                    ; every phrase of the player's own, under its spell
                    Int b = 0
                    Int nth = 0
                    While b < gBindKeys.Length && placed < limit
                        If gBindKeys[b] == gKeys[i]
                            AddTextOptionST("VCP_" + i + "_" + nth, "      \"" + gBindPhrases[b] + "\"", "", OPTION_FLAG_DISABLED)
                            placed += 1
                            nth += 1
                        EndIf
                        b += 1
                    EndWhile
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

; the Grimoire row the current ST event is for, or -1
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

; =============================================================================
; The editor: one spell, shout or power, with everything that casts it. It replaces the Grimoire's
; list, or the shouts and powers list in that page's right column. Phrases can be typed, or said
; with the menu open: the game stays paused while it listens.
; =============================================================================
String ePage = ""     ; the page the editor is on
String eKey = ""      ; "" when no editor is open
String eTitle = ""
String eKind = ""     ; "spell", "shout", "power", "lesser power"
Form eSpell           ; the spell (None for shouts and powers)
String[] ePhrases     ; the phrases as shown

Function OpenEditor(String asPage, String asKey, String asTitle, String asKind, Form akSpell)
    ePage = asPage
    eKey = asKey
    eTitle = asTitle
    eKind = asKind
    eSpell = akSpell
    ForcePageReset()
EndFunction

Function CloseEditor()
    eKey = ""
    ForcePageReset()
EndFunction

; draws the editor where the cursor is (top to bottom)
Function BuildEditor()
    VC_Core core = VC_Core.Get()
    SetCursorFillMode(TOP_TO_BOTTOM)
    If ePage == "Grimoire"
        SetCursorPosition(0)
    Else
        SetCursorPosition(1)
    EndIf
    AddTextOptionST("VCE_BACK", "<< Back to the list", "")
    AddHeaderOption(eTitle)
    Spell sp = eSpell as Spell
    Bool dll = VC_Settings.HasDll()
    String holder = ""
    If sp && dll
        holder = VoiceCastingNative.DeregisteredBy(sp)
    EndIf

    If sp
        String code = ""
        If dll
            code = VoiceCastingNative.CodeOf(sp)
        EndIf
        If code == ""
            AddTextOption("Incantation", "none (name only)", OPTION_FLAG_DISABLED)
        Else
            AddTextOption("Incantation", VoiceCastingNative.ShownCode(code), OPTION_FLAG_DISABLED)
            AddToggleOptionST("VCE_INCANT", "Its incantation casts it", !VoiceCastingNative.IsIncantationOff(sp), FlagIf(!dll || holder != ""))
        EndIf
        AddToggleOptionST("VCE_NAME", "Saying \"" + sp.GetName() + "\" casts it", !VoiceCastingNative.IsNameOff(sp), FlagIf(!dll || holder != ""))
        If holder == "" || StringUtil.Find(holder, "player") >= 0
            AddToggleOptionST("VCE_VOICE", "Voice-cast this spell", holder == "", FlagIf(!dll))
        Else
            AddTextOption("Voice-cast this spell", "held off by " + holder, OPTION_FLAG_DISABLED)
        EndIf
    Else
        Bool off = ShoutOff(eKey)
        AddTextOption("Kind", eKind, OPTION_FLAG_DISABLED)
        AddToggleOptionST("VCE_SHOUTON", "Answers the voice", !off, FlagIf(!dll))
    EndIf

    ePhrases = core.PhrasesFor(eKey)
    AddHeaderOption("Your phrases (" + ePhrases.Length + " of 3)")
    If ePhrases.Length == 0
        AddTextOption("None yet", "", OPTION_FLAG_DISABLED)
    EndIf
    Int i = 0
    While i < ePhrases.Length
        AddTextOptionST("VCE_P_" + i, "\"" + ePhrases[i] + "\"", "Remove")
        i += 1
    EndWhile

    AddHeaderOption("Add a phrase")
    AddInputOptionST("VCE_TYPE", "Type it", "", FlagIf(!dll))
    AddTextOptionST("VCE_WORDS", "Say it: your own words", "Start", FlagIf(!dll))
    AddTextOptionST("VCE_CHANT", "Say it: a chant of syllables", "Start", FlagIf(!dll))
    String status = core.BindStatus(eKey)
    If core.IsBinding()
        AddTextOptionST("VCE_STATUS", "Listening...", "Refresh / Cancel")
    ElseIf status != ""
        AddTextOptionST("VCE_STATUS", "Last try", "Refresh")
    EndIf
EndFunction

Int Function FlagIf(Bool abDisabled)
    If abDisabled
        Return OPTION_FLAG_DISABLED
    EndIf
    Return OPTION_FLAG_NONE
EndFunction

Bool Function IsEditorState()
    Return StringUtil.Find(GetState(), "VCE_") == 0
EndFunction

Function EditorSelect()
    String s = GetState()
    VC_Core core = VC_Core.Get()
    Spell sp = eSpell as Spell
    If s == "VCE_BACK"
        CloseEditor()
    ElseIf s == "VCE_INCANT"
        Bool on = VoiceCastingNative.IsIncantationOff(sp) ; off now: switch it on
        If !on && !ShowMessage("Stop listening for " + eTitle + "'s incantation?\n\nIts name and your phrases still cast it. The incantation stays reserved, so you get the same one back if you switch it on again. This applies to all your characters.", true, "Stop", "Cancel")
            Return
        EndIf
        Say(VC_Settings.IncantationOn(sp, eKey, eTitle, on))
        ForcePageReset()
    ElseIf s == "VCE_NAME"
        Bool nameOn = VoiceCastingNative.IsNameOff(sp) ; off now: switch it on
        If !nameOn && !ShowMessage("Stop casting " + eTitle + " by saying its name?\n\nIts incantation and your phrases still cast it. This applies to all your characters.", true, "Stop", "Cancel")
            Return
        EndIf
        Say(VC_Settings.NameOn(sp, eKey, eTitle, nameOn))
        ForcePageReset()
    ElseIf s == "VCE_VOICE"
        If VoiceCastingNative.DeregisteredBy(sp) != ""
            Say(VC_Settings.Reregister(sp, eTitle))
        ElseIf ShowMessage("Stop voice-casting " + eTitle + "?\n\nIt won't be listened for, and its incantation is hidden from its card. Its incantation stays reserved, so you get the same one back if you turn it on again. This applies to all your characters.", true, "Stop", "Cancel")
            Say(VC_Settings.Deregister(sp, eTitle))
        EndIf
        ForcePageReset()
    ElseIf s == "VCE_SHOUTON"
        VoiceCastingNative.SetVoiceOff(eKey, !ShoutOff(eKey))
        ForcePageReset()
    ElseIf StringUtil.Find(s, "VCE_P_") == 0
        Int i = StringUtil.Substring(s, 6) as Int
        If i >= 0 && i < ePhrases.Length && ShowMessage("Remove \"" + ePhrases[i] + "\" from " + eTitle + "?", true, "Remove", "Cancel")
            core.RemoveBinding(eKey, ePhrases[i])
            ForcePageReset()
        EndIf
    ElseIf s == "VCE_WORDS" || s == "VCE_CHANT"
        Int mode = 1
        String what = "your own words"
        If s == "VCE_CHANT"
            mode = 2
            what = "a chant of syllables (like zu ra ki ba)"
        EndIf
        String full = ""
        If core.PhraseCount(eKey) >= 3
            full = "\n\nIt already has three phrases: the oldest will be dropped."
        EndIf
        If ShowMessage("Bind " + what + " to " + eTitle + "?\n\nAfter you press Start, say it, then say it once more to confirm. The game stays paused. Select the \"Listening\" row afterwards to see how it went." + full, true, "Start", "Cancel")
            VC_Settings.StartBind(eKey, eTitle, mode)
            Utility.WaitMenuMode(0.2)
            ForcePageReset()
        EndIf
    ElseIf s == "VCE_STATUS"
        If core.IsBinding()
            If !ShowMessage(core.BindStatus(eKey), true, "Keep listening", "Cancel binding")
                core.CancelBind()
            EndIf
        Else
            Say(core.BindStatus(eKey))
        EndIf
        ForcePageReset()
    EndIf
EndFunction

Function EditorHighlight()
    String s = GetState()
    If s == "VCE_BACK"
        SetInfoText("Back to the whole list.")
    ElseIf s == "VCE_INCANT"
        SetInfoText("On: saying its generated incantation casts it. Off: only its name and your own phrases do. Its incantation stays reserved either way. Applies to all characters.")
    ElseIf s == "VCE_NAME"
        SetInfoText("On: saying the spell's name casts it (when names are on, on the Spell Casting page). Off: only its incantation and your own phrases do. Applies to all characters.")
    ElseIf s == "VCE_VOICE"
        SetInfoText("Off: the spell isn't listened for at all and its card shows no incantation. Applies to all characters.")
    ElseIf s == "VCE_SHOUTON"
        SetInfoText("Off: never cast by voice, your phrases included. Applies to all characters.")
    ElseIf StringUtil.Find(s, "VCE_P_") == 0
        SetInfoText("Saying this casts " + eTitle + ". Select to remove it. Phrases are kept for every character, outside your saves.")
    ElseIf s == "VCE_TYPE"
        SetInfoText("Type the words that should cast " + eTitle + " (4 letters or more). Bound at once, no speaking needed. A spell keeps up to three phrases.")
    ElseIf s == "VCE_WORDS"
        SetInfoText("Say ordinary words (\"by winter's teeth\") with the menu open. You say it twice; the second time confirms.")
    ElseIf s == "VCE_CHANT"
        SetInfoText("Say a chant of syllables (\"zu ra ki ba\") with the menu open. You say it twice; the second time confirms.")
    ElseIf s == "VCE_STATUS"
        SetInfoText(VC_Core.Get().BindStatus(eKey))
    EndIf
EndFunction

Function EditorInputAccept(String asText)
    If GetState() == "VCE_TYPE"
        Say(VC_Core.Get().BindTyped(eKey, eTitle, asText))
        ForcePageReset()
    EndIf
EndFunction

; "Update my spells" (the Grimoire's first row), Grimoire rows open the editor
Event OnSelectST()
    parent.OnSelectST()
    If IsTrainState()
        TrainSelect()
        Return
    EndIf
    If IsAddonState()
        AddonSelect()
        Return
    EndIf
    If IsEditorState()
        EditorSelect()
        Return
    EndIf
    If ExtraIndex() >= 0
        Int x = ExtraIndex()
        OpenEditor("Shouts and Powers", sKeys[x], sNames[x], sKinds[x], None)
        Return
    EndIf
    If GetState() == "VCU_UPDATE"
        UpdateSpells()
        ForcePageReset()
        Return
    EndIf
    Int i = RowIndex()
    If i >= 0
        OpenEditor("Grimoire", gKeys[i], gTitles[i], "spell", gSpells[i])
    EndIf
EndEvent

Event OnHighlightST()
    If IsTrainState()
        TrainHighlight()
        Return
    EndIf
    If IsAddonState()
        AddonHighlight()
        Return
    EndIf
    If IsEditorState()
        EditorHighlight()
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
        If StringUtil.Find(gHolders[i], "player") >= 0 && gHolders[i] != "player"
            text += " is out of voice casting (held by " + gHolders[i] + ")"
        ElseIf gHolders[i] == "player"
            text += " is out of voice casting"
        Else
            text += " was taken out of voice casting by " + gHolders[i] + ". It comes back when that mod releases it"
        EndIf
    Else
        If gCodes[i] != ""
            text += ". Incantation: " + gCodes[i]
            If VC_Settings.HasDll()
                String ipa = VoiceCastingNative.ShownCode(gCodes[i])
                If ipa != gCodes[i]
                    text += " " + ipa ; both spellings side by side while IPA is on
                EndIf
            EndIf
        EndIf
        If gNoIncant[i]
            text += ". Its incantation is switched off: only its name and your own phrases cast it"
        EndIf
    EndIf
    SetInfoText(text + ". Select it to add or remove phrases, switch its incantation off or on, or stop voice-casting it.")
EndEvent

Event OnMenuOpenST()
    parent.OnMenuOpenST()
    If IsAddonState()
        AddonMenuOpen()
    EndIf
EndEvent

Event OnMenuAcceptST(Int a_index)
    parent.OnMenuAcceptST(a_index)
    If IsAddonState()
        AddonMenuAccept(a_index)
    EndIf
EndEvent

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
    If !VC_Settings.HasDll()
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
        ElseIf t == "info"
            AddTextOption(aLabels[i], aValues[i], OPTION_FLAG_DISABLED)
        ElseIf t == "textarea"
            ; multi-line text: short text fits SkyUI's input box, long text only the Magelight / Prisma page
            If StringUtil.GetLength(aValues[i]) <= 250
                AddInputOptionST(s, aLabels[i], TextAreaShown(aValues[i]), OPTION_FLAG_NONE)
            Else
                AddTextOptionST(s, aLabels[i], "long: edit it on the Magelight / Prisma UI page", OPTION_FLAG_DISABLED)
            EndIf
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

; a textarea's first words, for the row
String Function TextAreaShown(String asText)
    If asText == ""
        Return "(type it)"
    ElseIf StringUtil.GetLength(asText) > 24
        Return StringUtil.Substring(asText, 0, 22) + "..."
    EndIf
    Return asText
EndFunction

Event OnInputOpenST()
    If GetState() == "VCE_TYPE"
        SetInputDialogStartText("")
        Return
    EndIf
    Int i = AddonIndex()
    If i >= 0
        SetInputDialogStartText(aValues[i])
    EndIf
EndEvent

Event OnInputAcceptST(String a_input)
    If IsEditorState()
        EditorInputAccept(a_input)
        Return
    EndIf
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
    ElseIf aTypes[i] == "button" && aExtras[i] != ""
        ; a button with a question in its extra asks first
        If ShowMessage(aExtras[i], true, "Yes", "Cancel")
            AddonChanged(i, "")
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
; shouts and powers in the right column is built here, each with the phrases bound to it. Row i's
; state is "VCS_<i>"; selecting one opens the editor in that column.
; =============================================================================

String[] sKeys    ; "shout:Skyrim.esm|0x013E07", "power:..."
String[] sNames
String[] sKinds   ; "shout", "power", "lesser power"
String[] sSaid    ; what Voice Casting listens for, "; " between phrases ("" when off)
Bool[] sOff       ; switched off by the player (this row only)

Function ReadShoutsAndPowers()
    String[] lines = VoiceCastingNative.ShoutsAndPowers()
    Int n = lines.Length
    sKeys = PapyrusUtil.StringArray(n)
    sNames = PapyrusUtil.StringArray(n)
    sKinds = PapyrusUtil.StringArray(n)
    sSaid = PapyrusUtil.StringArray(n)
    sOff = PapyrusUtil.BoolArray(n)
    Int i = 0
    While i < n
        String[] parts = StringUtil.Split(lines[i], "|")
        ; "shout:Plugin.esp|0x013E07|name|kind|state|phrases": the key holds a bar of its own
        If parts.Length >= 5
            sKeys[i] = parts[0] + "|" + parts[1]
            sNames[i] = parts[2]
            sKinds[i] = parts[3]
            sOff[i] = parts[4] == "vc_off"
            If parts.Length >= 6
                sSaid[i] = parts[5]
            EndIf
        EndIf
        i += 1
    EndWhile
EndFunction

Bool Function ShoutOff(String asKey)
    ReadShoutsAndPowers()
    Int i = sKeys.Find(asKey)
    Return i >= 0 && sOff[i]
EndFunction

Function BuildShoutsAndPowers()
    If !VC_Settings.HasDll()
        SetCursorFillMode(TOP_TO_BOTTOM)
        SetCursorPosition(1)
        AddTextOption("Needs VoiceCasting.dll", "", OPTION_FLAG_DISABLED)
        Return
    EndIf
    If eKey != "" && ePage == "Shouts and Powers"
        BuildEditor()
        Return
    EndIf
    SetCursorFillMode(TOP_TO_BOTTOM)
    SetCursorPosition(1)
    ReadShoutsAndPowers()
    Int n = sKeys.Length
    String[] bindKeys = VC_Core.Get().BindKeys()
    String[] bindPhrases = VC_Core.Get().BindPhraseList()
    AddHeaderOption("Yours (select one to edit it)")
    If n == 0
        AddTextOption("No shouts or powers yet", "", OPTION_FLAG_DISABLED)
        Return
    EndIf
    Int placed = 0
    Int i = 0
    While i < n && placed < 56
        String value = sKinds[i]
        If sOff[i]
            value = "off"
        EndIf
        AddTextOptionST("VCS_" + i, sNames[i], value)
        placed += 1
        Int b = 0
        While b < bindKeys.Length && placed < 56
            If bindKeys[b] == sKeys[i]
                AddTextOption("      \"" + bindPhrases[b] + "\"", "", OPTION_FLAG_DISABLED)
                placed += 1
            EndIf
            b += 1
        EndWhile
        i += 1
    EndWhile
    If i < n
        AddTextOption("... and " + (n - i) + " more", "", OPTION_FLAG_DISABLED)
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
        text += ". Switched off"
    ElseIf sSaid[i] != ""
        text += ". Say: " + sSaid[i]
    Else
        text += ". Not listened for: turn it on in the settings on the left"
    EndIf
    SetInfoText(text + ". Select it to add or remove your own phrases, or to switch it off or on.")
EndFunction
