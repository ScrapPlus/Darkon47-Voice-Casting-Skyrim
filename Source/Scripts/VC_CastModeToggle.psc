Scriptname VC_CastModeToggle extends ActiveMagicEffect
{Voice of the Arcane: toggles cast mode.}

Event OnEffectStart(Actor akTarget, Actor akCaster)
    VC_Core.Toggle()
EndEvent
