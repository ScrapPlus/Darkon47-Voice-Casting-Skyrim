Scriptname VC_Settings Hidden
{0.11.0: the actions behind Voice Casting's settings, shared by the MCM (VC_MCM) and the
Magelight / Prisma UI page (VC_Page). Each returns the message to show, "" for none; asking first
(Rebuild, Stop) is the caller's job. Nothing here may call SkyUI's ShowMessage: it waits for the
MCM, which the other page never opens.}

Bool Function HasDll() Global
    Return SKSE.GetPluginVersion("VoiceCasting") > 0
EndFunction

GlobalVariable Function GlobalOf(Int aiForm) Global
    Return Game.GetFormFromFile(aiForm, "VoiceCasting.esp") as GlobalVariable
EndFunction

; Incantation length: each length mode has its own table; build it now if this is its first use
String Function TagSlots(Int aiValue) Global
    GlobalOf(0x80C).SetValue(aiValue as Float)
    VC_Core.Rebind()
    If VC_Incant.HasDll()
        Int total = VoiceCastingNative.BuildTable(aiValue, false)
        VC_Core.Get().UpdateSpells()
        Return total + " incantations for this setting."
    ElseIf !VC_Incant.IsBuilt()
        (VC_Core.Get().GetAlias(0) as VC_PlayerAlias).RequestBuild(false)
        Return "Building incantations for this setting in the background. You will see a message when they are ready."
    EndIf
    Return ""
EndFunction

String Function TableStatus() Global
    If VC_Incant.HasDll()
        Return VoiceCastingNative.TableStatus()
    EndIf
    String file = VC_Incant.TableFile()
    If JsonUtil.GetIntValue(file, "meta.built") != 1
        Return "Incantations for this length setting are not built yet. They build a few seconds after a save loads."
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
    Return text + "Tags from: " + tags
EndFunction

; after the caller asked
String Function RebuildTable() Global
    If VC_Incant.HasDll()
        Int total = VoiceCastingNative.BuildTable(VC_Incant.LengthMode(), true)
        VC_Core.Get().UpdateSpells()
        Return "Rebuilt: " + total + " incantations."
    EndIf
    VC_Core.Rebuild()
    Return "Rebuilding in the background. You will see a message when it is done."
EndFunction

String Function ExportDSN() Global
    String path = VC_Core.ExportDSN()
    Return "Wrote your known spells' incantations for Dragonborn Speaks Naturally to\n" + path + "\n(in MO2's overwrite folder). Paste the lines under [ConsoleCommands] in DragonbornSpeaksNaturally.ini and restart DSN."
EndFunction

String Function Description(Int aiValue) Global
    GlobalOf(0x811).SetValue(aiValue as Float)
    If !HasDll()
        Return "VoiceCasting.dll is not loaded, so spell descriptions can't show incantations."
    EndIf
    VoiceCastingNative.SetDescriptionLine(aiValue != 0)
    Return ""
EndFunction

Function CommandCertainty(Float afValue) Global
    If HasDll()
        VoiceCastingNative.SetCommandConfidence(afValue)
    EndIf
EndFunction

Function Spelling(Int aiValue) Global
    If HasDll()
        VoiceCastingNative.SetSpelling(aiValue)
    EndIf
EndFunction

String Function RecognizerStatus() Global
    If !HasDll()
        Return "VoiceCasting.dll is not loaded, so the built-in recogniser isn't running. Check that SKSE, Address Library and powerofthree's Papyrus Extender are installed and that your game version is supported."
    EndIf
    String text = VoiceCastingNative.RecognizerStatus()
    If VC_Core.Get().CastMode == false
        text += "\n\nListening is off: use the Voice of the Arcane power or your hotkey, or turn on Always listening."
    EndIf
    If VC_Cast.GetFloat(0x812, 1.0) == 0.0
        text += "\n\nThe speech recognition engine is set to SkyrimNet, so the built-in recogniser doesn't listen."
    EndIf
    Return text
EndFunction

String Function UpdateSpells() Global
    Int n = VC_Core.Get().UpdateSpells()
    Return n + " of your spells answer the voice. Spells you learn are picked up by themselves; this is for ones a mod added without the \"spell learned\" message."
EndFunction

; ---- one spell, shout or power (the Grimoire and the Shouts and Powers list) ----

; voice-cast a spell again (the player's hold released); the message says whether a mod still holds it
String Function Reregister(Spell akSpell, String asTitle) Global
    VoiceCastingApi.Reregister(akSpell, "player")
    If VoiceCastingApi.IsRegistered(akSpell)
        Return asTitle + " answers the voice again, with its old incantation."
    EndIf
    Return "Released. " + asTitle + " stays out of voice casting while " + VoiceCastingNative.DeregisteredBy(akSpell) + " holds it."
EndFunction

String Function Deregister(Spell akSpell, String asTitle) Global
    If !HasDll()
        Return "This needs VoiceCasting.dll, which is not loaded."
    EndIf
    VoiceCastingApi.Deregister(akSpell, "player")
    Return asTitle + " is no longer voice-cast. Its incantation stays reserved for it."
EndFunction

; the generated incantation on (listened for) or off (its name and the player's phrases only)
String Function IncantationOn(Spell akSpell, String asKey, String asTitle, Bool abOn) Global
    If !HasDll()
        Return "This needs VoiceCasting.dll, which is not loaded."
    EndIf
    VoiceCastingNative.SetIncantationOff(akSpell, !abOn)
    If abOn
        Return asTitle + " answers to its incantation again: " + VoiceCastingNative.ShownCode(VoiceCastingNative.CodeOf(akSpell)) + "."
    EndIf
    If VC_Core.Get().PhraseCount(asKey) == 0
        Return "Done. " + asTitle + " has no phrase of your own yet: add one, or it answers only to its name."
    EndIf
    Return "Done. " + asTitle + " answers to its name and your phrases."
EndFunction

; 0.11.1: saying the spell's name casts it (on) or not (off); its incantation and phrases stay
String Function NameOn(Spell akSpell, String asKey, String asTitle, Bool abOn) Global
    If !HasDll()
        Return "This needs VoiceCasting.dll, which is not loaded."
    EndIf
    VoiceCastingNative.SetNameOff(akSpell, !abOn)
    If abOn
        Return "Saying \"" + akSpell.GetName() + "\" casts it again."
    EndIf
    If VoiceCastingNative.IsIncantationOff(akSpell) && VC_Core.Get().PhraseCount(asKey) == 0
        Return "Done. " + asTitle + " now has nothing to answer to: add a phrase, or restore its incantation or name."
    EndIf
    Return "Done. Saying its name no longer casts " + asTitle + "."
EndFunction

; aiMode 1 words, 2 chant: listens at once, with the menu open
Function StartBind(String asKey, String asTitle, Int aiMode) Global
    VC_Core.Get().RequestBind(asKey, asTitle, aiMode)
EndFunction
