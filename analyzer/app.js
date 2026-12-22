"use strict";

const START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
const DROP_MOVE = 12;
const NAMES = { p: "pawn", n: "knight", b: "bishop", r: "rook", q: "queen", k: "king" };
const DATA = JSON.parse(document.getElementById("data").textContent);
const NET = Uint8Array.from(atob(DATA.net), (c) => c.charCodeAt(0));
const $ = (id) => document.getElementById(id);

// ---------- engine ----------

// Runs inside the worker. The search blocks it, so a new position gets a new worker.
function workerMain() {
  let ready;
  const read = (line) => {
    if (!line.startsWith("info depth") || !line.includes(" multipv ")) return;
    const t = line.split(" ");
    const at = (k) => t[t.indexOf(k) + 1];
    if (line.includes("bound")) return;
    const s = t.indexOf("score");
    postMessage({
      rank: +at("multipv"), depth: +at("depth"), nodes: +at("nodes"), speed: +at("nps"),
      kind: t[s + 1], value: +t[s + 2], pv: t.slice(t.indexOf("pv") + 1),
    });
  };
  onmessage = async ({ data }) => {
    if (data.net) {
      ready = TrapDoor({
        print: read, printErr() {},
        preRun: [(m) => m.FS.writeFile("/trapdoor.net", data.net)],
      }).then((m) => {
        m.ccall("td_init", null, [], []);
        m.ccall("td_command", null, ["string"], ["setoption name EvalFile value /trapdoor.net"]);
        m.ccall("td_command", null, ["string"], ["setoption name Hash value 128"]);
        return m;
      });
      ready.catch((e) => postMessage({ failed: String(e) }));
      return;
    }
    const m = await ready;
    for (const c of data.commands) m.ccall("td_command", null, ["string"], [c]);
    postMessage({ done: true });
  };
}

const workerUrl = URL.createObjectURL(
  new Blob([$("engine-source").textContent, `\n(${workerMain})();`], { type: "text/javascript" }));

function spawn() {
  const w = new Worker(workerUrl);
  w.postMessage({ net: NET });
  return w;
}

let rules = null; // a second copy of the engine on the page, for legal moves and notation
let spare = null;
let current = null;

const play = (fen, moves) => JSON.parse(rules.ccall("td_game", "string", ["string", "string"], [fen, moves.join(" ")]));

// ---------- state ----------

const game = { fen: START, plies: [], saved: null, at: 0, evals: new Map(), info: null };
const view = { flipped: false, picked: null, paused: false, lines: [], hover: null, review: null };

const fenAt = (i) => (i ? game.plies[i - 1].fen : game.info.start);
const movesTo = (i) => game.plies.slice(0, i).map((p) => p.uci);

const chance = (cp) => 1 / (1 + Math.exp((-cp * 2.08) / 400)); // checked against self play results
const whiteView = (l, white) => {
  const sign = white ? 1 : -1;
  if (l.kind === "mate") {
    const wins = l.value > 0 === white;
    return { text: (wins ? "+" : "−") + "M" + Math.max(1, Math.abs(l.value)), chance: wins ? 1 : 0 };
  }
  return { text: signed((l.value * sign) / 100), chance: chance(l.value * sign) };
};
const signed = (x) => (Math.abs(x) < 0.05 ? "0.0" : (x > 0 ? "+" : "−") + Math.abs(x).toFixed(1));
const percent = (x) => Math.round(x * 100) + "%";

function describe(fen) {
  const [place, turn, , , , full] = fen.split(" ");
  const squares = {};
  place.split("/").forEach((row, r) => {
    let f = 0;
    for (const c of row)
      if (c >= "1" && c <= "8") f += +c;
      else squares["abcdefgh"[f++] + (8 - r)] = c;
  });
  return { squares, white: turn === "w", full: +full, dropped: +full > DROP_MOVE };
}
const onRing = (s) => "ah".includes(s[0]) || "18".includes(s[1]);

// ---------- moves ----------

