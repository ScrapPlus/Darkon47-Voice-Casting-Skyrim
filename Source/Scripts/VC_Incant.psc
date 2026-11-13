Scriptname VC_Incant Hidden
{Generated incantations. DESIGN.md section 7.

  code = [school+tier root][element][technique] [hash syllables]     e.g. "kafaza dibi"

How many tag and hash syllables a spell gets depends on the length mode (Shape): by default its
charge time, so a quick firebolt is "ka dibi" and a slow ritual "kafaza dibira".

The alphabet (0.7.0) is the one the built-in recogniser tells apart best (DESIGN.md section 24):
consonants b d f k l r s z, vowels a i u (as in father, machine, rule). The root's consonant is the
school (k l z d r), its vowel the tier (a novice/apprentice, i adept, u expert/master). Element and
technique syllables come from Heart of Magic's catalog when it is installed, else from the
costliest effect's resistance and archetype. The hash comes from the spell's
"Plugin.esp|0xLOCAL" key, so it does not depend on load order; collisions probe onward. Once
assigned, a code is never changed: the table is saved per tag-slot setting under
StorageUtilData/VoiceCasting/ (incantations_v3_t*; older alphabets' tables stay unused).}

; =============================================================================
; tables
; =============================================================================

String Function ElementNames() Global
    Return "none,acid,air,apparition,arcane,armor,blood,construct,creature,daedra,disease,earth,eldritch,fire,flesh,force,frost,health,holy,human,life,light,magicka,metal,nature,necrotic,poison,resistance,shadow,shield,shock,soul,stamina,sun,time,trap,undead,water,weapon"
EndFunction

; one syllable per name, in ElementNames' order. The alphabet has 24 syllables for 39 names, so the
; 23 most common (ElementPriority) have their own and the rest share a kindred one (health and life
; with holy, armor/shield/resistance/metal/weapon with construct, ...)
String Function ElementSyllables() Global
    Return "ba,si,fu,zi,ra,ka,bu,ka,ri,da,di,du,ra,fa,bu,ru,fi,li,li,ri,li,la,ra,ka,du,ku,bi,ka,za,ka,zu,lu,du,sa,zi,ku,ki,su,ka"
EndFunction

; which element names a spell, when it has several
String Function ElementPriority() Global
    Return "fire,frost,shock,poison,acid,water,earth,air,force,necrotic,holy,shadow,sun,light,blood,soul,disease,daedra,undead,construct,creature,apparition,arcane,eldritch,magicka,health,stamina,life,flesh,human,nature,armor,shield,resistance,metal,weapon,trap,time"
EndFunction

String Function TechniqueNames() Global
    Return "none,cloak,control,courage,curing,curse,dispel,fear,frenzy,infuse,pacify,sacrifice,sense,siphon,strengthen,summoning,telekinesis,teleport,transform"
EndFunction

String Function TechniqueSyllables() Global
    Return "ba,ku,ka,bu,li,ki,di,fi,fu,si,la,sa,su,zi,ru,za,ri,da,du"
EndFunction

String Function TechniquePriority() Global
    Return "summoning,teleport,transform,control,curing,siphon,cloak,courage,curse,dispel,fear,frenzy,infuse,pacify,sacrifice,sense,strengthen,telekinesis"
EndFunction

; hash alphabet: eight consonants x three vowels = 24 syllables (SylBase)
String Function HashSyllable(Int aiDigit) Global
    Return StringUtil.GetNthChar("bdfklrsz", aiDigit / 3) + StringUtil.GetNthChar("aiu", aiDigit % 3)
EndFunction

Int Function SylBase() Global
    Return 24
EndFunction

; t and m, the old alteration and illusion roots, were the consonants the recogniser lost most;
; illusion is r, not s: s and z (conjuration) differ only in voicing and NearKey folds them together
String Function SchoolConsonant(String asSchool) Global
    If asSchool == "destruction"
        Return "k"
    ElseIf asSchool == "restoration"
        Return "l"
    ElseIf asSchool == "alteration"
        Return "d"
    ElseIf asSchool == "conjuration"
        Return "z"
    ElseIf asSchool == "illusion"
        Return "r"
    EndIf
    Return ""
EndFunction

; three vowels for five tiers: e and o were the vowels the recogniser confused most
String Function TierVowel(String asTier) Global
    If asTier == "novice" || asTier == "apprentice"
        Return "a"
    ElseIf asTier == "adept"
        Return "i"
    ElseIf asTier == "expert" || asTier == "master"
        Return "u"
    EndIf
    Return ""
EndFunction

String Function TierFromLevel(Int aiLevel) Global
    If aiLevel < 25
        Return "novice"
    ElseIf aiLevel < 50
        Return "apprentice"
    ElseIf aiLevel < 75
        Return "adept"
    ElseIf aiLevel < 100
        Return "expert"
    EndIf
    Return "master"
EndFunction

String Function Lookup(String[] akNames, String[] akSyls, String asName) Global
    Int i = akNames.Find(asName)
    If i < 0
        i = 0 ; none
    EndIf
    Return akSyls[i]
EndFunction

; =============================================================================
; settings and storage
; =============================================================================

; VC_TagSlots: 0-2 = fixed shape with that many tag syllables and one naming length for every
; spell; 3 = shaped by cast time (Shape)
Int Function LengthMode() Global
    Int mode = VC_Cast.GetFloat(0x80C, 3.0) as Int
    If mode < 0
        mode = 0
    ElseIf mode > 3
        mode = 3
    EndIf
    Return mode
EndFunction

; one table per length mode, so switching back restores the old phrases; "v3" is the 0.7.1 alphabet
String Function TableFile() Global
    Return "VoiceCasting/incantations_v3_t" + LengthMode()
EndFunction

; Tag syllables + 10 x the fewest naming syllables. In the cast-time mode, quick combat spells are
; short and slow ones long (charge time from the spell):
;   <= 0.5 s  3 syllables: root + 2 naming                    ka dibi
;   <= 1.0 s  4: root + element + 2                           kafa dibi
;   <= 2.0 s  5: root + element + technique + 2               kafaza dibi
;   longer    6: root + element + technique + 3               kafaza dibira
; Fixed modes size their naming length across the whole table instead (minimum 1).
Int Function Shape(Spell akSpell, Int aiMode) Global
    If aiMode < 3
        Return aiMode + 10
    EndIf
    Float t = akSpell.GetCastTime()
    If t <= 0.5
        Return 20
    ElseIf t <= 1.0
        Return 21
    ElseIf t <= 2.0
        Return 22
    EndIf
    Return 32
EndFunction

; Fewest naming syllables (at least aiMin) that keep a group of aiCount at most half full. Full is
; counted in near-keys, not raw codes: z and s fold together (NearKey), so n syllables give 21^n
; distinct codes, not 24^n. A crowded group gets one syllable more for all its spells: with three
; syllables (root + 2) a group holds 220 spells, with four 4630, so a few thousand spells only
; lengthen the busiest groups.
Int Function GroupLen(Int aiCount, Int aiMin) Global
    Int n = aiMin
    Int space = PowNear(n)
    While aiCount * 2 > space
        n += 1
        space *= 21
    EndWhile
    Return n
EndFunction

; 21 to the n: the hash words of n syllables that stay apart after NearKey's folding
Int Function PowNear(Int n) Global
    Int p = 1
    While n > 0
        p *= 21
        n -= 1
    EndWhile
    Return p
EndFunction

; naming length for one spell: the table-wide length in fixed modes, else its own minimum or
; more when its group is crowded
Int Function NameLen(String asFile, Int aiMode, String asMeaning, Int aiMin) Global
    If aiMode < 3
        Return JsonUtil.GetIntValue(asFile, "meta.hashLen", 2)
    EndIf
    Int n = GroupLen(JsonUtil.GetIntValue(asFile, "g|" + asMeaning), 2)
    If n < aiMin
        n = aiMin
    EndIf
    Return n
EndFunction

; 0.8.0: VoiceCasting.dll builds and keeps the table (one file per plugin under
; SKSE/Plugins/VoiceCasting/Incantations/, outside any save; see incant.h). The JsonUtil table below
; is only the fallback without the DLL.
Bool Function HasDll() Global
    Return SKSE.GetPluginVersion("VoiceCasting") > 0
EndFunction

Bool Function IsBuilt() Global
    If HasDll()
        Return VoiceCastingNative.TableSize() > 0
    EndIf
    Return JsonUtil.GetIntValue(TableFile(), "meta.built") == 1
EndFunction

String Function Code(Spell akSpell) Global
    If HasDll()
        Return VoiceCastingNative.CodeOf(akSpell)
    EndIf
    Return JsonUtil.GetStringValue(TableFile(), "k|" + SpellKey(akSpell))
EndFunction

; =============================================================================
; keys and hashing
; =============================================================================

String Function Hex6(Int aiValue) Global
    String digits = "0123456789ABCDEF"
    String out = ""
    Int i = 0
    While i < 6
        out += StringUtil.GetNthChar(digits, Math.LogicalAnd(Math.RightShift(aiValue, 20 - i * 4), 15))
        i += 1
    EndWhile
    Return out
EndFunction

; "Plugin.esp|0xLOCAL", the same key format as Heart of Magic's catalog
String Function SpellKey(Spell akSpell) Global
    Int id = akSpell.GetFormID()
    Int local
    If Math.LogicalAnd(Math.RightShift(id, 24), 255) == 254
        local = Math.LogicalAnd(id, 4095) ; light plugin
    Else
        local = Math.LogicalAnd(id, 16777215)
    EndIf
    Return PO3_SKSEFunctions.GetFormModName(akSpell, false) + "|0x" + Hex6(local)
EndFunction

; polynomial hash on the uppercased key; the modulus keeps h * 31 under 2^31
Int Function Hash(String asKey) Global
    Int h = 0
    Int n = StringUtil.GetLength(asKey)
    Int i = 0
    While i < n
        Int c = StringUtil.AsOrd(StringUtil.GetNthChar(asKey, i))
        If c >= 97 && c <= 122
            c -= 32
        EndIf
        h = (h * 31 + c) % 16777213
        i += 1
    EndWhile
    Return h
EndFunction

; SylBase() to the n: how many hash words n syllables can spell
Int Function PowSyl(Int n) Global
    Int p = 1
    While n > 0
        p *= SylBase()
        n -= 1
    EndWhile
    Return p
EndFunction

String Function HashWord(Int aiIndex, Int n) Global
    String out = ""
    Int place = PowSyl(n - 1)
    While place > 0
        out += HashSyllable(aiIndex / place)
        aiIndex = aiIndex % place
        place /= SylBase()
    EndWhile
    Return out
EndFunction

; Codes that share a near-key count as taken. With the old five vowels this also folded e~i and
; o~u; the three vowels left are ones the recogniser keeps apart, so it is now just the matcher's
; syllable form (which still folds a few consonant pairs, z~s among them).
String Function NearKey(String asCode) Global
    Return VC_Matcher.Syllabify(asCode)
EndFunction

; =============================================================================
; tags
; =============================================================================

; The highest-priority tag in the entry's list (a spell has only a handful, so walk those, not
; the priority list). With abPreferMgef, a tag sourced from the spell's own effect ("mgef" in
; elementSources) beats any tag inferred from elsewhere.
String Function PrimaryTag(Int aiEntry, String asListKey, String[] akPriority, Bool abPreferMgef) Global
    Int arr = JMap.getObj(aiEntry, asListKey)
    Int n = 0
    If arr
        n = JArray.count(arr)
    EndIf
    If n == 0
        Return "none"
    EndIf
    Int sources = 0
    If abPreferMgef
        sources = JMap.getObj(aiEntry, "elementSources")
    EndIf
    String best = ""
    Int bestRank = 999999
    Int i = 0
    While i < n
        String tag = JArray.getStr(arr, i)
        Int rank = akPriority.Find(tag)
        If rank < 0
            rank = 1000
        EndIf
        If sources && JMap.getStr(sources, tag) != "mgef"
            rank += 10000
        EndIf
        If rank < bestRank
            bestRank = rank
            best = tag
        EndIf
        i += 1
    EndWhile
    Return best
