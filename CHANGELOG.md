# Voice Casting changelog: 0.8.5 to 0.10.2

The add-ons (Voice Casting - Metamagic and Voice Casting - Recitations) are separate downloads.
Their current version is 1.2.0.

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
  powers answer to their names. Greater powers are still once per day (can be
  turned off).
- **No listening while the game is paused** or while another window has focus (the console,
  menus, Discord). Both can be turned back on under Listening.
- **Turn off just a spell's incantation.** In the Grimoire, "Stop listening for its incantation"
  keeps the spell's name and your own phrases working.
- **Metamagic shows before the cast.** Words like "magna" appear on the subtitle line as you say
  them, before the spell goes off. With Metamagic 1.2.0 you can also say the words on their own,
  then the spell.
- **Spells cast by other spells are strengthened too.** When a strengthened voice cast makes a
  script cast another spell from the same mod (Tiered Spheres' Prayer, for example), that spell
  gets the same boost. Setting: "Strengthen the spells a spell casts". Not yet confirmed in game.
- **Clearer MCM.** Every option is renamed to say what it does. "General" is now "Listening",
  "Spells" is now "Spell Casting" (it showed blank and in lower case for one player), and there is
  a new "Shouts and Powers" page. A new "Check the microphone and recogniser" button shows which
  engine and microphone are in use and the last thing heard.
- **Add-on settings stay in your save.** The add-ons no longer rewrite their shipped files. Changes
  made in game are kept per character, and "Back to the mod's settings" undoes them. Other mods can
  add Metamagic words or recitations by dropping a .json into the add-on's folder.
- Add-on words and recitations can now be learned from perks, or usable only while an item is
  carried or worn or a perk is held.

## 0.9.7
- Mods' scripts can ask for a spell strengthened like the voice cast that triggered it
  (`ShapedLike`). Tiered Spheres uses this for Prayer.

## 0.9.6
- **Add-on settings pages.** Add-ons get their own pages under the new MCM "Add-ons" page.
- Add-ons can show text in a notification or on the subtitle line.
- Metamagic 1.1.0: shows the words you used (notification or subtitle, choice of font, colour and
  size), and words can be added, edited and removed in game.
- Recitations 1.1.0: add a recitation in game from a text file, typed text or a book you carry,
  and bind it to any spell or to whatever spell is in your hand.
- Add-on words and recitations can be taught by an item, or applied automatically while an item
  is carried or worn or a perk is held.

## 0.9.5
- Strengthened casts really are stronger. Magnitude and duration are now applied to a copy of the
  spell. In 0.9.4, "magna" cost more but hit like a plain cast.

## 0.9.4
- **The two add-ons are released.** Metamagic adds Latin words (magna, longa, vasta, procul,
  gemini, tria, parva, eterna, docta) that strengthen, lengthen, widen, extend, repeat or cheapen
  a cast. Recitations lets you read a passage aloud to empower your next cast.
- New "Minimum certainty for add-on commands" slider.
- Add-ons can widen a spell's area and lengthen its projectile range.

## 0.9.3
- The modding interface is final (version 2): stable for SKSE plugins, with matching Papyrus
  functions and events. See docs/API.md.

## 0.9.2
- Casts only wait for the end of a phrase while a passage is being read or a mod asks, so casting
  stays instant otherwise.
- Mods decide what happens to an unfinished reading (keep, pause, forget).

## 0.9.1
- Recitations: passages of any length, heard in short chunks in any order, that charge the next
  cast.
- No upper limits on what add-ons can do to a cast.

## 0.9.0
- **A modding interface.** Other mods can swap the spell being cast, change its cost, experience,
  strength and duration, cancel it, set a spell's incantation, or take a spell out of voice casting.
- **Take a spell out of voice casting** from the Grimoire ("Not voice-cast"). This applies to all
  your characters.
- Every voice cast now goes through the same path, so mods see casts from SkyrimNet too.
- "Hear as syllables" is now "Listen for: Only my spells / The whole system". Your old choice
  carries over.
- A phrase you bind can no longer take the sound of an unlearned spell's incantation.
