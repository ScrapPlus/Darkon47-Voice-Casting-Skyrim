Scriptname VC_Matcher Hidden
{Turns a speech-to-text line into something comparable with spell names and incantations, and
scores the known spells against it. Pure functions; no state. DESIGN.md section 6.

Syllable strings are two characters per syllable: a consonant class (K D F S M B L R, or _ for a
bare vowel) followed by a vowel (a e i o u). "Ka fay moo", "Kafemu" and "Caffe Mu" all come out
as "KaFeMu".

A transcript is capped at 63 syllables / letters per compare (fixed 64-slot DP rows).}

; =============================================================================
; characters
; =============================================================================

; lowercase ASCII code of every character; anything that isn't a letter becomes 32 (a space)
Int[] Function Codes(String asText) Global
    Int n = StringUtil.GetLength(asText)
    If n > 200
        n = 200
    EndIf
    Int[] out = PapyrusUtil.IntArray(n)
    Int i = 0
    While i < n
        Int c = StringUtil.AsOrd(StringUtil.GetNthChar(asText, i))
        If c >= 65 && c <= 90
            c += 32
        EndIf
        If c < 97 || c > 122
            c = 32
        EndIf
        out[i] = c
        i += 1
    EndWhile
    Return out
EndFunction

Bool Function IsVowelCode(Int c) Global
    Return c == 97 || c == 101 || c == 105 || c == 111 || c == 117
EndFunction

; consonant class for a single letter code, "" for letters that carry no consonant (h w y)
String Function ConsonantClass(Int c) Global
    If c == 107 || c == 99 || c == 113 || c == 103 || c == 106 || c == 120 ; k c q g j x
        Return "K"
    ElseIf c == 116 || c == 100 ; t d
        Return "D"
    ElseIf c == 102 || c == 118 ; f v
        Return "F"
    ElseIf c == 115 || c == 122 ; s z
        Return "S"
    ElseIf c == 109 || c == 110 ; m n
        Return "M"
    ElseIf c == 98 || c == 112 ; b p
        Return "B"
    ElseIf c == 108
        Return "L"
    ElseIf c == 114
        Return "R"
    EndIf
    Return ""
EndFunction

; =============================================================================
; syllables
; =============================================================================

; English spelling -> CV syllable string. Word boundaries are ignored; a consonant with no vowel
; after it is dropped; a consonant cluster keeps its last consonant.
String Function Syllabify(String asText) Global
    Int[] c = Codes(asText)
    Int n = c.Length
    String out = ""
    String pending = "_"
    Int count = 0
    Int i = 0
    While i < n && count < 64
        Int ch = c[i]
        Int nx = 32
        If i + 1 < n
            nx = c[i + 1]
        EndIf
        If ch == 32
            ; word boundary: keep the pending consonant ("ka f emu" still reads KaFeMu)
        ElseIf IsVowelCode(ch) || (ch == 121 && pending != "_" && !IsVowelCode(nx))
            String v
            If ch == 97 ; a
                v = "a"
                If nx == 104 ; ah
                    i += 1
                ElseIf nx == 121 || nx == 105 ; ay ai
                    v = "e"
                    i += 1
                EndIf
            ElseIf ch == 101 ; e
                v = "e"
                If nx == 101 || nx == 97 ; ee ea
                    v = "i"
                    i += 1
                ElseIf nx == 105 || nx == 121 || nx == 104 ; ei ey eh
                    i += 1
                ElseIf nx == 119 ; ew
                    v = "u"
                    i += 1
                EndIf
            ElseIf ch == 105 ; i
                v = "i"
                If nx == 101 ; ie
                    i += 1
                EndIf
            ElseIf ch == 111 ; o
                v = "o"
                If nx == 111 || nx == 117 ; oo ou
                    v = "u"
                    i += 1
                ElseIf nx == 104 || nx == 97 || nx == 101 || nx == 119 ; oh oa oe ow
                    i += 1
                EndIf
            ElseIf ch == 117 ; u
                v = "u"
                If nx == 101 ; ue
                    i += 1
                EndIf
            Else ; y as a vowel
                v = "i"
            EndIf
            out += pending + v
            pending = "_"
            count += 1
        Else
            String k = ""
            If ch == 112 && nx == 104 ; ph
                k = "F"
                i += 1
            ElseIf (ch == 99 && nx == 107) || (ch == 99 && nx == 104) ; ck ch
                k = "K"
                i += 1
            ElseIf ch == 113 && nx == 117 ; qu
                k = "K"
                i += 1
            ElseIf ch == 116 && nx == 104 ; th
                k = "D"
                i += 1
            ElseIf ch == 115 && nx == 104 ; sh
                k = "S"
                i += 1
            Else
                k = ConsonantClass(ch)
            EndIf
            If k != ""
                pending = k
            EndIf
        EndIf
        i += 1
    EndWhile
    Return out
EndFunction

