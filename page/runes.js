// Voice Casting 0.13.0: spell runes, drawn. Each letter of a word heard becomes a glyph in the chosen
// script (VCRunes.word), and overlay.html lays the words out over the player's head.
//
//   script 0  Plain: the letters themselves, in the overlay's own font
//   script 1  Dragon claw marks: three claw strokes on a 3x4 grid, a different three for every letter
//   script 2  Mage glyphs: a stem with marks hung on it, read off the letter's number in bits
//   script 3  A font of your own: fonts/custom.woff2 (or .woff, .ttf, .otf) beside this file, else Plain
//   script 4  Oblivion script (0.15.0): fonts/daedric.woff2 (.woff, .ttf, .otf) when there is one, else
//             Daedric-style letters drawn here: a pointed blade with barbs and hooks, by the letter's number
//
// The glyphs are made here, from rules, so they are the same in every game and need no files.
(function () {
  "use strict";
  var NS = "http://www.w3.org/2000/svg";

  // ---- fonts of the player's own: the first file of each name that loads ----
  // custom: "A font of your own"; daedric: Oblivion script's (0.15.0)
  var fonts = { custom: { family: "VCRunesCustom", state: "none" }, daedric: { family: "VCRunesDaedric", state: "none" } };
  function loadFont(name) {
    var f = fonts[name || "custom"];
    if (!f || f.state !== "none") return;
    f.state = "loading";
    var base = "fonts/" + (name || "custom");
    var css = document.createElement("style");
    css.textContent = "@font-face { font-family: '" + f.family + "'; src: url('" + base + ".woff2') format('woff2'), url('" + base + ".woff') format('woff'), " +
                      "url('" + base + ".ttf') format('truetype'), url('" + base + ".otf') format('opentype'); }";
    (document.head || document.documentElement).appendChild(css);
    if (document.fonts && document.fonts.load) {
      document.fonts.load("32px " + f.family).then(function (list) {
        f.state = list && list.length ? "ready" : "missing";
        if (window.VCRunes.onfont) window.VCRunes.onfont();
      }, function () { f.state = "missing"; if (window.VCRunes.onfont) window.VCRunes.onfont(); });
    } else {
      f.state = name === "daedric" ? "missing" : "ready";  // no way to tell: the drawn letters are the safe guess
    }
  }
  function fontState() { return fonts.custom.state + "/" + fonts.daedric.state; }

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

  // ---- Oblivion script (0.15.0): Daedric-style letters, made here ----
  // A pointed blade, its lean and the barbs, hooks and spurs on it read off the letter's number.
  function poly(svg, pts, color) {
    var p = document.createElementNS(NS, "path");
    p.setAttribute("d", "M" + pts.map(function (q) { return q[0] + " " + q[1]; }).join(" L") + " Z");
    p.setAttribute("fill", color);
    svg.appendChild(p);
  }
  function daedric(svg, ch, color) {
    var i = letterIndex(ch);
    if (i < 0) { poly(svg, [[13, 2], [17, 2], [15, 10]], color); return; }
    var n = i + 1, lean = ((n * 7) % 5 - 2) * 1.5;     // the blade's lean
    var top = [15 + lean, 2], bottom = [15 - lean, 40];
    poly(svg, [top, [18.5, 21], bottom, [11.5, 21]], color);  // the blade: a long thin diamond
    if (n & 1) poly(svg, [[15 + lean * 0.7, 9], [4, 5], [10, 13]], color);            // a barb up and left
    if (n & 2) poly(svg, [[16, 18], [27, 14], [24, 19], [17, 23]], color);            // a spur to the right
    if (n & 4) arc(svg, "M13 30 Q4 30 7 38", color);                                  // a hook low on the left
    if (n & 8) poly(svg, [[8, 24], [24, 21], [23, 24], [8, 27]], color);              // a slanted crossbar
    if (n & 16) poly(svg, [[17, 33], [27, 39], [21, 33], [26, 27]], color);           // a forked foot
    if (n % 3 === 0) poly(svg, [[15 + lean, 2], [11 + lean, 0], [19 + lean, 0]], color);  // a crown on the tip
  }

  function glyph(ch, script, color) {
    var svg = document.createElementNS(NS, "svg");
    svg.setAttribute("viewBox", "0 0 30 42");
    svg.setAttribute("class", "vcr-glyph");
    if (script === 1) dragon(svg, ch, color); else if (script === 4) daedric(svg, ch, color); else mage(svg, ch, color);
    return svg;
  }

  // a word as an element: one glyph per letter (or the letters as text)
  function word(text, script, color) {
    var box = document.createElement("span");
    box.className = "vcr-letters";
    var letters = String(text || "").toLowerCase().replace(/[^a-z']/g, "");
    if (script === 3 || script === 4) {
      var name = script === 3 ? "custom" : "daedric";
      loadFont(name);
      if (fonts[name].state === "ready") {
        box.textContent = letters;
        box.style.fontFamily = fonts[name].family + ", serif";
        box.style.color = color;
        box.className += " vcr-text";
        return box;
      }
      if (script === 3) script = 0;  // no font of your own: plain letters; Oblivion script draws its own
    }
    if (script !== 1 && script !== 2 && script !== 4) {
      box.textContent = letters;
      box.style.color = color;
      box.className += " vcr-text";
      return box;
    }
    for (var i = 0; i < letters.length; i++) box.appendChild(glyph(letters[i], script, color));
    return box;
  }

  window.VCRunes = { word: word, fontState: fontState, loadFont: loadFont, onfont: null };
})();
