Scriptname VC_ChannelAlias extends ReferenceAlias
{Keeps a voice-cast concentration spell going: one half-second tick at a time, each charged half
the per-second cost, for VC_ChannelSeconds or until a stop word, empty magicka, or cast mode
ends. Lives on its own alias so VC_Core can still hear "stop" mid-channel.}

Spell channelSpell = None
Int ticksLeft = 0

; with VoiceCasting.dll the DLL channels instead (VC_Core.CastCandidate): Spell.Cast keeps a
; concentration spell running forever, and recasting it every tick piled the casts up until the
; game froze. This Papyrus channel is only the fallback without the DLL.
Bool Function HasNative() Global
    Return SKSE.GetPluginVersion("VoiceCasting") > 0
EndFunction

Bool Function IsChanneling()
    Return channelSpell != None || (HasNative() && VoiceCastingNative.IsChanneling())
EndFunction

String Function StartChannel(Spell akSpell)
    StopChannel()
    String fail = VC_Cast.CastAsPlayer(akSpell, 0.5)
    If fail != ""
        Return fail
    EndIf
    channelSpell = akSpell
    ticksLeft = (VC_Cast.GetFloat(0x809, 3.0) * 2.0) as Int - 1
    RegisterForSingleUpdate(0.5)
    Return ""
EndFunction

Function StopChannel()
    If HasNative()
        VoiceCastingNative.StopChannel()  ; its end event handles End after one cast
    EndIf
    If channelSpell
        channelSpell = None
        UnregisterForUpdate()
        Game.GetPlayer().InterruptCast()
        ; End after one cast: the one cast was this channel
        If VC_Cast.GetFloat(0x805, 0.0) != 0.0 && !(GetOwningQuest() as VC_Core).AlwaysOn()
            (GetOwningQuest() as VC_Core).ExitCastMode()
        EndIf
    EndIf
EndFunction

Event OnUpdate()
    If !channelSpell
        Return
    EndIf
    VC_Core core = GetOwningQuest() as VC_Core
    If ticksLeft <= 0 || !core.CastMode
        StopChannel()
        Return
    EndIf
    If VC_Cast.CastAsPlayer(channelSpell, 0.5) != ""
        StopChannel()
        Return
    EndIf
    ticksLeft -= 1
    RegisterForSingleUpdate(0.5)
EndEvent