; split a syllable string into one entry per syllable
String[] Function SplitSyllables(String asSyl) Global
    Int n = StringUtil.GetLength(asSyl) / 2
    String[] out = PapyrusUtil.StringArray(n)
    Int i = 0
    While i < n
        out[i] = StringUtil.Substring(asSyl, i * 2, 2)
        i += 1
    EndWhile
    Return out
EndFunction

; e~i and o~u are the drift STT shows most, so they cost less than any other change
Float Function SyllableCost(String a, String b) Global
    If a == b
        Return 0.0
    EndIf
    String ac = StringUtil.GetNthChar(a, 0)
    String av = StringUtil.GetNthChar(a, 1)
    String bc = StringUtil.GetNthChar(b, 0)
    String bv = StringUtil.GetNthChar(b, 1)
    Float cost = 0.0
    If ac != bc
        cost += 0.6
    EndIf
    If av != bv
        If (av == "e" && bv == "i") || (av == "i" && bv == "e") || (av == "o" && bv == "u") || (av == "u" && bv == "o")
            cost += 0.3
        Else
            cost += 0.6
        EndIf
    EndIf
    If cost > 1.0
        cost = 1.0
    EndIf
    Return cost
EndFunction

; weighted edit distance of a candidate's syllables against the transcript, free to skip any
; transcript syllables before and after it ("by the gods, Kafemu Dobi!" still matches)
Float Function SyllableDistance(String asCandidate, String[] akHeard) Global
    Int m = StringUtil.GetLength(asCandidate) / 2
    Int n = akHeard.Length
    If n > 63
        n = 63
    EndIf
    Float[] prev = new Float[64]
    Float[] cur = new Float[64]
    Int j = 0
    While j <= n
        prev[j] = 0.0
        j += 1
    EndWhile
    Int i = 1
    While i <= m
        String syl = StringUtil.Substring(asCandidate, (i - 1) * 2, 2)
        cur[0] = i as Float
        j = 1
        While j <= n
            Float best = prev[j - 1] + SyllableCost(syl, akHeard[j - 1])
            Float del = prev[j] + 1.0
            Float ins = cur[j - 1] + 1.0
            If del < best
                best = del
            EndIf
            If ins < best
                best = ins
            EndIf
            cur[j] = best
            j += 1
        EndWhile
        Float[] swap = prev
        prev = cur
        cur = swap
        i += 1
    EndWhile
    Float result = prev[0]
    j = 1
    While j <= n
        If prev[j] < result
            result = prev[j]
        EndIf
        j += 1
    EndWhile
    Return result
EndFunction

; =============================================================================
; names
; =============================================================================

Bool Function IsFiller(String asWord) Global
    Return asWord == "cast" || asWord == "i" || asWord == "invoke" || asWord == "um" || asWord == "uh" || asWord == "the" || asWord == "spell" || asWord == "please"
EndFunction

; letters only, no spaces, filler words dropped: "I cast fire bolt." -> "firebolt"
String Function NameLetters(String asText, Bool abDropFiller) Global
    Int[] c = Codes(asText)
    String alpha = "abcdefghijklmnopqrstuvwxyz"
    String out = ""
    String word = ""
    Int i = 0
    While i <= c.Length
        Int ch = 32
        If i < c.Length
            ch = c[i]
        EndIf
        If ch == 32
            If word != "" && !(abDropFiller && IsFiller(word))
                out += word
            EndIf
            word = ""
        Else
            word += StringUtil.GetNthChar(alpha, ch - 97)
        EndIf
        i += 1
    EndWhile
    Return out
EndFunction

String[] Function SplitChars(String asText) Global
    Int n = StringUtil.GetLength(asText)
    If n > 63
        n = 63
    EndIf
    String[] out = PapyrusUtil.StringArray(n)
    Int i = 0
    While i < n
        out[i] = StringUtil.GetNthChar(asText, i)
        i += 1
    EndWhile
    Return out
EndFunction

; plain edit distance in letters, banded: anything further than aiLimit comes back as aiLimit + 1
Int Function NameDistance(String asCandidate, String[] akHeard, Int aiLimit) Global
    Int m = StringUtil.GetLength(asCandidate)
    Int n = akHeard.Length
    If m > 63
        m = 63
    EndIf
    Int diff = m - n
    If diff < 0
        diff = -diff
    EndIf
    If diff > aiLimit
        Return aiLimit + 1
    EndIf
    Int[] prev = new Int[64]
    Int[] cur = new Int[64]
    Int j = 0
    While j <= n
        prev[j] = j
        j += 1
    EndWhile
    Int i = 1
    While i <= m
        String ch = StringUtil.GetNthChar(asCandidate, i - 1)
        cur[0] = i
        Int rowMin = i
        j = 1
        While j <= n
            Int best = prev[j - 1]
            If ch != akHeard[j - 1]
                best += 1
            EndIf
            If prev[j] + 1 < best
                best = prev[j] + 1
            EndIf
            If cur[j - 1] + 1 < best
                best = cur[j - 1] + 1
            EndIf
            cur[j] = best
            If best < rowMin
                rowMin = best
            EndIf
            j += 1
        EndWhile
        If rowMin > aiLimit
            Return aiLimit + 1
        EndIf
        Int[] swap = prev
        prev = cur
        cur = swap
        i += 1
    EndWhile
    If prev[n] > aiLimit
        Return aiLimit + 1
    EndIf
    Return prev[n]
