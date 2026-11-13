Scriptname VCSpike_PlayerAlias extends ReferenceAlias
{Voice Casting phase 0. Logs every SkyrimNet outbound mod event (route A) and registers the
decorators the spike triggers call (route B), so one play session shows which route carries the
player's speech-to-text line, and in what shape.

Log: Data/SKSE/Plugins/VoiceCastingSpike/spike.log (lands in MO2 overwrite).}

; every outbound event name SkyrimNet.dll contains; mod event registrations don't survive a
; save load, so this runs on init and on every load
String[] Function _EventNames()
    String[] names = new String[8]
    names[0] = "SkyrimNet_SpeechStarted"
    names[1] = "SkyrimNet_SpeechComplete"
    names[2] = "SkyrimNet_AudioStarted"
    names[3] = "SkyrimNet_AudioEnded"
    names[4] = "SkyrimNet_MoodChanged"
    names[5] = "SkyrimNet_TimelineResolved"
    names[6] = "SkyrimNet_MemoryCreated"
    names[7] = "SkyrimNet_DiaryCreated"
    Return names
EndFunction

Event OnInit()
    _Register("init")
EndEvent

Event OnPlayerLoadGame()
    _Register("load")
EndEvent

Function _Register(String asWhy)
    String[] names = _EventNames()
    Int i = 0
    While i < names.Length
        RegisterForModEvent(names[i], "OnSkyrimNetModEvent")
        i += 1
    EndWhile

    Int a = SkyrimNetApi.RegisterDecorator("vcspike_ping", "VCSpike_Decorators", "Ping")
    Int b = SkyrimNetApi.RegisterDecorator("vcspike_hear", "VCSpike_Decorators", "Hear")
    Int c = SkyrimNetApi.RegisterDecorator("vcspike_hear_fmt", "VCSpike_Decorators", "HearFormatted")

    Log("---- registered on " + asWhy + " (" + names.Length + " mod events; decorators ping=" + a + " hear=" + b + " hear_fmt=" + c + ")")
    Debug.Notification("Voice Casting spike listening")
EndFunction

Event OnSkyrimNetModEvent(String asEventName, String asStrArg, Float afNumArg, Form akSender)
    Actor player = Game.GetPlayer()
    String who = "None"
    If akSender
        who = akSender.GetName() + " [" + _Hex(akSender.GetFormID()) + "]"
    EndIf
    Bool fromPlayer = akSender == player

    String tag = "A "
    If fromPlayer
        tag = "A*"
    EndIf
    Log(tag + " " + asEventName + " num=" + afNumArg + " sender=" + who + " str=<" + asStrArg + ">")

    If fromPlayer && asEventName == "SkyrimNet_SpeechStarted"
        Debug.Notification("VC heard (A): " + StringUtil.Substring(asStrArg, 0, 80))
    EndIf
EndEvent

Function Log(String asLine) Global
    MiscUtil.WriteToFile("Data/SKSE/Plugins/VoiceCastingSpike/spike.log", "[" + Utility.GetCurrentRealTime() + "] " + asLine + "\n", true, false)
    Debug.Trace("[VCSpike] " + asLine)
EndFunction

String Function _Hex(Int aiValue)
    String digits = "0123456789ABCDEF"
    String out = ""
    Int i = 0
    While i < 8
        Int nibble = Math.LogicalAnd(Math.RightShift(aiValue, 28 - i * 4), 15)
        out += StringUtil.GetNthChar(digits, nibble)
        i += 1
    EndWhile
    Return out
EndFunction
