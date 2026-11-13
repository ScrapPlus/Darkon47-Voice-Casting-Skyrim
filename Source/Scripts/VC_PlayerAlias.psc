Scriptname VC_PlayerAlias extends ReferenceAlias
{Load-game upkeep, and the thread the incantation first pass runs on (it takes a while, and
VC_Core must stay free to hear the player meanwhile).}

Bool buildRunning = false ; a build is under way on this alias's update thread
Bool buildForce = false

; Legacy (0.7.3): the old names of the two flags above. A build thread restored from an older save
; can hold `building` true for good; the new code does not look at it.
Bool building = false
Bool forceNext = false

Event OnInit()
    RegisterForSingleUpdate(5.0)
EndEvent

Event OnPlayerLoadGame()
    (GetOwningQuest() as VC_Core).Maintenance()
    RegisterForSingleUpdate(5.0)
EndEvent

Function RequestBuild(Bool abForce)
    buildForce = abForce
    RegisterForSingleUpdate(0.1)
EndFunction

Event OnUpdate()
    ; a build in progress beats every few dozen spells (VC_Incant.Beat); one silent for two
    ; minutes of play is gone (its thread was lost with a save), so this one takes over
    If buildRunning && Game.GetRealHoursPassed() - VC_Incant.LastBeat() < 0.034
        Return
    EndIf
    buildRunning = true
    Bool force = buildForce
    buildForce = false
    VC_Incant.BuildAll(force)
    VC_Core.SyncNative()
    ; the first build changes every incantation: hand the recogniser the new ones
    (GetOwningQuest() as VC_Core).SyncListening()
    buildRunning = false
EndEvent
