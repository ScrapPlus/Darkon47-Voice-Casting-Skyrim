Scriptname VC_Cast Hidden
{Casting a known spell as the player: real magicka cost, skill XP, player as the source so hits,
kills, bounty and aggro are theirs. DESIGN.md section 4.}

; Returns "" on success, otherwise the reason it failed (shown to the player).
; Concentration spells cast one tick here; VC_ChannelAlias keeps them going.
String Function CastAsPlayer(Spell akSpell, Float afCostScale = 1.0) Global
    Actor player = Game.GetPlayer()
    If !akSpell
        Return "no spell"
    EndIf
    If Utility.IsInMenuMode()
        Return "in a menu"
    EndIf

    Int idx = akSpell.GetCostliestEffectIndex()
    MagicEffect mfx = akSpell.GetNthEffectMagicEffect(idx)
    If !mfx
        Return "no effect"
    EndIf

    Float cost = (akSpell.GetEffectiveMagickaCost(player) as Float) * GetFloat(0x806, 1.0) * afCostScale
    If player.GetActorValue("Magicka") < cost
        Return "not enough magicka"
    EndIf

    ObjectReference target = ResolveTarget(akSpell, mfx)
    Int delivery = mfx.GetDeliveryType()
    If !target && (delivery == 1 || delivery == 3)
        Return "no target"
    EndIf

    akSpell.Cast(player, target)
    If cost > 0.0
        player.DamageActorValue("Magicka", cost)
    EndIf
    AwardXP(akSpell, mfx, afCostScale)
    Return ""
EndFunction

; self spells land on the player; touch and target-actor spells need a living actor under the
; crosshair; aimed and target-location spells use the crosshair actor when there is one and
; otherwise fly along the player's facing (target None)
ObjectReference Function ResolveTarget(Spell akSpell, MagicEffect akEffect) Global
    Actor player = Game.GetPlayer()
    Int delivery = akEffect.GetDeliveryType()
    If delivery == 0
        Return player
    EndIf
    Actor aimed = Game.GetCurrentCrosshairRef() as Actor
    If aimed && !aimed.IsDead() && aimed != player
        Return aimed
    EndIf
    Return None
EndFunction

; vanilla magic XP is the spell's base cost scaled by the effect's skill usage multiplier
Function AwardXP(Spell akSpell, MagicEffect akEffect, Float afScale) Global
    String skill = akEffect.GetAssociatedSkill()
    If skill == "" || skill == "None"
        Return
    EndIf
    Float usage = akEffect.GetSkillUsageMult()
    If usage <= 0.0
        usage = 1.0
    EndIf
    Float xp = (akSpell.GetMagickaCost() as Float) * usage * GetFloat(0x807, 1.0) * afScale
    If xp > 0.0
        Game.AdvanceSkill(skill, xp)
    EndIf
EndFunction

Bool Function IsConcentration(Spell akSpell) Global
    MagicEffect mfx = akSpell.GetNthEffectMagicEffect(akSpell.GetCostliestEffectIndex())
    Return mfx && mfx.GetCastingType() == 2
EndFunction

; spells voice casting will offer. Powers are left out (0.7.1): a voice cast doesn't start their
; cooldown, and they may get their own roots later (VC_IncludePowers 0x808 is no longer read).
Bool Function IsVoiceCastable(Spell akSpell) Global
    If !akSpell
        Return false
    EndIf
    If PO3_SKSEFunctions.GetSpellType(akSpell) != 0
        Return false
    EndIf
    ; concentration spells are a burst cast by VoiceCasting.dll (VC_Concentration); Papyrus can't
    ; end one it casts, so without the DLL they don't answer the voice
    If GetFloat(0x817, 1.0) == 0.0 || SKSE.GetPluginVersion("VoiceCasting") <= 0
        Return !IsConcentration(akSpell)
    EndIf
    Return true
EndFunction

; settings live in VoiceCasting.esp globals (0x803..0x80F), console-tunable until the MCM exists
Float Function GetFloat(Int aiLocalId, Float afDefault) Global
    GlobalVariable g = Game.GetFormFromFile(aiLocalId, "VoiceCasting.esp") as GlobalVariable
    If !g
        Return afDefault
    EndIf
    Return g.GetValue()
EndFunction