EndFunction

String Function FallbackElement(MagicEffect akEffect) Global
    String resist = akEffect.GetResistance()
    If resist == "FireResist"
        Return "fire"
    ElseIf resist == "FrostResist"
        Return "frost"
    ElseIf resist == "ElectricResist"
        Return "shock"
    ElseIf resist == "PoisonResist"
        Return "poison"
    ElseIf resist == "DiseaseResist"
        Return "disease"
    EndIf
    Return "none"
EndFunction

String Function FallbackTechnique(MagicEffect akEffect) Global
    String a = PO3_SKSEFunctions.GetEffectArchetypeAsString(akEffect)
    If a == "SummonCreature" || a == "Reanimate"
        Return "summoning"
    ElseIf a == "CureDisease" || a == "CurePoison" || a == "CureParalysis"
        Return "curing"
    ElseIf a == "Dispel"
        Return "dispel"
    ElseIf a == "Frenzy"
        Return "frenzy"
    ElseIf a == "Calm"
        Return "pacify"
    ElseIf a == "Demoralize" || a == "TurnUndead"
        Return "fear"
    ElseIf a == "Rally"
        Return "courage"
    ElseIf a == "Telekinesis"
        Return "telekinesis"
    ElseIf a == "Cloak"
        Return "cloak"
    ElseIf a == "Absorb"
        Return "siphon"
    ElseIf a == "Paralysis" || a == "CommandSummoned"
        Return "control"
    EndIf
    Return "none"