EndFunction

; =============================================================================
; best match
; =============================================================================

; Scores every candidate and returns "index|source|distance|runnerUp" for the winner, or
; "-1|<best guess index>|<runner-up index>" when nothing clears the threshold and margin.
; Sources: "name", "incant". Candidate arrays are parallel; an empty entry skips that source.
String Function BestMatch(String asHeard, String[] akNames, String[] akIncantSyl, Int aiCount, Bool abNames, Bool abIncant) Global
    Int bestIdx = -1
    Float bestRatio = 99.0
    String bestSource = ""
    Float bestDist = 0.0
    Int guessIdx = -1
    Int runnerIdx = -1

    ; names: whole-utterance compare after filler words are dropped
    If abNames
        String heardName = NameLetters(asHeard, true)
        String[] heardChars = SplitChars(heardName)
        Int limit = heardChars.Length / 5
        If limit < 1
            limit = 1
        EndIf
        Int nb = 999
        Int nbIdx = -1
        Int nr = 999
        Int nrIdx = -1
        Int i = 0
        While i < aiCount
            If akNames[i] != ""
                Int d = NameDistance(akNames[i], heardChars, limit + 1)
                If d < nb
                    nr = nb
                    nrIdx = nbIdx
                    nb = d
                    nbIdx = i
                ElseIf d < nr
                    nr = d
                    nrIdx = i
                EndIf
            EndIf
            i += 1
        EndWhile
        If nbIdx >= 0
            guessIdx = nbIdx
            runnerIdx = nrIdx
            If nb <= limit && nr - nb >= 1
                Float ratio = (nb as Float) / (StringUtil.GetLength(akNames[nbIdx]) as Float)
                bestIdx = nbIdx
                bestRatio = ratio
                bestSource = "name"
                bestDist = nb as Float
            EndIf
        EndIf
    EndIf

    ; incantations: syllable compare, free to skip extra words around the phrase
    If abIncant
        String[] heardSyl = SplitSyllables(Syllabify(asHeard))
        If heardSyl.Length > 0
            Float ib = 99.0
            Int ibIdx = -1
            Float ir = 99.0
            Int irIdx = -1
            Int i = 0
            While i < aiCount
                If akIncantSyl[i] != ""
                    Float d = SyllableDistance(akIncantSyl[i], heardSyl)
                    If d < ib
                        ir = ib
                        irIdx = ibIdx
                        ib = d
                        ibIdx = i
                    ElseIf d < ir
                        ir = d
                        irIdx = i
                    EndIf
                EndIf
                i += 1
            EndWhile
            If ibIdx >= 0
                Float len = (StringUtil.GetLength(akIncantSyl[ibIdx]) / 2) as Float
                Float limitI = len * 0.25
                If limitI < 1.0
                    limitI = 1.0
                EndIf
                If ib <= limitI && ir - ib >= 1.0
                    Float ratio = ib / len
                    If ratio < bestRatio
                        bestIdx = ibIdx
                        bestRatio = ratio
                        bestSource = "incant"
                        bestDist = ib
                    EndIf
                ElseIf bestIdx < 0 && (guessIdx < 0 || ib / len < 0.5)
                    guessIdx = ibIdx
                    runnerIdx = irIdx
                EndIf
            EndIf
        EndIf
    EndIf

    If bestIdx >= 0
        Return bestIdx + "|" + bestSource + "|" + bestDist
    EndIf
    Return "-1|" + guessIdx + "|" + runnerIdx
EndFunction

; An incantation spelled for an English reader, one syllable per word, so a recogniser that
; only knows English spelling (Windows speech, as Dragonborn Speaks Naturally uses) says it the
; way the pronunciation guide means: "kafemu dobi" -> "kah feh moo doh bee".
String Function Respell(String asCode) Global
    Int[] c = Codes(asCode)
    String alpha = "abcdefghijklmnopqrstuvwxyz"
    String out = ""
    Int i = 0
    While i < c.Length
        Int ch = c[i]
        If ch == 97
            out += "ah "
        ElseIf ch == 101
            out += "eh "
        ElseIf ch == 105
            out += "ee "
        ElseIf ch == 111
            out += "oh "
        ElseIf ch == 117
            out += "oo "
        ElseIf ch != 32
            out += StringUtil.GetNthChar(alpha, ch - 97)
        EndIf
        i += 1
    EndWhile
    Int n = StringUtil.GetLength(out)
    If n > 0
        out = StringUtil.Substring(out, 0, n - 1)
    EndIf
    Return out
EndFunction
