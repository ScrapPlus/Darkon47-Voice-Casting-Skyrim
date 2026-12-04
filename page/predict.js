/*
  Voice Casting 0.12.0: the prediction tree, shared by overlay.html (drawn over the game while you
  speak) and index.html (its copy you drag into place).

  The game sends what can be said (predict.cpp): items { t: text, c: kind (i incantation, n name,
  p your phrase, s shout, w power), l: what it casts, k: key, y: true for syllables (an incantation
  or a bound chant) }, and the API's modifier words, which may come first and are skipped.

  The tree is a trie of tokens: syllables for incantations and chants ("kafa dibi" -> ka fa | di bi),
  words for everything else. What the recogniser has heard so far is walked down it; the rest is
  drawn sideways from there: each step a column of what can come next, a branch's end showing what
  it casts.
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
    ".vcp-cast { font-size: 1.05em; }";
  (document.head || document.documentElement).appendChild(css);

  function syllables(word) {
    var parts = word.match(/[^aeiou]*[aeiou]+/g);
    if (!parts) return [word];
    var joined = parts.join("");
    if (joined.length < word.length) parts[parts.length - 1] += word.slice(joined.length);  // a closing consonant
    return parts;
  }

  // "kafa dibi" -> [{w:"ka"}, {w:"fa"}, {w:"di", sep:true}, {w:"bi"}]
  function tokens(item) {
    var words = String(item.t || "").toLowerCase().replace(/[^a-z' ]+/g, " ").split(/\s+/).filter(Boolean);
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
        if (!next) { next = at.kids[tok.w] = node(); next.sep = tok.sep; at.order.push(tok.w); }
        at = next;
        at.count++;
      });
      if (!at.ends.some(function (e) { return e.l === item.l; })) at.ends.push({ l: item.l, c: item.c });
    });
    return { root: root, labels: labels };
  }

  // modifier words ("magna", "procul") at the start are not part of any phrase
  function stripModifiers(words, mods) {
    var lists = (mods || []).map(function (m) { return String(m).toLowerCase().split(/\s+/).filter(Boolean); });
    var i = 0, moved = true;
    while (moved && i < words.length) {
      moved = false;
      for (var m = 0; m < lists.length; m++) {
        var l = lists[m];
        if (l.length && l.every(function (w, j) { return words[i + j] === w; })) { i += l.length; moved = true; break; }
      }
    }
    return words.slice(i);
  }

  // walks what was heard down the tree: the node reached, the tokens matched, the words left over
  function walk(tree, text, mods) {
    var words = stripModifiers(String(text || "").toLowerCase().replace(/[^a-z' ]+/g, " ").split(/\s+/).filter(Boolean), mods);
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
    return { node: at, path: path, rest: words.slice(i) };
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

  // draws the tree into target. state: { text: heard so far, done: true when the phrase ended,
  // key: what it cast }. Returns false when there is nothing to draw.
  function render(target, tree, state, s, mods) {
    target.innerHTML = "";
    if (!tree || !tree.root.count) return false;
    var at = walk(tree, state.text, mods);
    var top = el("div", "vcp-row vcp-top"), head = el("div", "vcp-cell vcp-heard");
    if (at.path.length) head.appendChild(el("span", "vcp-said", at.path.map(function (t) { return (t.sep ? "· " : "") + t.w; }).join(" "), s.heard));
    if (at.rest.length) head.appendChild(el("span", "vcp-miss", (at.path.length ? " " : "") + at.rest.join(" ") + "?"));
    if (!at.path.length && !at.rest.length) head.appendChild(el("span", "vcp-said vcp-idle", "▸", s.heard));
    if (state.done) {
      var label = state.key ? (tree.labels[state.key] || (at.node.ends.length ? endsText(at.node.ends) : "")) : "";
      head.appendChild(el("span", "vcp-end vcp-cast", label ? "= " + label : "— nothing", label ? s.result : null));
      top.appendChild(head);
      target.appendChild(top);
      return true;
    }
    if (at.node.ends.length && at.path.length) head.appendChild(el("span", "vcp-end", "= " + endsText(at.node.ends), s.result));
    top.appendChild(head);
    // after a slip, what was expected from the last syllable that fitted
    if (at.node.order.length) top.appendChild(branches(at.node, Math.max(1, s.depth || 3), s, { rows: MAX_ROWS }));
    target.appendChild(top);
    return true;
  }

  window.VCPredict = { build: build, render: render, walk: walk };
})();