EndFunction

; Heart of Magic's catalog, or 0 when it or JContainers is missing. Caller releases it.
Int Function LoadCatalog() Global
    If SKSE.GetPluginVersion("JContainers64") <= 0
        Return 0
    EndIf
    Int root = JValue.readFromFile("Data/SKSE/Plugins/SpellLearning/spell_catalog.json")
    If !root
        Return 0
    EndIf
    JValue.retain(root, "VoiceCasting")
    Return root
EndFunction

; "" when the spell has no school (no root consonant): such spells answer to their name only
String Function MeaningWord(Spell akSpell, String asKey, Int aiSpellsMap, Int aiSlots, String[] akElemNames, String[] akElemSyls, String[] akElemPriority, String[] akTechNames, String[] akTechSyls, String[] akTechPriority) Global
    MagicEffect mfx = akSpell.GetNthEffectMagicEffect(akSpell.GetCostliestEffectIndex())
    If !mfx
        Return ""
    EndIf
    String school = ""
    String tier = ""
    String elem = ""
    String tech = ""
    Int entry = 0
    If aiSpellsMap
        entry = JMap.getObj(aiSpellsMap, asKey)
    EndIf
    If entry
        school = JMap.getStr(entry, "school")
        tier = JMap.getStr(entry, "tier")
        elem = PrimaryTag(entry, "elements", akElemPriority, true)
        tech = PrimaryTag(entry, "techniques", akTechPriority, false)
    EndIf
    If SchoolConsonant(school) == ""
        school = mfx.GetAssociatedSkill()
    EndIf
    If TierVowel(tier) == ""
        tier = TierFromLevel(mfx.GetSkillLevel())
    EndIf
    If !entry
        elem = FallbackElement(mfx)
        tech = FallbackTechnique(mfx)
    EndIf
    String root = SchoolConsonant(school)
    If root == ""
        Return ""
    EndIf
    String word = root + TierVowel(tier)
    If aiSlots >= 1
        word += Lookup(akElemNames, akElemSyls, elem)
    EndIf
    If aiSlots >= 2
        word += Lookup(akTechNames, akTechSyls, tech)
    EndIf
    Return word
