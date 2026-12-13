# Voice Casting changelog: 0.8.5 to 0.18.1

## 0.18.1
- **Built on the MIT CommonLibSSE NG,** pinned at its last MIT release (later ones are GPL). Each
  zip carries CommonLibSSE NG's MIT notice, in SKSE\Plugins\VoiceCasting\Licenses.

## 0.18.0
- **When a broken word sets off a mishap** (Spell Runes page): two new choices.
  - *A mishap doesn't stop the spell:* if the words still make a whole spell, it casts, and the
    mishap from the broken word follows.
  - *A mishap the moment a word breaks:* the mishap goes off as the rune breaks, not at the end of
    the phrase. A phrase that is broken past saving then fails quietly, as the mishap already
    happened. With no spell known yet, these mishaps cost a nominal 25 magicka.
- **Finished spells' runes can still be broken** (Spell Runes page, off by default). The runes of
  a spell you just cast stay hittable while they show; one that breaks sets off a mishap.
- **A colour picker for colour settings.** Click the swatch for a shade square, a hue bar and
  ready colours. The swatch follows the hex as you type it; the colour is kept on release, at
  Enter, or a moment after you stop typing.
- **The runes use the same lettering choices as Metamagic's on-screen words:** Normal, Bold,
  Dragon, Daedric, Falmer, Dwemer, Mage, Handwritten, Book, and a font of your own. Falmer and
  Dwemer letters are new. Each lettering can use your own font file (page/fonts/README.txt).
  An old choice carries over.

## 0.17.0
- **Kept runes can be broken.** The runes kept up (recitation lines read, Metamagic words held)
  are hurt like the words you are saying, by the same rules (Which word takes it, the shared
  pool ...), and keep the wounds they took while you said them. A recitation line whose rune
  breaks is no longer read; a held Metamagic word whose rune breaks is lost from the next cast.
- **Let a phrase sit part way** (Spell Runes page, on by default). Stop part way through a phrase
  ("Psyche" of "Psyche Blast" and "Psyche Hammer", or an incantation's first syllables) and its
  runes wait, 6 seconds by default; finish it with the next thing you say ("Blast"). The
  prediction overlay shows where you stopped. A rune that breaks while it waits breaks the spell;
  saying something else lets it go. Works without the runes too.

## 0.16.0
- **Spell Runes keep your words up until they are used.** The lines of a recitation you have read,
  and Metamagic words said on their own, stay on the circle (before the words you say next) until
  the spell that uses them is cast, or they lapse. More runes than a turn holds close up to share
  the circle. "Keep words up until they are used" on the Spell Runes page (on by default).
- **An opener for Spell Prediction.** Say "show me the words" (your own phrase, on the Spell
  Prediction page) and the overlay comes up at the start: the first syllables and words of your
  spells, shouts and powers, the Metamagic words, and the first (or next) line of each recitation.
  It stays 8 seconds (a setting), or until the next phrase you say is over. Heard like a command
  phrase, so the MCM's Command certainty applies.

## 0.15.1
- **Spell Prediction keeps its place in a recitation.** A misheard word no longer throws the view
  back to the spell tree or to another line: it moves on only when it hears the next word of the
  line (or the one after, when one was misheard or skipped), and ignores anything else. It stays
  through pauses between phrases, and lets go once the recitation is read, after 30 seconds with
  no fitting word. A spell you cast in between shows as usual.

## 0.15.0
- **Fixed: the settings page's drop-down menus** (Spell Runes' Script, Damage is, Skill, Which word
  takes it; Spell Prediction's Show it) always showed their first choice, so a change looked as if
  it hadn't happened. They show what is set now.
- **Spell Runes on by default, and words breakable by default**, with weaker words (toughness 5 +
  0.25 per skill point) and "A shared pool" taking the damage. A Runes.json from 0.13/0.14 still
  on the old defaults takes the new ones; settings you changed stay.
- **The runes form a circle around you** as you speak: each word takes its place on a slowly
  turning ring at chest height, nearer ones larger. Size, height, turning speed and how many runes
  a turn holds are settings; "A line over your head" is the old look.
- **Which word takes it: Where you are hit.** The rune of the circle nearest the side a hit came
  from takes it.
- **Armor doesn't protect the runes (option).** A weapon or arrow hit counts at its full strength,
  before armor and blocking; you are still protected.
- **Skill** for toughness can be one school of your choice or the five schools added up, besides
  the best and the average.
- **A word's toughness can be 0 or less:** words then break as they are said, until your skill
  makes up for it. A way to keep voice casting for the skilled.
- **Oblivion script:** Daedric-style letters, or a Daedric font of your own (fonts/daedric.ttf,
  .otf, .woff or .woff2).
- **Add-ons page:** only add-ons are listed (Spell Runes counts as one). Chosen Shouts and Powers
  is on the Shouts and Powers tab, Spell Prediction has a tab of its own.
- For add-on authors (API): **SetMishapDescription** gives a mishap its text on the Spell Runes
  page; **AddMcmHelperPage** (Papyrus) shows an MCM Helper mod's settings on the Add-ons page,
  saved through MCM Helper. Wanton Words 0.4.0 and Silenced 0.2.0 use both.

## 0.14.0
- **Mishaps know what was intended.** A cast whose broken runes leave nothing castable is now
  measured before its mishap is picked: the magicka that went into it (the cost, times the
  modifier words meant), the spell's difficulty (its skill level, plus 15 per modifier word, plus
  what Metamagic adds for costly words), how many of the phrase's words broke, and how far the
  spell was beyond your skill. Together they give a severity from 0 to 2 (under 0.35 minor, 0.75
  and over severe), written to the log with each mishap.
