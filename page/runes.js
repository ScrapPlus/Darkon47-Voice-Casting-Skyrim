// Voice Casting 0.13.0: spell runes, drawn. Each letter of a word heard becomes a glyph in the chosen
// script (VCRunes.word), and overlay.html lays the words out over the player's head.
//
//   script 0  Plain: the letters themselves, in the overlay's own font
//   script 1  Dragon claw marks: three claw strokes on a 3x4 grid, a different three for every letter
//   script 2  Mage glyphs: a stem with marks hung on it, read off the letter's number in bits
//   script 3  A font of your own: fonts/custom.woff2 (or .woff, .ttf, .otf) beside this file, else Plain
//
// The glyphs are made here, from rules, so they are the same in every game and need no files.
(function () {
  "use strict";
  var NS = "http://www.w3.org/2000/svg";

  // ---- the custom font: the first of these that loads ----
  var fontState = "none";  // none | loading | ready | missing
  function loadFont() {
    if (fontState !== "none") return;
    fontState = "loading";
    var css = document.createElement("style");
    css.textContent = "@font-face { font-family: 'VCRunesCustom'; src: url('fonts/custom.woff2') format('woff2'), url('fonts/custom.woff') format('woff'), " +
                      "url('fonts/custom.ttf') format('truetype'), url('fonts/custom.otf') format('opentype'); }";
    (document.head || document.documentElement).appendChild(css);
    if (document.fonts && document.fonts.load) {
      document.fonts.load("32px VCRunesCustom").then(function (list) {
        fontState = list && list.length ? "ready" : "missing";
        if (window.VCRunes.onfont) window.VCRunes.onfont();
      }, function () { fontState = "missing"; });
    } else {
      fontState = "ready";
    }
  }

  // ---- Draconic: the strokes a letter is made of ----
  // grid points, x 0..2, y 0..3, as a cell 30 wide and 40 high
  function P(x, y) { return [5 + x * 10, 4 + y * 11]; }
  var CLAWS = [
    [P(0, 0), P(1, 3)], [P(1, 0), P(2, 3)], [P(2, 0), P(1, 3)], [P(1, 0), P(0, 3)],
    [P(0, 0), P(2, 1)], [P(0, 1), P(2, 2)], [P(0, 2), P(2, 3)], [P(2, 0), P(0, 1)],
    [P(0, 3), P(2, 2)], [P(1, 1), P(1, 3)], [P(0, 1), P(1, 0)], [P(1, 2), P(2, 1)]
  ];
  var dragonCombos = null;
  function combos() {
    if (dragonCombos) return dragonCombos;
    dragonCombos = [];
    var n = CLAWS.length;
    for (var a = 0; a < n; a++) for (var b = a + 1; b < n; b++) for (var c = b + 1; c < n; c++) dragonCombos.push([a, b, c]);
    return dragonCombos;
  }
  function letterIndex(ch) {
    var c = ch.charCodeAt(0);
    if (c >= 97 && c <= 122) return c - 97;
    return -1;
  }
  // a claw: a long thin wedge, wide at its start and to a point at its end
  function wedge(svg, from, to, width, color) {
    var dx = to[0] - from[0], dy = to[1] - from[1], len = Math.sqrt(dx * dx + dy * dy) || 1;
    var nx = -dy / len * width / 2, ny = dx / len * width / 2;
    var p = document.createElementNS(NS, "path");
    p.setAttribute("d", "M" + (from[0] + nx) + " " + (from[1] + ny) + " L" + (from[0] - nx) + " " + (from[1] - ny) + " L" + to[0] + " " + to[1] + " Z");
    p.setAttribute("fill", color);
    svg.appendChild(p);
  }
  function dragon(svg, ch, color) {
    var i = letterIndex(ch);
    if (i < 0) {  // an apostrophe: one short claw
      wedge(svg, P(1, 0), P(1, 1), 5, color);
      return;
    }
    var list = combos();
    var pick = list[(i * 37 + 11) % list.length];  // spread out over the 220, so letters differ a lot
    pick.forEach(function (k) { wedge(svg, CLAWS[k][0], CLAWS[k][1], 6, color); });
  }

  // ---- Arcane: a stem, and five marks by the letter's number (1..26) in bits ----
  function line(svg, x1, y1, x2, y2, color, w) {
    var l = document.createElementNS(NS, "line");
    l.setAttribute("x1", x1); l.setAttribute("y1", y1); l.setAttribute("x2", x2); l.setAttribute("y2", y2);
    l.setAttribute("stroke", color); l.setAttribute("stroke-width", w || 2.6); l.setAttribute("stroke-linecap", "round");
    svg.appendChild(l);
  }
  function arc(svg, d, color) {
    var p = document.createElementNS(NS, "path");
    p.setAttribute("d", d); p.setAttribute("fill", "none");
    p.setAttribute("stroke", color); p.setAttribute("stroke-width", 2.6); p.setAttribute("stroke-linecap", "round");
    svg.appendChild(p);
  }
  function dot(svg, x, y, r, color) {
    var c = document.createElementNS(NS, "circle");
    c.setAttribute("cx", x); c.setAttribute("cy", y); c.setAttribute("r", r); c.setAttribute("fill", color);
    svg.appendChild(c);
  }
  function mage(svg, ch, color) {
    var i = letterIndex(ch);
    if (i < 0) { dot(svg, 15, 8, 3, color); return; }
    var n = i + 1;
    line(svg, 15, 4, 15, 38, color);                               // the stem
    if (n & 1) arc(svg, "M6 12 Q15 0 24 12", color);               // a crown
    if (n & 2) arc(svg, "M6 30 Q15 42 24 30", color);              // a cup
    if (n & 4) arc(svg, "M15 20 Q4 20 6 28", color);               // a hook to the left
    if (n & 8) dot(svg, 24, 20, 2.8, color);                       // a dot to the right
    if (n & 16) line(svg, 8, 22, 22, 18, color);                   // a slanted bar
    if (n === 1 || n === 2 || n === 4 || n === 8 || n === 16) {
      dot(svg, 15, 4, 2.2, color);                                // one mark alone: a bead on top as well
    }
  }

  function glyph(ch, script, color) {
    var svg = document.createElementNS(NS, "svg");
    svg.setAttribute("viewBox", "0 0 30 42");
    svg.setAttribute("class", "vcr-glyph");
    if (script === 1) dragon(svg, ch, color); else mage(svg, ch, color);
    return svg;
  }

  // a word as an element: one glyph per letter (or the letters as text)
  function word(text, script, color) {
    var box = document.createElement("span");
    box.className = "vcr-letters";
    var letters = String(text || "").toLowerCase().replace(/[^a-z']/g, "");
    if (script === 3) {
      loadFont();
      if (fontState === "ready") {
        box.textContent = letters;
        box.style.fontFamily = "VCRunesCustom, serif";
        box.style.color = color;
        box.className += " vcr-text";
        return box;
      }
      script = 0;
    }
    if (script !== 1 && script !== 2) {
      box.textContent = letters;
      box.style.color = color;
      box.className += " vcr-text";
      return box;
    }
    for (var i = 0; i < letters.length; i++) box.appendChild(glyph(letters[i], script, color));
    return box;
  }

  window.VCRunes = { word: word, fontState: function () { return fontState; }, loadFont: loadFont, onfont: null };
})();
