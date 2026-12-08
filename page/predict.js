/*
  Voice Casting 0.12.0 (0.12.2: recitations and Metamagic words): the prediction tree, shared by
  overlay.html (drawn over the game while you speak) and index.html (its copy you drag into place).

  The game sends what can be said (predict.cpp): items { t: text, c: kind (i incantation, n name,
  p your phrase, s shout, w power), l: what it casts, k: key, y: true for syllables (an incantation
  or a bound chant) }, and the API's modifier words, which may come first and are skipped.

  The tree is a trie of tokens: syllables for incantations and chants ("kafa dibi" -> ka fa | di bi),
  words for everything else. What the recogniser has heard so far is walked down it; the rest is
  drawn sideways from there: each step a column of what can come next, a branch's end showing what
  it casts.

  0.12.2: modifier words (Metamagic's and other add-ons', "mods") said before or after a phrase are
  shown in their own colour, and offered at the start and after a finished phrase. Recitations
  ("recs": [{ id, chunks, heard: [line numbers read] }]) are listed under the tree: the next line of
  each one started, the first line of the rest; while a line of one is being read it is shown in
  place of the tree, the words said so far marked.
*/
(function () {
  var MAX_ROWS = 48;  // however deep and wide the settings ask, no more rows than this at once

  // the tree's look, the same on both pages; colours come from the settings
  var css = document.createElement("style");
  css.textContent =
    ".vcp-box { display: inline-block; padding: 6px 10px 8px; background: rgba(8,8,12,0.55); border-radius: 6px;" +
    "  font-family: 'Segoe UI', Tahoma, sans-serif; font-size: 18px; font-weight: 600; line-height: 1.25;" +
    "  text-shadow: 0 0 3px #000, 1px 1px 2px #000; transform-origin: 0 0; }" +
    ".vcp-row { display: flex; align-items: flex-start; }" +
    ".vcp-col { display: flex; flex-direction: column; margin-left: 6px; padding-left: 8px; border-left: 1px solid rgba(255,255,255,0.28); }" +
    ".vcp-cell { white-space: nowrap; padding: 1px 4px; }" +
    ".vcp-heard { padding-right: 6px; }" +
    ".vcp-idle { opacity: 0.7; }" +
    ".vcp-end { margin-left: 7px; font-style: italic; }" +
    ".vcp-tail .vcp-tok { opacity: 0.85; }" +
    ".vcp-more { color: rgba(255,255,255,0.55); font-size: 0.82em; font-weight: 400; }" +
    ".vcp-miss { color: #ff8f80; }" +
    ".vcp-cast { font-size: 1.05em; }" +
    ".vcp-meta { font-weight: 500; }" +
    ".vcp-recite { margin-top: 4px; padding-top: 3px; border-top: 1px solid rgba(255,255,255,0.22); font-weight: 500; font-size: 0.9em; }" +
    ".vcp-recite.vcp-alone { margin-top: 0; padding-top: 0; border-top: none; font-size: 1em; }" +
    ".vcp-rline { white-space: nowrap; padding: 1px 4px; }" +
    ".vcp-rname { font-weight: 700; margin-right: 6px; }" +
    ".vcp-rcount { color: rgba(255,255,255,0.6); font-size: 0.85em; margin-right: 6px; }" +
    ".vcp-rnext { opacity: 0.6; }";
  (document.head || document.documentElement).appendChild(css);

  function plainWords(text) {
    return String(text || "").toLowerCase().replace(/[^a-z' ]+/g, " ").split(/\s+/).filter(Boolean);
  }

  function syllables(word) {
    var parts = word.match(/[^aeiou]*[aeiou]+/g);
    if (!parts) return [word];
    var joined = parts.join("");
    if (joined.length < word.length) parts[parts.length - 1] += word.slice(joined.length);  // a closing consonant
    return parts;
  }

  // "kafa dibi" -> [{w:"ka"}, {w:"fa"}, {w:"di", sep:true}, {w:"bi"}]
  function tokens(item) {
    var words = plainWords(item.t);
    var out = [];
    words.forEach(function (w, i) {
      var parts = item.y ? syllables(w) : [w];
      parts.forEach(function (p, j) { out.push({ w: p, sep: i > 0 && j === 0 && item.y }); });
    });
    return out;
  }

  function node() { return { kids: {}, order: [], ends: [], count: 0 }; }

  function wanted(item, s) {
    switch (item.c) {
      case "i": return s.incantations !== false;
      case "n": return s.names !== false;
      case "p": return s.phrases !== false;
      case "s": return s.shouts !== false;
      case "w": return s.powers !== false;
    }
    return true;
  }

  function build(items, s) {
    var root = node(), labels = {};
    (items || []).forEach(function (item) {
      if (item.k) labels[item.k] = item.l;
      if (!wanted(item, s || {})) return;
      var toks = tokens(item);
      if (!toks.length) return;
      var at = root;
      at.count++;
      toks.forEach(function (tok) {
        var next = at.kids[tok.w];
        if (!next) { next = at.kids[tok.w] = node(); next.sep = tok.sep; next.y = !!item.y; at.order.push(tok.w); }
        at = next;
        at.count++;
      });
      if (!at.ends.some(function (e) { return e.l === item.l; })) at.ends.push({ l: item.l, c: item.c });
    });
    return { root: root, labels: labels };
  }

  // modifier words ("magna", "procul") at the start (or, after a finished phrase, the end): how many
  // of the words from a_from on they take
  function modifierRun(words, mods, from) {
    var lists = (mods || []).map(plainWords);
    var i = from || 0, moved = true;
    while (moved && i < words.length) {
      moved = false;
      for (var m = 0; m < lists.length; m++) {
        var l = lists[m];
        if (l.length && l.every(function (w, j) { return words[i + j] === w; })) { i += l.length; moved = true; break; }
      }
    }
    return i - (from || 0);
  }

  // walks what was heard down the tree: the node reached, the tokens matched, the words left over,
  // and the modifier words before (lead) and after (tail) the phrase
  function walk(tree, text, mods) {
    var all = plainWords(text);
    var lead = modifierRun(all, mods, 0);
    var words = all.slice(lead);
    var at = tree.root, path = [], i = 0;
    for (; i < words.length; i++) {
      var w = words[i];
      if (at.kids[w]) { at = at.kids[w]; path.push({ w: w, sep: at.sep }); continue; }
      // a word that is several syllables run together ("kafa")
      var parts = syllables(w), here = at, ok = parts.length > 1, sub = [];
      for (var j = 0; ok && j < parts.length; j++) {
        if (here.kids[parts[j]]) { here = here.kids[parts[j]]; sub.push({ w: parts[j], sep: here.sep }); } else ok = false;
      }
      if (!ok) break;
      at = here;
      path = path.concat(sub);
    }
    var rest = words.slice(i), tail = [];
    if (rest.length && at.ends.length && path.length) {
      var t = modifierRun(rest, mods, 0);
      tail = rest.slice(0, t);
      rest = rest.slice(t);
    }
    return { node: at, path: path, rest: rest, lead: all.slice(0, lead), tail: tail };
  }

  function el(tag, cls, text, color) {
    var e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text !== undefined) e.textContent = text;
    if (color) e.style.color = color;
    return e;
  }

  function endsText(ends) {
    return ends.map(function (e) { return e.l; }).join(" / ");
  }

  // the one phrase a node leads to, when it leads to exactly one: [tokens], ends
  function only(n) {
    var toks = [];
    while (n.order.length === 1 && n.ends.length === 0) {
      var w = n.order[0];
      n = n.kids[w];
      toks.push((n.sep ? "· " : "") + w);
    }
    return n.order.length === 0 ? { toks: toks, ends: n.ends } : null;
  }

  function sorted(n) {
    return n.order.slice().sort(function (a, b) { return (n.kids[b].count - n.kids[a].count) || (a < b ? -1 : a > b ? 1 : 0); });
  }

  // the columns to the right of a node
  function branches(n, depth, s, budget) {
    var col = el("div", "vcp-col");
    var list = sorted(n), wide = Math.max(2, s.branches || 6), shown = 0;
    for (var i = 0; i < list.length; i++) {
      if (shown >= wide || budget.rows <= 0) break;
      var w = list[i], kid = n.kids[w];
      budget.rows--;
      shown++;
      var row = el("div", "vcp-row"), cell = el("div", "vcp-cell");
      cell.appendChild(el("span", "vcp-tok", (kid.sep ? "· " : "") + w, s.color));
      if (kid.ends.length) cell.appendChild(el("span", "vcp-end", "= " + endsText(kid.ends), s.result));
      row.appendChild(cell);
      if (kid.order.length) {
        var one = only(kid);
        if (one) {
          // a branch with one spell at its end is shown whole, however deep
          var tail = el("div", "vcp-cell vcp-tail");
          tail.appendChild(el("span", "vcp-tok", one.toks.join(" "), s.color));
          tail.appendChild(el("span", "vcp-end", "= " + endsText(one.ends), s.result));
          row.appendChild(tail);
        } else if (depth > 1 && budget.rows > 0) {
          row.appendChild(branches(kid, depth - 1, s, budget));
        } else {
          row.appendChild(el("div", "vcp-cell vcp-more", "… " + kid.count));
        }
      }
      col.appendChild(row);
    }
    if (list.length > shown) col.appendChild(el("div", "vcp-row vcp-more", "+" + (list.length - shown) + " more"));
    return col;
  }

  // ---- Metamagic (and other modifier words) ----
  function metaRow(mods, s, prefix) {
    var list = (mods || []).map(function (m) { return plainWords(m).join(" "); }).filter(Boolean);
    if (!list.length) return null;
    var wide = Math.max(2, s.branches || 6);
    var text = (prefix || "") + list.slice(0, wide).join(" · ") + (list.length > wide ? " · +" + (list.length - wide) : "");
    return el("span", "vcp-meta", text, s.meta);
  }

  // ---- recitations ----
  function lineWords(rec) {
    if (!rec._words) rec._words = (rec.chunks || []).map(plainWords);
    return rec._words;
  }

  // the line being read: what was heard, matched word for word from the start of one of its lines
  // (a guess may run on into the next line): { rec, chunk, said: words of that line heard } or null
  function reading(recs, text) {
    var words = plainWords(text);
    if (!words.length) return null;
    var best = null;
    (recs || []).forEach(function (rec) {
      var lines = lineWords(rec);
      for (var c = 0; c < lines.length; c++) {
        var k = 0, line = c, at = 0;
        while (k < words.length && line < lines.length) {
          if (lines[line][at] !== words[k]) break;
          k++; at++;
          if (at >= lines[line].length && k < words.length) { line++; at = 0; }
        }
        if (k === words.length && (!best || k > best.k)) best = { rec: rec, chunk: line, said: at, k: k };
      }
    });
    return best;
  }

  // ---- 0.15.1: following a recitation through mishearings ----
  // The recogniser often mishears a word of a recitation. The follower keeps its place in the line:
  // a heard word that is the next one (or the one after it, the next being misheard or skipped)
  // moves it on; any other word is ignored, so the view neither jumps nor falls back to the spell
  // tree. It moves to another line or recitation only when the words fit that one better, and lets
  // go after a while with no fitting word, or once the recitation is all read.
  var FOLLOW_FOR = 30000;  // ms after the last fitting word

  // from line c, word at: the heard words matched in order, misheard ones skipped
  function align(lines, c, at, words) {
    var line = c, pos = at, matched = 0;
    function step() { pos++; if (pos >= lines[line].length && line + 1 < lines.length) { line++; pos = 0; } }
    function after(l, p) {  // the word after (l, p)
      p++;
      if (p >= lines[l].length) { l++; p = 0; }
      return l < lines.length && p < lines[l].length ? { line: l, pos: p } : null;
    }
    for (var k = 0; k < words.length; k++) {
      if (line >= lines.length || pos >= lines[line].length) break;  // the end of the recitation
      var w = words[k];
      if (lines[line][pos] === w) { step(); matched++; continue; }
      var n = after(line, pos);
      if (n && lines[n.line][n.pos] === w) { line = n.line; pos = n.pos; step(); matched++; }
    }
    return { chunk: line, said: pos, matched: matched };
  }

  function follower() {
    var cur = null, base = null, lastText = "", lastGood = 0;
    function find(recs, id) { for (var i = 0; i < recs.length; i++) if (recs[i].id === id) return recs[i]; return null; }
    function done(rec) { return (rec.heard || []).length >= (rec.chunks || []).length; }
    return {
      // what is being read now, { rec, chunk, said } or null; text: the phrase heard so far
      // ("" between phrases), ended: the phrase is over
      update: function (recs, text, ended) {
        recs = recs || [];
        var now = Date.now();
        if (cur) {
          var still = find(recs, cur.rec.id);
          if (!still || done(still) || now - lastGood > FOLLOW_FOR) cur = base = null;
          else cur.rec = still;
        }
        var words = plainWords(text);
        if (!words.length) { lastText = ""; base = cur ? { chunk: cur.chunk, said: cur.said } : null; return cur; }
        if (!lastText || words.join(" ").indexOf(lastText) !== 0 && plainWords(lastText)[0] !== words[0]) {
          base = cur ? { chunk: cur.chunk, said: cur.said } : null;  // a new phrase: from where we were
        }
        lastText = words.join(" ");
        // the line it is in, going on from where it was
        var go = null;
        if (cur && base) {
          var a = align(lineWords(cur.rec), base.chunk, base.said, words);
          if (a.matched > 0) go = { rec: cur.rec, chunk: a.chunk, said: a.said, matched: a.matched };
        }
        // or a line of any recitation, from its start: exactly, or (with nothing followed yet) most of it
        var exact = reading(recs, text);
        if (exact && (!go || exact.k > go.matched)) go = { rec: exact.rec, chunk: exact.chunk, said: exact.said, matched: exact.k };
        if (!go && !cur) {
          recs.forEach(function (rec) {
            var lines = lineWords(rec);
            for (var c = 0; c < lines.length; c++) {
              if (lines[c][0] !== words[0]) continue;  // it must start like the line does
              var b = align(lines, c, 0, words);
              if (b.matched >= 2 && b.matched * 2 >= words.length && (!go || b.matched > go.matched)) go = { rec: rec, chunk: b.chunk, said: b.said, matched: b.matched };
            }
          });
        }
        if (go) {
          var moved = !cur || cur.rec !== go.rec || cur.chunk !== go.chunk || cur.said !== go.said;
          if (moved || go.matched) lastGood = now;
          if (!cur || cur.rec !== go.rec) base = { chunk: go.chunk, said: go.said - go.matched > 0 ? go.said - go.matched : 0 };
          cur = { rec: go.rec, chunk: go.chunk, said: go.said };
        }
        if (ended) { lastText = ""; base = cur ? { chunk: cur.chunk, said: cur.said } : null; }
        return cur;  // a misheard word: unchanged
      },
      // a phrase ended with no vc_predict_heard (a recitation line was taken): the next starts from here
      ended: function () { lastText = ""; base = cur ? { chunk: cur.chunk, said: cur.said } : null; },
      reset: function () { cur = base = null; lastText = ""; }
    };
  }

  function heardSet(rec) {
    var h = {};
    (rec.heard || []).forEach(function (n) { h[n] = true; });
    return h;
  }

  function nextUnread(rec) {
    var h = heardSet(rec);
    for (var c = 0; c < (rec.chunks || []).length; c++) if (!h[c]) return c;
    return -1;
  }

  function reciteLine(rec, s) {
    var line = el("div", "vcp-rline");
    line.appendChild(el("span", "vcp-rname", "❧ " + rec.id, s.recite));
    line.appendChild(el("span", "vcp-rcount", (rec.heard || []).length + "/" + (rec.chunks || []).length));
    return line;
  }

  // under the tree: each recitation started (its next line), and, when nothing is being said, the
  // first line of the others
  function reciteList(recs, s, idle) {
    var started = [], fresh = [];
    recs.forEach(function (rec) {
      if (!(rec.chunks || []).length) return;
      ((rec.heard || []).length ? started : fresh).push(rec);
    });
    var list = idle ? started.concat(fresh) : started;
    if (!list.length) return null;
    var room = Math.max(2, Math.min(s.branches || 6, 8)), box = el("div", "vcp-recite");
    list.slice(0, room).forEach(function (rec) {
      var line = reciteLine(rec, s), next = nextUnread(rec);
      if (next < 0) line.appendChild(el("span", "vcp-end", "all read: ready", s.result));
      else line.appendChild(el("span", "vcp-tok", "▸ " + rec.chunks[next], s.recite));
      box.appendChild(line);
    });
    if (list.length > room) box.appendChild(el("div", "vcp-rline vcp-more", "+" + (list.length - room) + " more"));
    return box;
  }

  // a line of one being read, in place of the tree, with the next lines still to read
  function readingView(target, r, s) {
    var rec = r.rec, words = lineWords(rec)[r.chunk] || [];
    var box = el("div", "vcp-recite vcp-alone"), line = reciteLine(rec, s);
    line.appendChild(el("span", "vcp-said", words.slice(0, r.said).join(" "), s.heard));
    if (r.said < words.length) line.appendChild(el("span", "vcp-tok", " " + words.slice(r.said).join(" "), s.recite));
    box.appendChild(line);
    var h = heardSet(rec), shown = 0;
    for (var c = r.chunk + 1; c < rec.chunks.length && shown < 2; c++) {
      if (h[c]) continue;
      var next = el("div", "vcp-rline vcp-rnext");
      next.appendChild(el("span", "vcp-tok", "▸ " + rec.chunks[c], s.recite));
      box.appendChild(next);
      shown++;
    }
    target.appendChild(box);
  }

  // draws the tree into target. state: { text: heard so far, done: true when the phrase ended,
  // key: what it cast }. mods: modifier words; recs: recitations (0.12.2). Returns false when there
  // is nothing to draw.
  function render(target, tree, state, s, mods, recs) {
    target.innerHTML = "";
    var useMeta = s.metamagic !== false;
    var metaMods = useMeta ? (mods || []) : [];
    recs = s.recitations !== false ? (recs || []) : [];
    var hasTree = !!(tree && tree.root.count);
    if (!hasTree && !recs.length) return false;
    var at = hasTree ? walk(tree, state.text, mods)
                     : { node: null, path: [], rest: plainWords(state.text), lead: [], tail: [] };

    // a recitation's line being read (and the words make no phrase): that, instead of the tree.
    // 0.15.1: state.reading, the follower's place, holds through misheard words and pauses
    if (recs.length && !state.done && !(at.path.length && !at.rest.length)) {
      var r = state.reading !== undefined ? state.reading : reading(recs, state.text);
      if (r) { readingView(target, r, s); return true; }
    }

    var top = el("div", "vcp-row vcp-top"), head = el("div", "vcp-cell vcp-heard");
    if (at.lead.length && useMeta) head.appendChild(el("span", "vcp-meta", at.lead.join(" ") + " ", s.meta));
    if (at.path.length) head.appendChild(el("span", "vcp-said", at.path.map(function (t) { return (t.sep ? "· " : "") + t.w; }).join(" "), s.heard));
    if (at.tail.length && useMeta) head.appendChild(el("span", "vcp-meta", " " + at.tail.join(" "), s.meta));
    if (at.rest.length) head.appendChild(el("span", "vcp-miss", (at.path.length ? " " : "") + at.rest.join(" ") + "?"));
    var idle = !at.path.length && !at.rest.length && !at.lead.length;
    if (!at.path.length && !at.rest.length) head.appendChild(el("span", "vcp-said vcp-idle", "▸", s.heard));
    if (state.done) {
      var label = state.key ? ((tree && tree.labels[state.key]) || (at.node && at.node.ends.length ? endsText(at.node.ends) : "")) : "";
      head.appendChild(el("span", "vcp-end vcp-cast", label ? "= " + label : "— nothing", label ? s.result : null));
      top.appendChild(head);
      target.appendChild(top);
      return true;
    }
    if (at.node && at.node.ends.length && at.path.length) {
      head.appendChild(el("span", "vcp-end", "= " + endsText(at.node.ends), s.result));
      if (!at.rest.length) {
        // after a finished phrase, the modifier words that may follow it
        var after = metaRow(metaMods, s, "  + ");
        if (after) head.appendChild(after);
      }
    }
    top.appendChild(head);
    // after a slip, what was expected from the last syllable that fitted
    if (at.node && at.node.order.length) {
      var col = branches(at.node, Math.max(1, s.depth || 3), s, { rows: MAX_ROWS });
      if (!at.path.length && !at.lead.length) {
        // at the start: modifier words may come first
        var first = metaRow(metaMods, s, "✦ ");
        if (first) {
          var mrow = el("div", "vcp-row"), mcell = el("div", "vcp-cell");
          mcell.appendChild(first);
          mrow.appendChild(mcell);
          col.insertBefore(mrow, col.firstChild);
        }
      }
      top.appendChild(col);
    }
    if (hasTree || at.rest.length) target.appendChild(top);
    var list = recs.length ? reciteList(recs, s, idle) : null;
    if (list) target.appendChild(list);
    return true;
  }

  window.VCPredict = { build: build, render: render, walk: walk, reading: reading, follower: follower };
})();