EndFunction

; =============================================================================
; assignment
; =============================================================================

; first free slot for this key in its group, probing past taken and near-taken codes
String Function Assign(String asFile, String asKey, String asMeaning, Int aiHashLen) Global
    Int space = PowSyl(aiHashLen)
    Int idx = Hash(asKey) % space
    Int tries = 0
    While tries < space
        String code = asMeaning + " " + HashWord(idx, aiHashLen)
        String near = NearKey(code)
        If JsonUtil.GetStringValue(asFile, "c|" + near) == ""
            JsonUtil.SetStringValue(asFile, "c|" + near, asKey)
            JsonUtil.SetStringValue(asFile, "k|" + asKey, code)
            Return code
        EndIf
        idx = (idx + 7919) % space
        tries += 1
    EndWhile
    Return ""
EndFunction

; A known spell the first pass never saw (quest and perk grants): assigned on sight, without
; Heart of Magic tags (parsing the catalog for one spell is too slow).
String Function GetOrAssign(Spell akSpell) Global
    If HasDll()
        Return VoiceCastingNative.CodeOf(akSpell) ; the DLL gives one on sight, with tags
    EndIf
    String file = TableFile()
    String spellKey = SpellKey(akSpell)
    String code = JsonUtil.GetStringValue(file, "k|" + spellKey)
    If code != "" || JsonUtil.GetIntValue(file, "meta.built") != 1
        Return code
    EndIf
    Int mode = LengthMode()
    Int shape = Shape(akSpell, mode)
    String meaning = MeaningWord(akSpell, spellKey, 0, shape % 10, StringUtil.Split(ElementNames(), ","), StringUtil.Split(ElementSyllables(), ","), StringUtil.Split(ElementPriority(), ","), StringUtil.Split(TechniqueNames(), ","), StringUtil.Split(TechniqueSyllables(), ","), StringUtil.Split(TechniquePriority(), ","))
    If meaning == ""
        Return ""
    EndIf
    Int n = NameLen(file, mode, meaning, shape / 10)
    code = Assign(file, spellKey, meaning, n)
    If code != ""
        JsonUtil.AdjustIntValue(file, "meta.len" + (StringUtil.GetLength(meaning) / 2 + n), 1)
    EndIf
    JsonUtil.Save(file)
    Return code
