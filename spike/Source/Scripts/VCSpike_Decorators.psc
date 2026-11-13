Scriptname VCSpike_Decorators
{Route B: globals the spike triggers call from their response templates. Each logs what it was
handed and returns "" so the trigger's event body stays empty.}

; called with player.UUID: proves a trigger template can reach Papyrus at all
String Function Ping(Actor akActor) Global
    String who = "None"
    If akActor
        who = akActor.GetDisplayName()
    EndIf
    VCSpike_PlayerAlias.Log("B  ping actor=" + who)
    Return ""
EndFunction

; called with a field of event_json: proves a string argument arrives
String Function Hear(String asText) Global
    VCSpike_PlayerAlias.Log("B  hear str=<" + asText + ">")
    Debug.Notification("VC heard (B): " + StringUtil.Substring(asText, 0, 80))
    Return ""
EndFunction

; called with format_event(...): a fallback if the field name guesses are wrong
String Function HearFormatted(String asText) Global
    VCSpike_PlayerAlias.Log("B  hear_fmt str=<" + asText + ">")
    Return ""
EndFunction