- For mishap mods (API): a mishap can be limited to a range of severity (SetMishapSeverity), and
  the "mishap" event and VoiceCasting_Mishap now carry magicka, difficulty, severity, wordsBroken,
  wordsTotal, modifiers and skill. GetMishapFloat / GetMishapString read the last mishap's values.
  A new "mishapmeasure" event lets a mod raise the magicka or difficulty of its own words.
- **Blocked casting (API).** BlockCasting(owner, block, reason): while any mod blocks, the voice
  casts nothing (spells, shouts, powers) and you are told why. For gags, defeat and the like (see
  the Voice Casting - Silenced add-on). Script Cast() still works.
- Metamagic 1.4.0: "dupla", a dual cast for those with the school's Dual Casting perk.

## 0.13.0
- **Spell Runes (optional).** While you speak, each word heard hangs in the air over your head as a
  rune. The words that can still come are shown ahead of them in translucent grey: the rest of a
  recitation's line, or a spell's once only one phrase can follow what you've said. Choose the
  script: plain letters, dragon claw marks, mage glyphs, or a font of your own (drop custom.ttf,
  .otf, .woff or .woff2 into the overlay's fonts folder). Colours, size, opacity, height over your
  head and a first-person position are all settings. It needs Magelight UI or Prisma UI, like the
  prediction overlay. Turn it on from the new **Spell Runes** page (MCM: Add-ons).
- **Words can be broken (optional, off by default).** With "Words can be broken" on, damage you take
  while speaking lands on the runes, and a word whose rune breaks is gone from the cast.
  - Damage is: the health you lose, a fixed amount per hit, or both, with a multiplier.
  - A word's toughness is a base plus an amount per skill point, taken from your best magic school,
    the five schools' average, or no skill at all.
  - Which word takes it: the word being said, the oldest, a random one, split between them, every
    word in full, or a shared pool that shatters a random word each time it fills. What breaks a
    word can carry on into the next.
  - Broken Metamagic words just drop that modifier. A recitation line with a broken word isn't read.
  - When what's left is another phrase you can cast, that spell goes off instead ("Leftover words may
    cast another spell", on by default).
  - Otherwise the cast goes wrong in a mishap, chosen by weight: fizzle (40), magicka drain (20),
    backlash (15, never lethal), stagger (10), a wild spell of the same school (10), tongue-tied for
    some seconds (10), or misdirected onto you (5). All weights, the drain and backlash shares, and
    how long you stay tongue-tied are settings.
- **API: mishaps of your own.** `RegisterMishap` / `UnregisterMishap` (C++ `IVoiceCasting`, appended;
  test with `VC_API_HAS`; and `VoiceCastingApi` in Papyrus, with the `VoiceCasting_Mishap` event)
  add mishaps that show on the Spell Runes page with their own weights. The new `mishap` event lets
  a hook change the chosen mishap or cancel it.

## 0.12.3
- **Type an amount on any slider.** On the Magelight / Prisma page, the amount shown beside every
  slider (settings and add-on pages alike) can be clicked and typed into. Enter or clicking away sets
  it, and Esc cancels. The amount is kept within the slider's range and needn't land on its steps
  ("2.37x" stays 2.37). Whole-number settings round to a whole number, and a trailing "x" or "%" is
  ignored.

## 0.12.2
- **Recitations and Metamagic words in the prediction overlay.** Recitations you can read are listed
  under the tree: how many lines of each are read, and the next line to say (or "ready" once all are
  read). When nothing is being said, the first line of the ones not started is listed too. While you
  read a line, the overlay shows that line in place of the tree, with the words said so far marked
  and the next lines after it. Metamagic's words (and other add-ons' modifier words) are no longer
  silently skipped. They are drawn in their own colour wherever you say them, before or after a
  spell, and are offered at the start and after a finished spell. Each has its own switch and colour
  on the Spell Prediction page.