EndFunction

; The first pass (and later top-ups). On a fresh table it counts the groups and sizes the naming
; syllables: table-wide in fixed modes, per group in the cast-time mode, always the fewest that
; keep a group at most half full. Later runs only add spells that have no code yet.
; Long: call it from a thread nothing else waits on (VC_PlayerAlias).
Function BuildAll(Bool abForce) Global
    If HasDll()
        ; well under a second in the DLL: adds the player's spells to what was built at startup
        Bool before = VoiceCastingNative.TableSize() > 0
        Int total = VoiceCastingNative.BuildTable(LengthMode(), abForce)
        If abForce || !before
            Debug.Notification("Voice Casting: " + total + " incantations ready")
        EndIf
        Return
    EndIf
    String file = TableFile()
    Int mode = LengthMode()
    Spell[] pool = PO3_SKSEFunctions.GetAllSpells(None, true)
    Int total = pool.Length
    If !abForce && JsonUtil.GetIntValue(file, "meta.built") == 1 && JsonUtil.GetIntValue(file, "meta.pool") == total
        Return
    EndIf
    If abForce
        JsonUtil.ClearAll(file)
    EndIf

    String[] elemNames = StringUtil.Split(ElementNames(), ",")
    String[] elemSyls = StringUtil.Split(ElementSyllables(), ",")
    String[] elemPriority = StringUtil.Split(ElementPriority(), ",")
    String[] techNames = StringUtil.Split(TechniqueNames(), ",")
    String[] techSyls = StringUtil.Split(TechniqueSyllables(), ",")
    String[] techPriority = StringUtil.Split(TechniquePriority(), ",")

    Int catalog = LoadCatalog()
    Int spellsMap = 0
    If catalog
        spellsMap = JMap.getObj(catalog, "spells")
    EndIf
    ; fixed-mode tables from 0.2.x carry meta.hashLen but no meta.sized
    Bool fresh = JsonUtil.GetIntValue(file, "meta.sized") != 1 && JsonUtil.GetIntValue(file, "meta.hashLen") <= 0
    Debug.Notification("Voice Casting: reading " + total + " spells...")
    Beat()

    ; pass 1: meaning words and shapes, and group sizes on a fresh table
    String[] keys = PapyrusUtil.StringArray(total)
    String[] meanings = PapyrusUtil.StringArray(total)
    Int[] minLens = PapyrusUtil.IntArray(total)
    Int maxGroup = 0
    Int i = 0
    While i < total
        Spell s = pool[i]
        If s && PO3_SKSEFunctions.GetSpellType(s) == 0
            Int shape = Shape(s, mode)
            minLens[i] = shape / 10
            keys[i] = SpellKey(s)
            meanings[i] = MeaningWord(s, keys[i], spellsMap, shape % 10, elemNames, elemSyls, elemPriority, techNames, techSyls, techPriority)
            If fresh && meanings[i] != ""
                Int size = JsonUtil.AdjustIntValue(file, "g|" + meanings[i], 1)
                If size > maxGroup
                    maxGroup = size
                EndIf
            EndIf
        EndIf
        If i % 50 == 0
            Beat()
        EndIf
        i += 1
    EndWhile

    If fresh
        If mode < 3
            JsonUtil.SetIntValue(file, "meta.hashLen", GroupLen(maxGroup, 1))
        EndIf
        JsonUtil.SetIntValue(file, "meta.version", 2)
        JsonUtil.SetIntValue(file, "meta.sized", 1)
        JsonUtil.SetIntValue(file, "meta.mode", mode)
        JsonUtil.SetIntValue(file, "meta.maxGroup", maxGroup)
        JsonUtil.SetIntValue(file, "meta.catalog", (catalog != 0) as Int)
    EndIf

    ; pass 2: codes for every spell that has none
    Int added = 0
    i = 0
    While i < total
        If meanings[i] != "" && JsonUtil.GetStringValue(file, "k|" + keys[i]) == ""
            Int n = NameLen(file, mode, meanings[i], minLens[i])
            If Assign(file, keys[i], meanings[i], n) != ""
                added += 1
                JsonUtil.AdjustIntValue(file, "meta.len" + (StringUtil.GetLength(meanings[i]) / 2 + n), 1)
            EndIf
        EndIf
        If i % 50 == 0
            Beat()
        EndIf
        If i % 400 == 399
            Debug.Notification("Voice Casting: incantations " + (i + 1) + " / " + total)
        EndIf
        i += 1
    EndWhile

    JsonUtil.SetIntValue(file, "meta.built", 1)
    JsonUtil.SetIntValue(file, "meta.pool", total)
    JsonUtil.AdjustIntValue(file, "meta.codes", added)
    JsonUtil.Save(file)
    If catalog
        JValue.release(catalog)
    EndIf
    If fresh && mode < 3
        Debug.Notification("Voice Casting: " + added + " incantations, " + (JsonUtil.GetIntValue(file, "meta.hashLen") + 1 + mode) + " syllables each (largest group " + maxGroup + ")")
    ElseIf fresh
        Debug.Notification("Voice Casting: " + added + " incantations, 3 to 6 syllables by cast time")
    ElseIf added > 0
        Debug.Notification("Voice Casting: " + added + " new incantations")
    EndIf
EndFunction

; the build's heartbeat, in real hours played (Game.GetRealHoursPassed, kept in the save): lets a
; new build tell a running one from one whose thread was lost (VC_PlayerAlias.OnUpdate)
Function Beat() Global
    StorageUtil.SetFloatValue(None, "VC_BuildBeat", Game.GetRealHoursPassed())
EndFunction

Float Function LastBeat() Global
    Return StorageUtil.GetFloatValue(None, "VC_BuildBeat", -100.0)
EndFunction