function go(i) {
  game.at = Math.max(0, Math.min(game.plies.length, i));
  view.picked = null;
  $("promote").hidden = true;
  refresh();
}

function setGame(fen, moves, at) {
  const g = play(fen, moves);
  Object.assign(game, { fen, plies: g.plies, info: g });
  game.at = at === undefined ? g.plies.length : at;
}

function move(uci) {
  if (game.plies[game.at] && game.plies[game.at].uci === uci) return go(game.at + 1);
  if (game.at < game.plies.length && !game.saved)
    game.saved = { fen: game.fen, moves: movesTo(game.plies.length), at: game.at, evals: new Map(game.evals) };
  for (const k of [...game.evals.keys()]) if (k > game.at) game.evals.delete(k);
  stopReview();
  setGame(game.fen, [...movesTo(game.at), uci]);
  go(game.at);
}

function tryMove(from, to) {
  const found = here.legal.filter(([u]) => u.slice(0, 2) === from && u.slice(2, 4) === to);
  if (!found.length) return false;
  if (found.length === 1) return move(found[0][0]), true;
  const box = $("promote");
  box.replaceChildren(text("span", "Promote to"));
  for (const p of "qrbn") {
    const u = found.map((x) => x[0]).find((x) => x[4] === p);
    if (!u) continue;
    const b = text("button", NAMES[p]);
    b.type = "button";
    b.className = "btn";
    b.onclick = () => move(u);
    box.append(b);
  }
  box.hidden = false;
  box.querySelector("button").focus();
  return true;
}