## 0.12.1
- **The Magelight page pauses like Risa's menu.** By default the Voice Casting page now follows Risa's
  All In One Menu's "Pause when open": when Risa pauses the game, so does this page (on Magelight UI
  and Prisma UI alike). Without Risa it doesn't pause. To choose for yourself, set `"pause"` in
  SKSE\Plugins\VoiceCasting\Page.json to `"on"` (always pause) or `"off"` (never). A very
  old Magelight UI (without its API v3) still opens it unpaused.

## 0.12.0
- **Only the powers you choose.** A new switch, "Only chosen powers answer", lets just the powers you
  pick be used by voice; every other power stays silent, your phrases for it included. There is the
  same for shouts. Choose them on the new **Chosen Shouts and Powers** page (MCM: Add-ons) or on the
  Magelight / Prisma page's Shouts and Powers tab, where each one gets a "Chosen" switch and a tag.
  A power switched off by itself stays off whether chosen or not. Like switching one off, this applies
  to all your characters.
- **See what can come next while you speak.** With Magelight UI or Prisma UI installed, an overlay
  beside the subtitle line shows, as a sideways tree, the syllables and words that can follow what you
  have said so far, from the spells, shouts and powers you can voice-cast right now, and the spell at
  the end of each branch. It narrows as you speak, skips Metamagic's words, marks a slip in red (and
  still shows what was expected there), and shows what was cast for a moment at the end. Set it up on
  the new **Spell Prediction** page (MCM: Add-ons; the page's Add-ons tab): on or off (off by default),
  when it shows, how many steps ahead and how many branches at each step, which kinds of phrase,
  its colours (next syllables, the spell, what you said), size, opacity and place. **Drag it into
  place** opens the page with the overlay on show to drag where you like; X and Y sliders fine-tune
  it. Settings are kept in SKSE\Plugins\VoiceCasting\Predictor.json (all characters).

## 0.11.6
- For mod authors: `VoiceCasting_ShapedLike(cast, other)`, exported from VoiceCasting.dll, is
  `VoiceCastingApi.ShapedLike` for SKSE plugins: a spell a plugin casts on a spell's behalf comes
  out stronger, longer or wider when the voice cast was. Tiered Spheres (0.9.35) uses it now that
  its spell scripts run in its own plugin, so their follow-up casts (sentries, chains, pulses,
  shards and the like) keep your metamagic again.

## 0.11.5
- Every tag the game sends the Magelight / Prisma page now starts with "vc_" (vc_grimoire,
  vc_settings and so on), so no other mod's spelling of a plain word can clash with ours. Nothing
  you see changes.

## 0.11.4
- **Fixed: the Magelight / Prisma page showed no spells and every setting off.** The game's answers
  reached the page but were thrown away: Skyrim keeps one case-blind copy of each piece of text, so
  "grimoire" could arrive as "Grimoire" when another mod had used that spelling first, and the page
  only knew the lowercase names. It now ignores case.

## 0.11.3
- **Voice training.** A new Voice Training page (in the MCM and on the Magelight / Prisma page)
  walks you through everything that casts your spells: names, your phrases, incantations, and
  shouts' and powers' words. You say each one with the game paused; the recogniser listens exactly
  as when you cast, nothing is cast, and each try shows whether it was heard as the right spell or
  what it was heard as instead. Train everything, only the words, only the incantations, or only
  what was missed last time; say each one once, twice or three times.
- **Teach Windows my voice** (on by default): for ordinary words, Windows is told what you really
  said, so your Windows speech profile adapts to your voice. Incantations and dragon words are
  only checked; they are heard by their sounds.
- **Test** next to every incantation, name and phrase in the Grimoire: say it once and see what is
  heard. The page's training bar shows each prompt and result above any tab.
- **Binding your own words is far easier.** The second saying is no longer a second dictation that
  had to agree with the first: the phrase goes on the list, and the second saying only has to be
  heard as that spell, as when casting. You get three tries; if it is never heard right, the
  phrase comes off again.

## 0.11.2
- **Fixed again: the Magelight UI page now gets the game's settings, spells and phrases.** The
  game now calls the page directly instead of through Magelight's message channel. If the page
  still can't hear the game, its top bar says "Waiting for the game..." instead of showing
  defaults, and VoiceCasting.log records each request and answer between them.
- **Remove a spell's incantation or name, as well as your own phrases.** On the Magelight / Prisma
  page each Grimoire card lists everything that casts the spell: its incantation, its name and
  your phrases, each with **Remove**. A removed incantation or name stays on the card, struck
  through, with **Restore**. The MCM's spell editor gains a matching switch for the name. Like the
  incantation switch, this applies to all your characters.

## 0.11.1
- **Fixed: the Magelight UI page showed nothing from the game.** Your settings, spells and phrases
  never reached it, so it showed the defaults and empty lists. Magelight hands the game's answers
  to pages differently from Prisma UI, and the page now listens the Magelight way too. Nothing
  changes on Prisma UI or in the MCM.

## 0.11.0
- **See every phrase bound to a spell.** The Grimoire page now lists each of your phrases under
  its spell, and the Shouts and Powers list does the same for shouts and powers.
- **Edit a spell's phrases from the menu, with the game paused.** Select a spell in the Grimoire
  (or a shout or power) to open its page: its incantation, a switch for the incantation, a switch
  for voice-casting it at all, each of your phrases with Remove, and three ways to add one:
  - **Type it**: bound at once, nothing to say.
  - **Say it** (your own words, or a chant of syllables): listening starts right away with the menu
    still open, so the game stays paused. Say it, then again to confirm; the "Listening" row shows
    how it went. Before, the menu had to be closed first.
- **Optional settings page for Magelight UI or Prisma UI.** The MCM stays and still has every
  setting. With Magelight UI (or else Prisma UI) installed, the same settings, the Grimoire, the
  shouts and powers and the add-ons' pages are also on a page of their own, opened from Risa's All
  In One Menu ("Voice Casting") or a key of your choice. Both change the same settings. Phrases you
  say there show what was heard as you speak. Neither host is needed: without one, nothing changes.
  - SKSE\Plugins\VoiceCasting\Page.json: `host` ("auto", "magelight", "prisma" or "off") and
    `menuKey` (a DirectX key code, 0 for none).
- For add-on authors: three more row types for settings pages, "info" (a read-only line),
  "button" (asks a question first when its extra holds one) and "textarea" (text of many lines,
  sent when saved; the MCM edits only short text). Older Voice Casting draws them as plain rows.

## 0.10.4
- **Shout words with accented letters work properly.** A word a mod spells with an accent or
  macron ("Dáh", "Dāh") is read as its plain letters ("Dah"). Before, the accented letter was
  dropped, so the word showed as "D" on the Shouts and Powers page and lost its pronunciation.

## 0.10.3
- **Multi-casts are staggered.** A spell cast several times over (Metamagic's "gemini", a
  recitation set to cast more than once, or any mod's repeats) now goes off once right away, then
  again every 0.4 seconds, instead of all in the same instant. Each is still charged. Repeats wait
  while the game is paused, and stop if one fails (out of magicka).
- For mods: the new `countInterval` value sets the gap in seconds (0: all at once, as before).

## 0.10.2
- **Room noise no longer counts as "stop".** The stop words (stop, cease, enough, release) wait
  until you have finished speaking, need the "Minimum certainty for short commands" level, and
  are ignored unless a concentration spell is running. Nothing pops up for them otherwise.
- A one-word shout, power or stop heard below that certainty is treated as noise: it is only
  written to the log, never shown or cast. In 0.10.1 some of these still got through.

## 0.10.1
- **Shouts and powers can be switched off one at a time.** On the Shouts and Powers page, select
  one in the list on the right and choose "Turn it off (never by voice)" or "Turn it back on".
  This applies to all your characters.
- **The group switches mean never.** "Shouts by voice (all of them)" and "Powers by voice (all of
  them)" now also silence any phrases you bound to shouts or powers.
- **"Tiid" and other one-word shouts no longer fire by themselves.** A shout's first word alone
  waits until you have finished speaking and needs the short-command certainty.
- The "Minimum certainty for add-on commands" slider is now "Minimum certainty for short
  commands" (default 0.80). It covers one-word shouts and powers as well as add-on commands.

## 0.10.0
Feedback from the first week on Nexus.
- **Shouts by voice.** Say the dragon words at the strength you want ("fus", "fus ro", "fus ro
  dah"). Only words you have unlocked count. You can also turn on saying the words in English
  ("force balance push") or the shout's name, and bind your own phrases. Shouts use your shout
  cooldown as shouting by hand does (can be turned off). There is no shout animation.
- **Powers by voice.** Racial powers, standing stones, Beast Form and other powers and lesser
  powers answer to their names. Greater powers are still once per day (can be turned off).
- **No listening while the game is paused** or while another window has focus (the console,
  menus, Discord). Both can be turned back on under Listening.
- **Turn off just a spell's incantation.** In the Grimoire, "Stop listening for its incantation"
  keeps the spell's name and your own phrases working.
- **Spells cast by other spells are strengthened too.** When a strengthened voice cast makes a
  script cast another spell from the same mod (Tiered Spheres' Prayer, for example), that spell
  gets the same boost. Setting: "Strengthen the spells a spell casts". Not yet confirmed in game.
- **Clearer MCM.** Every option is renamed to say what it does. "General" is now "Listening",
  "Spells" is now "Spell Casting" (it showed blank and in lower case for one player), and there is
  a new "Shouts and Powers" page. A new "Check the microphone and recogniser" button shows which
  engine and microphone are in use and the last thing heard.
- Add-ons can show their words on screen as you say them, before the spell is cast, and can let
  words be said on their own ahead of a spell.

## 0.9.7
- Mods' scripts can ask for a spell strengthened like the voice cast that triggered it
  (`ShapedLike`). Tiered Spheres uses this for Prayer.

## 0.9.6
- **Add-on settings pages.** Add-ons get their own pages under the new MCM "Add-ons" page.
- Add-ons can show text in a notification or on the subtitle line.

## 0.9.5
- Strengthened casts really are stronger. Magnitude and duration are now applied to a copy of the
  spell; before, a strengthened cast cost more but hit like a plain one.

## 0.9.4
- New "Minimum certainty for add-on commands" slider.
- Add-ons can widen a spell's area and lengthen its projectile range.

## 0.9.3
- The modding interface is final (version 2): stable for SKSE plugins, with matching Papyrus
  functions and events. See docs/API.md.

## 0.9.2
- Casts only wait for the end of a phrase when a mod asks, so casting stays instant otherwise.

## 0.9.1
- Mods can register long passages to be read aloud, heard in short chunks in any order.
- No upper limits on what mods can do to a cast.

## 0.9.0
- **A modding interface.** Other mods can swap the spell being cast, change its cost, experience,
  strength and duration, cancel it, add words said around an incantation, set a spell's
  incantation, or take a spell out of voice casting.
- **Take a spell out of voice casting** from the Grimoire ("Not voice-cast"). This applies to all
  your characters.
- Every voice cast now goes through the same path, so mods see casts from SkyrimNet too.
- "Hear as syllables" is now "Listen for: Only my spells / The whole system". Your old choice
  carries over.
- A phrase you bind can no longer take the sound of an unlearned spell's incantation.