// Reads normal notation, engine notation and the from-to notation of 14x14 variant boards.
function parseGame(input) {
  let fen = START;
  const tag = /\[\s*(?:FEN|StartFen4)\s+"([^"]+)"\s*\]/i.exec(input);
  if (tag && tag[1].split("/").length === 8) fen = tag[1];
  let body = input.replace(/^\s*\[[^\]]*\]\s*$/gm, " ").replace(/\{[^}]*\}/g, " ").replace(/;[^\n]*/g, " ");
  for (let old = ""; old !== body; ) [old, body] = [body, body.replace(/\([^()]*\)/g, " ")];
  const lone = body.trim();
  if (/^([pnbrqk1-8]+\/){7}[pnbrqk1-8]+\s+[wb]\b/i.test(lone)) {
    const parts = lone.split(/\s+/);
    return { fen: [parts[0], parts[1], parts[2] || "-", parts[3] || "-", parts[4] || "0", parts[5] || "1"].join(" "), moves: [] };
  }
  const tokens = body.replace(/(^|\s)\d+\s*\.+/g, " ").split(/\s+/).map((t) => t.replace(/^\.+/, ""))
    .filter((t) => t && !/^(\$\d+|1-0|0-1|1\/2-1\/2|\*|[!?]+|[#RTS])$/.test(t));
  const pair = (t) => /^[KQRBN]?([a-n]\d{1,2})[-x][KQRBN]?([a-n]\d{1,2})(?:=?([QRBN]))?/.exec(t);
  const shifted = tokens.some((t) => {
    const m = pair(t);
    return m && [m[1], m[2]].some((s) => s[0] > "h" || +s.slice(1) > 8);
  });
  const fix = (s) => (shifted ? String.fromCharCode(s.charCodeAt(0) - 3) + (+s.slice(1) - 3) : s);
  const plain = (s) => s.replace(/0/g, "O").replace(/[+#!?=x]/g, "");
  const moves = [];
  let at = play(fen, []);
  let now = fen;
  for (const t of tokens) {
    const m = pair(t);
    const uci = m ? fix(m[1]) + fix(m[2]) + (m[3] || "").toLowerCase() : null;
    const hit = at.legal.find(([u, s]) => (uci ? u === uci : u === t.toLowerCase() || plain(s) === plain(t)))
      || (uci && at.legal.find(([u]) => u === uci + "q"));
    if (!hit) {
      const n = moves.length;
      throw new Error(at.over ? `The game is already over before "${t}".`
        : `"${t}" is not a legal move at move ${Math.floor(n / 2) + 1}${n % 2 ? " for Black" : ""}.`);
    }
    moves.push(hit[0]);
    now = play(now, [hit[0]]).plies[0].fen;
    at = play(now, []);
  }
  if (!moves.length) throw new Error("No moves found in that text.");
  return { fen, moves };
}

// ---------- analysis ----------

let here = { legal: [] };

function think() {
  if (current) current.terminate();
  current = null;
  view.lines = [];
  if (view.paused || here.over) return;
  const w = (current = spare || spawn());
  spare = spawn();
  const at = game.at;
  const white = describe(fenAt(at)).white;
  const legal = here.legal.length;
  let queued = false;
  w.onmessage = ({ data }) => {
    if (w !== current) return;
    if (data.failed) return void ($("say").textContent = "The engine could not start in this browser. Try a current version of Chrome, Firefox or Safari.");
    if (data.done) return;
    view.lines[data.rank - 1] = data;
    if (data.rank === 1) {
      const old = game.evals.get(at);
      if (!old || data.nodes >= old.nodes) game.evals.set(at, { ...whiteView(data, white), nodes: data.nodes });
    }
    if (!queued) {
      queued = true;
      setTimeout(() => {
        queued = false;
        if (w === current) drawAnalysis();
      }, 120);
    }
  };
  const count = Math.min(+$("count").value, legal);
  w.postMessage({ commands: [
    `setoption name MultiPV value ${count}`,
    `position fen ${game.info.start} moves ${movesTo(at).join(" ")}`,
    "go depth 60",
  ] });
}

function stopReview() {
  if (!view.review) return;
  view.review.workers.forEach((w) => w.terminate());
  view.review = null;
  $("review").textContent = "Review all moves";
}

function review() {
  if (view.review) return stopReview(), drawGame();
  const todo = [];
  for (let i = 0; i <= game.plies.length; i++)
    if (!(i === game.plies.length && game.info.over)) todo.push(i);
  const total = todo.length;
  let left = total;
  const job = (view.review = { workers: [] });
  const count = Math.max(1, Math.min(4, (navigator.hardwareConcurrency || 2) - 1, total));
  for (let k = 0; k < count; k++) {
    const w = spawn();
    let at = -1;
    let best = null;
    const next = () => {
      if (!todo.length) return w.terminate();
      at = todo.shift();
      best = null;
      w.postMessage({ commands: ["ucinewgame", `position fen ${game.info.start} moves ${movesTo(at).join(" ")}`, "go nodes 1500000"] });
    };
    w.onmessage = ({ data }) => {
      if (job !== view.review) return;
      if (data.rank === 1) best = data;
      if (!data.done) return;
      const old = game.evals.get(at);
      const result = { ...whiteView(best, describe(fenAt(at)).white), nodes: best.nodes, best: best.pv[0], checked: true };
      game.evals.set(at, old && old.nodes > result.nodes ? { ...old, best: result.best, checked: true } : result);
      left--;
      $("review").textContent = left ? `Stop review, ${total - left} of ${total}` : "Review all moves";
      if (!left) view.review = null;
      drawGame();
      next();
    };
    job.workers.push(w);
    next();
  }
  $("review").textContent = `Stop review, 0 of ${total}`;
}

// ---------- drawing ----------

function text(tag, s, cls) {
  const e = document.createElement(tag);
  e.textContent = s;
  if (cls) e.className = cls;
  return e;
}
const icon = (c) => {
  const i = document.createElement("img");
  i.src = DATA.pieces[(c < "a" ? "w" : "b") + c.toUpperCase()];
  i.alt = "";
  i.draggable = false;
  return i;
};

function drawBoard() {
  const d = describe(fenAt(game.at));
  const last = game.at ? game.plies[game.at - 1].uci : "";
  const board = $("board");
  const focus = document.activeElement && board.contains(document.activeElement) ? document.activeElement.dataset.sq : null;
  const targets = view.picked ? here.legal.filter(([u]) => u.startsWith(view.picked)).map(([u]) => u.slice(2, 4)) : [];
  const cells = [];
  for (let r = 0; r < 8; r++) {
    const row = document.createElement("div");
    row.setAttribute("role", "row");
    row.className = "row";
    for (let f = 0; f < 8; f++) {
      const sq = "abcdefgh"[view.flipped ? 7 - f : f] + (view.flipped ? r + 1 : 8 - r);
      const c = d.squares[sq];
      const ring = onRing(sq);
      const b = document.createElement("button");
      b.type = "button";
      b.dataset.sq = sq;
      b.setAttribute("role", "gridcell");
      b.tabIndex = sq === (focus || view.picked || (view.flipped ? "d5" : "e4")) ? 0 : -1;
      const dark = ("abcdefgh".indexOf(sq[0]) + +sq[1]) % 2 === 1;
      b.className = ["sq", dark ? "dark" : "light", ring ? "ring" : "", ring && d.dropped ? "gone" : "",
        last && (last.slice(0, 2) === sq || last.slice(2, 4) === sq) ? "last" : "",
        view.picked === sq ? "picked" : "", targets.includes(sq) ? (c ? "take" : "target") : ""].filter(Boolean).join(" ");
      b.setAttribute("aria-label", sq + (c ? ` ${c < "a" ? "white" : "black"} ${NAMES[c.toLowerCase()]}` : ring && d.dropped ? " fallen" : " empty"));
      if (c) b.append(icon(c));
      if (f === 0) b.append(text("span", sq[1], "rank"));
      if (r === 7) b.append(text("span", sq[0], "file"));
      row.append(b);
    }
    cells.push(row);
  }
  board.replaceChildren(...cells);
  if (focus) board.querySelector(`[data-sq="${focus}"]`).focus();
}

function drawArrow() {
  const u = view.hover || (view.lines[0] && view.lines[0].pv[0]);
  const svg = $("arrows");
  svg.replaceChildren();
  if (!u) return;
  const p = (s) => {
    const x = "abcdefgh".indexOf(s[0]), y = 8 - +s[1];
    return view.flipped ? [7.5 - x, 7.5 - y] : [x + 0.5, y + 0.5];
  };
  const [x1, y1] = p(u.slice(0, 2)), [x2, y2] = p(u.slice(2, 4));
  const len = Math.hypot(x2 - x1, y2 - y1), dx = (x2 - x1) / len, dy = (y2 - y1) / len;
  const at = (a, b) => `${(x2 - dx * a - dy * b).toFixed(3)},${(y2 - dy * a + dx * b).toFixed(3)}`;
  const shaft = document.createElementNS("http://www.w3.org/2000/svg", "path");
  shaft.setAttribute("d", `M${x1 + dx * 0.25},${y1 + dy * 0.25}L${at(0.35, 0)}`);
  shaft.setAttribute("class", "shaft");
  const head = document.createElementNS("http://www.w3.org/2000/svg", "path");
  head.setAttribute("d", `M${at(0.05, 0)}L${at(0.42, 0.2)}L${at(0.42, -0.2)}Z`);
  head.setAttribute("class", "head");
  svg.append(shaft, head);
}

const plural = (n, word) => `${n} ${word}${n === 1 ? "" : "s"}`;

function drawDrop() {
  const d = describe(fenAt(game.at));
  const box = $("drop");
  box.replaceChildren();
  if (d.dropped || here.over) return void (box.hidden = true);
  box.hidden = false;
  const kings = {};
  for (const [s, c] of Object.entries(d.squares)) if (c.toLowerCase() === "k") kings[c] = s;
  const left = { K: DROP_MOVE - d.full + (d.white ? 1 : 0), k: DROP_MOVE - d.full + 1 };
  box.append(text("p", `The ring falls in ${plural(left.k, "move")}`, "drop-head"));
  for (const [k, name] of [["K", "White"], ["k", "Black"]]) {
    const row = document.createElement("div");
    row.className = "fall";
    const risk = onRing(kings[k]);
    row.append(text("span", name, "side"));
    row.append(text("span", risk ? `King on the ring, ${plural(left[k], "move")} to leave` : "King safe", risk ? "risk" : ""));
    const pieces = document.createElement("span");
    pieces.className = "falling";
    const list = Object.entries(d.squares).filter(([s, c]) => onRing(s) && (c < "a") === (k === "K") && c.toLowerCase() !== "k")
      .map(([, c]) => c).sort((a, b) => "qrbnp".indexOf(a.toLowerCase()) - "qrbnp".indexOf(b.toLowerCase()));
    pieces.setAttribute("role", "img");
    pieces.setAttribute("aria-label", list.length ? "On the ring: " + list.map((c) => NAMES[c.toLowerCase()]).join(", ") : "Nothing else on the ring");
    list.forEach((c) => pieces.append(icon(c)));
    row.append(pieces);
    box.append(row);
  }
}

function sanLine(moves, limit) {
  const g = play(fenAt(game.at), moves.slice(0, limit));
  const d = describe(fenAt(game.at));
  let n = d.full, white = d.white;
  return g.plies.map((p, i) => {
    const s = (white ? `${n}. ` : i === 0 ? `${n}... ` : "") + p.san + (p.drop ? " (ring falls)" : "");
    if (!white) n++;
    white = !white;
    return s;
  }).join(" ");
}

function verdict(e) {
  if (e.chance >= 0.9) return "White is winning.";
  if (e.chance >= 0.75) return "White is much better.";
  if (e.chance >= 0.6) return "White is better.";
  if (e.chance > 0.4) return "The game is about equal.";
  if (e.chance > 0.25) return "Black is better.";
  if (e.chance > 0.1) return "Black is much better.";
  return "Black is winning.";
}

function drawAnalysis() {
  const d = describe(fenAt(game.at));
  const say = $("say");
  const rows = [];
  if (here.over) {
    const how = { drop: "The ring fell with a king on it or with a king in check.", mate: "Checkmate.", stalemate: "Stalemate.", draw: "Draw by repetition or the 50 move rule." }[here.over];
    $("score").textContent = here.result.replace("1/2-1/2", "½–½").replace("-", "–");
    say.textContent = how;
    $("meta").textContent = "";
    $("lines").replaceChildren();
    gauge(here.result === "1-0" ? 1 : here.result === "0-1" ? 0 : 0.5);
    return drawArrow();
  }
  const names = Object.fromEntries(here.legal);
  const lines = view.lines.filter(Boolean);
  if (lines.length) {
    const best = whiteView(lines[0], d.white);
    $("score").textContent = best.text;
    gauge(best.chance);
    let s = verdict(best);
    if (lines[1] && lines[1].depth >= 8) {
      const gap = Math.abs(best.chance - whiteView(lines[1], d.white).chance);
      if (gap >= 0.15) s += ` ${names[lines[0].pv[0]]} is the only good move.`;
    }
    say.textContent = s;
    const k = lines[0].nodes;
    $("meta").textContent = `Depth ${lines[0].depth}, ${k > 1e6 ? (k / 1e6).toFixed(1) + " million" : Math.round(k / 1e3) + " thousand"} positions`;
  } else if (!view.paused) {
    say.textContent = "Thinking.";
    $("meta").textContent = "";
  } else say.textContent = "Paused.";
  const seen = new Set();
  for (const l of lines) {
    const u = l.pv[0];
    if (seen.has(u)) continue;
    seen.add(u);
    const v = whiteView(l, d.white);
    rows.push(moveRow(u, names[u], v, sanLine(l.pv, 9), rows.length === 0));
  }
  const want = Math.min(+$("count").value, here.legal.length, 5);
  while (rows.length < want && !view.paused) {
    const tr = document.createElement("tr");
    tr.className = "waiting";
    for (let i = 0; i < 4; i++) tr.append(document.createElement("td"));
    rows.push(tr);
  }
  $("lines").replaceChildren(...rows);
  drawArrow();
  drawGraph();
}

function gauge(x) {
  $("gauge").style.setProperty("--white", x);
  $("gauge").classList.toggle("flipped", view.flipped);
  $("gauge").setAttribute("aria-label", `White's expected score ${percent(x)}`);
}

function moveRow(u, name, v, extra, top) {
  const tr = document.createElement("tr");
  if (top) tr.className = "top";
  const cell = document.createElement("td");
  const b = text("button", name || u, "move");
  b.type = "button";
  b.dataset.play = u;
  cell.append(b);
  tr.append(cell, text("td", v.text, "n"), text("td", percent(v.chance), "n"), text("td", extra, typeof extra === "number" ? "n" : "pv"));
  tr.onpointerenter = () => ((view.hover = u), drawArrow());
  tr.onpointerleave = () => ((view.hover = null), drawArrow());
  return tr;
}

function drawBook() {
  const f = fenAt(game.at).split(" ");
  const found = DATA.book[[f[0], f[1], f[2], f[3], f[5]].join(" ")];
  const names = Object.fromEntries(here.legal);
  $("book-sheet").hidden = !Object.keys(DATA.book).length || +f[5] > DROP_MOVE;
  $("book-note").textContent = found ? "" : "This position is not in the book.";
  $("book").replaceChildren(...(found || []).filter(([u]) => names[u]).map(([u, cp, depth], i) => {
    const v = Math.abs(cp) > 20000 ? { text: cp > 0 ? "+M" : "−M", chance: cp > 0 ? 1 : 0 } : { text: signed(cp / 100), chance: chance(cp) };
    return moveRow(u, names[u], v, depth, i === 0);
  }));
}

function loss(i) {
  const a = game.evals.get(i - 1), b = game.evals.get(i);
  if (!a || !b || !a.checked || !(b.checked || i === game.plies.length)) return 0;
  const white = describe(fenAt(i - 1)).white;
  return Math.max(0, white ? a.chance - b.chance : b.chance - a.chance);
}

function drawGame() {
  const items = [];
  const first = describe(game.info.start);
  let li = null;
  game.plies.forEach((p, i) => {
    const d = describe(fenAt(i));
    if (d.white || !li) {
      li = document.createElement("li");
      li.append(text("span", d.full + ".", "no"));
      if (!d.white) li.append(text("span", "…"));
      items.push(li);
    }
    const b = text("button", p.san, "move");
    b.type = "button";
    b.dataset.at = i + 1;
    if (i + 1 === game.at) b.setAttribute("aria-current", "step");
    const lost = loss(i + 1);
    if (lost >= 0.1) {
      b.append(text("span", lost >= 0.2 ? "??" : "?", "mark"));
      b.title = `${lost >= 0.2 ? "Blunder" : "Mistake"}: gives up ${percent(lost)} of the expected score`;
    }
    li.append(b);
    if (p.drop) items.push(text("li", "The ring falls", "fell"));
  });
  $("moves").replaceChildren(...items);
  $("moves-note").textContent = game.plies.length ? "" : first.full === 1 ? "Play a move on the board, or load a game." : "Play a move to continue from this position.";
  $("review").hidden = !game.plies.length;
  $("return").hidden = !game.saved;
  const now = $("moves").querySelector("[aria-current]");
  if (now) $("moves").scrollTop = now.closest("li").offsetTop - 140;
  drawGraph();
}

function drawGraph() {
  const svg = $("graph");
  const n = game.plies.length;
  svg.style.display = n > 1 && game.evals.size > 1 ? "" : "none";
  if (n < 2) return;
  const x = (i) => (i / n) * 320, y = (c) => 88 - c * 86;
  const make = (tag, attrs) => {
    const e = document.createElementNS("http://www.w3.org/2000/svg", tag);
    for (const k in attrs) e.setAttribute(k, attrs[k]);
    return e;
  };
  const parts = [make("line", { x1: 0, x2: 320, y1: 45, y2: 45, class: "axis" })];
  const drop = game.plies.findIndex((p) => p.drop);
  if (drop >= 0) parts.push(make("rect", { x: x(drop + 1), y: 0, width: 320 - x(drop + 1), height: 90, class: "after" }));
  let path = "", open = false;
  for (let i = 0; i <= n; i++) {
    const e = game.evals.get(i) || (i === n && game.info.over ? { chance: { "1-0": 1, "0-1": 0 }[game.info.result] ?? 0.5 } : null);
    if (!e) {
      open = false;
      continue;
    }
    path += `${open ? "L" : "M"}${x(i).toFixed(1)},${y(e.chance).toFixed(1)}`;
    open = true;
  }
  parts.push(make("path", { d: path, class: "series" }), make("line", { x1: x(game.at), x2: x(game.at), y1: 0, y2: 90, class: "now" }));
  svg.replaceChildren(...parts);
}

function drawStudy() {
  $("study-sheet").hidden = !DATA.lines.length;
  $("study").replaceChildren(...DATA.lines.map((l) => {
    const li = document.createElement("li");
    const b = text("button", l.title, "move");
    b.type = "button";
    b.onclick = () => {
      stopReview();
      game.saved = null;
      game.evals.clear();
      setGame(START, l.moves.split(" "));
      go(game.at);
    };
    li.append(b, text("p", l.note));
    return li;
  }));
}

function refresh() {
  here = play(fenAt(game.at), []);
  if (game.at === game.plies.length) Object.assign(here, { over: game.info.over, result: game.info.result, legal: game.info.legal });
  drawBoard();
  drawDrop();
  drawBook();
  drawGame();
  think();
  drawAnalysis();
  const hash = game.info.start === START ? "#" + movesTo(game.plies.length).join(",") + (game.at < game.plies.length ? "@" + game.at : "") : "#fen=" + encodeURIComponent(game.info.start) + "&" + movesTo(game.plies.length).join(",");
  try {
    history.replaceState(null, "", hash);
  } catch (e) { /* some browsers refuse this for local files */ }
}

// ---------- input ----------

function startGame(g, at) {
  stopReview();
  game.saved = null;
  game.evals.clear();
  setGame(g.fen, g.moves, at);
  go(game.at);
}

const board = $("board");
let drag = null;
board.addEventListener("pointerdown", (e) => {
  const b = e.target.closest(".sq");
  if (!b || e.button) return;
  const sq = b.dataset.sq;
  if (view.picked && view.picked !== sq && tryMove(view.picked, sq)) return void e.preventDefault();
  const can = here.legal.some(([u]) => u.startsWith(sq));
  const again = view.picked === sq;
  view.picked = can ? sq : null;
  drawBoard();
  if (!can) return;
  drag = { sq, x: e.clientX, y: e.clientY, again, moved: false, img: board.querySelector(`[data-sq="${sq}"] img`) };
  e.preventDefault();
});
window.addEventListener("pointermove", (e) => {
  if (!drag) return;
  const dx = e.clientX - drag.x, dy = e.clientY - drag.y;
  if (!drag.moved && Math.hypot(dx, dy) < 5) return;
  drag.moved = true;
  drag.img.classList.add("held");
  drag.img.style.transform = `translate(${dx}px, ${dy}px)`;
});
window.addEventListener("pointerup", (e) => {
  if (!drag) return;
  const { sq, moved, again } = drag;
  drag = null;
  if (moved) {
    const over = document.elementsFromPoint(e.clientX, e.clientY).find((x) => x.classList.contains("sq"));
    if (!over || over.dataset.sq === sq || !tryMove(sq, over.dataset.sq)) drawBoard();
  } else if (again) {
    view.picked = null;
    drawBoard();
  }
});
window.addEventListener("pointercancel", () => ((drag = null), drawBoard()));
board.addEventListener("keydown", (e) => {
  const sq = e.target.dataset.sq;
  if (!sq) return;
  const step = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, 1], ArrowDown: [0, -1] }[e.key];
  if (step) {
    e.preventDefault();
    e.stopPropagation();
    const k = view.flipped ? -1 : 1;
    const f = "abcdefgh".indexOf(sq[0]) + step[0] * k, r = +sq[1] + step[1] * k;
    if (f >= 0 && f < 8 && r > 0 && r < 9) {
      e.target.tabIndex = -1;
      const n = board.querySelector(`[data-sq="${"abcdefgh"[f]}${r}"]`);
      n.tabIndex = 0;
      n.focus();
    }
  } else if (e.key === "Enter" || e.key === " ") {
    e.preventDefault();
    if (view.picked && view.picked !== sq && tryMove(view.picked, sq)) return;
    view.picked = view.picked !== sq && here.legal.some(([u]) => u.startsWith(sq)) ? sq : null;
    drawBoard();
  } else if (e.key === "Escape") {
    view.picked = null;
    drawBoard();
  }
});
document.addEventListener("keydown", (e) => {
  if (e.target.closest("textarea, select, input") || e.metaKey || e.ctrlKey || e.altKey) return;
  const i = { ArrowLeft: game.at - 1, ArrowRight: game.at + 1, Home: 0, End: game.plies.length }[e.key];
  if (i === undefined) return;
  e.preventDefault();
  go(i);
});
document.addEventListener("click", (e) => {
  const b = e.target.closest("[data-play], [data-at]");
  if (!b) return;
  view.hover = null;
  if (b.dataset.play) move(b.dataset.play);
  else go(+b.dataset.at);
});
$("first").onclick = () => go(0);
$("prev").onclick = () => go(game.at - 1);
$("next").onclick = () => go(game.at + 1);
$("last").onclick = () => go(game.plies.length);
$("new").onclick = () => startGame({ fen: START, moves: [] });
$("flip").onclick = () => {
  view.flipped = !view.flipped;
  drawBoard();
  drawArrow();
  $("gauge").classList.toggle("flipped", view.flipped);
};
$("cast").onclick = () => {
  const on = document.body.classList.toggle("cast");
  $("cast").setAttribute("aria-pressed", on);
  $("count").value = on ? "3" : "5";
  think();
  drawAnalysis();
};
$("return").onclick = () => {
  const s = game.saved;
  stopReview();
  game.saved = null;
  game.evals = s.evals;
  setGame(s.fen, s.moves, s.at);
  go(game.at);
};
$("count").onchange = () => (think(), drawAnalysis());
$("pause").onclick = () => {
  const kept = view.lines;
  view.paused = !view.paused;
  $("pause").textContent = view.paused ? "Resume" : "Pause";
  $("pause").setAttribute("aria-pressed", view.paused);
  think();
  if (view.paused) view.lines = kept;
  drawAnalysis();
};
$("review").onclick = review;
$("load-toggle").onclick = () => {
  const form = $("load");
  form.hidden = !form.hidden;
  $("load-toggle").setAttribute("aria-expanded", !form.hidden);
  if (!form.hidden) $("load-text").focus();
};
$("load").onsubmit = (e) => {
  e.preventDefault();
  $("load-error").textContent = "";
  try {
    startGame(parseGame($("load-text").value), 0);
    $("load").hidden = true;
    $("load-toggle").setAttribute("aria-expanded", false);
  } catch (err) {
    $("load-error").textContent = err.message;
  }
};

TrapDoor({ print() {}, printErr() {}, preRun: [(m) => m.FS.writeFile("/trapdoor.net", NET)] }).then((m) => {
  m.ccall("td_init", null, [], []);
  rules = m;
  const h = decodeURIComponent(location.hash.slice(1));
  const fen = h.startsWith("fen=") ? h.slice(4).split("&")[0] : START;
  const [list, at] = (h.startsWith("fen=") ? h.split("&")[1] || "" : h).split("@");
  drawStudy();
  startGame({ fen, moves: list ? list.split(",") : [] }, at === undefined ? undefined : +at);
}).catch(() => ($("say").textContent = "The engine could not start in this browser. Try a current version of Chrome, Firefox or Safari."));
