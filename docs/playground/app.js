"use strict";
// Draws what the C++ engine answers. No market rule is in this file: see playground/demo.hpp.

const SECOND = 1e9;
const OPEN = 34_200 * SECOND; // 9:30, in nanoseconds since midnight.
const MINUTES = 60;
const $ = id => document.getElementById(id);
const RULES = [
  { key: "naive", cls: "simple", name: "Simple rule" },
  { key: "queue", cls: "queue", name: "Real queue" },
];

const number = value => Math.round(value).toLocaleString("en-US");
const dollars = value => (value < 0 ? "−$" : "$") + number(Math.abs(value));
const cents = value => (value < 0 ? "−" : "+") + Math.abs(value).toFixed(2) + " ¢";
const percent = value => (100 * value).toFixed(1) + "%";
const price = raw => (raw / 10_000).toFixed(2);
const clock = ns => {
  const s = Math.floor(ns / SECOND);
  const two = value => String(value).padStart(2, "0");
  return `${Math.floor(s / 3600)}:${two(Math.floor(s / 60) % 60)}:${two(s % 60)}`;
};
const breathe = () => new Promise(done => setTimeout(done));

function html(tag, properties = {}, ...children) {
  const node = Object.assign(document.createElement(tag), properties);
  node.append(...children);
  return node;
}

// Every engine has its own memory, so the tabs don't disturb each other.
async function startEngine() {
  const module = await createEngine();
  return (name, ...values) => {
    const text = module.ccall(name, "string", values.map(v => typeof v), values);
    const answer = JSON.parse(text);
    if (answer.error) throw new Error(answer.error);
    return answer;
  };
}

function table(target, head, rows) {
  target.replaceChildren(
    html("thead", {}, html("tr", {}, ...head.map(text => html("th", { scope: "col", textContent: text })))),
    html("tbody", {}, ...rows.map(row => html("tr", {}, ...row.map(cell => html("td", {}, cell))))));
}

// ---------------------------------------------------------------- charts

function svg(tag, attributes, text) {
  const node = document.createElementNS("http://www.w3.org/2000/svg", tag);
  for (const [name, value] of Object.entries(attributes)) node.setAttribute(name, value);
  if (text !== undefined) node.textContent = text;
  return node;
}

function niceStep(range) {
  const rough = range / 4;
  const power = 10 ** Math.floor(Math.log10(rough));
  return [1, 2, 5, 10].map(m => m * power).find(step => step >= rough);
}

// One line for each rule. `labels` name the points, `ticks` are the indices to write below.
function lineChart({ title, labels, ticks, values, format, dots }) {
  const W = 820, H = 320, left = 70, right = 110, top = 12, bottom = 34;
  const all = RULES.flatMap(rule => values[rule.key]).concat(0);
  const step = niceStep(Math.max(...all) - Math.min(...all) || 1);
  const low = Math.floor(Math.min(...all) / step) * step;
  const high = Math.ceil(Math.max(...all) / step) * step;
  const x = i => left + (i / (labels.length - 1)) * (W - left - right);
  const y = v => top + ((high - v) / (high - low)) * (H - top - bottom);

  const root = svg("svg", { viewBox: `0 0 ${W} ${H}`, role: "img", "aria-label": title });
  for (let k = 0; k <= Math.round((high - low) / step); k++) {
    const value = Math.abs(low + k * step) < step / 1e6 ? 0 : low + k * step;
    root.append(svg("line", { x1: left, x2: W - right, y1: y(value), y2: y(value), class: value === 0 ? "zero" : "grid" }));
    root.append(svg("text", { x: left - 8, y: y(value) + 4, "text-anchor": "end" }, format(value)));
  }
  for (const i of ticks) {
    root.append(svg("text", { x: x(i), y: H - 8, "text-anchor": "middle" }, labels[i]));
  }
  const ends = RULES.map(rule => y(values[rule.key].at(-1)));
  const apart = 18 - Math.abs(ends[0] - ends[1]);
  RULES.forEach((rule, r) => {
    const line = values[rule.key];
    root.append(svg("polyline", { points: line.map((v, i) => `${x(i)},${y(v)}`).join(" "), class: "s-" + rule.cls }));
    if (dots) line.forEach((v, i) => root.append(svg("circle", { cx: x(i), cy: y(v), r: 4.5, class: "dot-" + rule.cls })));
    const upper = ends[r] < ends[1 - r] || (ends[r] === ends[1 - r] && r === 0);
    const shift = apart > 0 ? (upper ? -apart / 2 : apart / 2) : 0;
    root.append(svg("text", { x: W - right + 10, y: ends[r] + 4 + shift, class: "end" }, rule.name));
  });

  const cross = svg("line", { y1: top, y2: H - bottom, class: "cross", visibility: "hidden" });
  const tip = html("div", { className: "tip", hidden: true });
  root.append(cross);
  const figure = html("figure", {}, html("figcaption", { textContent: title }), key(), root, tip);
  root.addEventListener("pointermove", event => {
    const box = root.getBoundingClientRect();
    const at = ((event.clientX - box.left) / box.width) * W;
    const i = Math.max(0, Math.min(labels.length - 1, Math.round(((at - left) / (W - left - right)) * (labels.length - 1))));
    cross.setAttribute("x1", x(i));
    cross.setAttribute("x2", x(i));
    cross.setAttribute("visibility", "visible");
    tip.hidden = false;
    tip.replaceChildren(html("strong", { textContent: labels[i] }),
      ...RULES.map(rule => html("div", { textContent: `${rule.name}: ${format(values[rule.key][i])}` })));
    const spot = (x(i) / W) * box.width;
    tip.style.left = `${spot + tip.offsetWidth + 16 > box.width ? spot - tip.offsetWidth - 10 : spot + 10}px`;
    tip.style.top = `${root.offsetTop + 10}px`;
  });
  root.addEventListener("pointerleave", () => {
    tip.hidden = true;
    cross.setAttribute("visibility", "hidden");
  });
  return figure;
}

function key() {
  return html("p", { className: "key" }, ...RULES.map(rule => {
    const swatch = html("i");
    swatch.style.background = `var(--${rule.cls})`;
    return html("span", {}, swatch, rule.name);
  }));
}

function compare(head, rows) {
  const node = html("table");
  table(node, [head, ...RULES.map(rule => rule.name)], rows);
  return html("div", { className: "scroll" }, node);
}

// ---------------------------------------------------------------- stand in the queue

const queueTab = {
  seed: 1,
  playing: true,
  now: 0,
  drawn: 0,
  orders: [], // What the visitor sent: { time, side, price, qty, cancel }.
  fates: null, // The engine's answer for all of them, future included. Only `known` reads it.
  reached: new Set(),

  open(call) {
    this.call = call;
    call("demo_open", this.seed, MINUTES);
    this.now = OPEN + 60 * SECOND;
    this.orders = [];
    this.fates = null;
    this.showOrders();
    this.draw();
    $("market").textContent = `made-up market ${this.seed}`;
  },

  ask() {
    const text = this.orders.map(o => `${o.time} ${o.side} ${o.price} ${o.qty} ${o.cancel}`).join("\n");
    this.fates = this.call("demo_orders", text);
  },

  // What can be known about order `i` by now: the engine has already worked out the rest.
  known(i, rule) {
    const fate = this.fates[rule][i];
    const fills = fate.fills.filter(fill => fill[0] <= this.now);
    const filled = fills.reduce((sum, fill) => sum + fill[2], 0);
    const ended = fate.finished > 0 && fate.finished <= this.now;
    const path = fate.ahead.filter(step => step[0] <= this.now);
    return {
      filled,
      time: fills.at(-1)?.[0],
      state: filled === this.orders[i].qty ? "filled" : ended ? fate.status : "waiting",
      ahead: path.at(-1)?.[1],
      first: path[0]?.[1],
    };
  },

  waiting(i) {
    return RULES.some(rule => this.known(i, rule.key).state === "waiting");
  },

  send(side, priceRaw) {
    this.orders.push({ time: this.now, side, price: priceRaw, qty: 100, cancel: 0 });
    this.reached.add("sent");
    this.ask();
    this.showOrders();
    this.draw();
  },

  cancel(i) {
    this.orders[i].cancel = this.now;
    this.reached.add("ended");
    this.ask();
    this.showOrders();
    this.draw();
  },

  tick(passed) {
    if (!this.playing || !this.call) return;
    const end = OPEN + MINUTES * 60 * SECOND;
    this.now = Math.min(end, Math.round(this.now + passed * 1e6 * Number($("speed").value)));
    if (performance.now() - this.drawn > 60) this.draw();
    if (this.now === end) {
      this.playing = false;
      this.draw();
      $("pause").disabled = true;
      $("market").textContent = `made-up market ${this.seed} has closed`;
    }
  },

  draw() {
    this.drawn = performance.now();
    const book = this.call("demo_view", this.now);
    $("clock").textContent = clock(this.now);
    const mine = new Map();
    this.orders.forEach((order, i) => {
      if (this.waiting(i)) mine.set(order.side + order.price, i);
    });
    const traded = new Set(book.trades.map(trade => trade[1] + trade[2]));
    const shown = [...book.bids.slice(0, 5), ...book.asks.slice(0, 5)];
    const most = Math.max(3000, ...shown.map(level => level[1]));
    const asks = book.asks.slice(0, 5).map(level => ["S", level]).reverse();
    const bids = book.bids.slice(0, 5).map(level => ["B", level]);
    this.fillLadder(asks, bids, { mine, traded, most });
    this.showLatest();
    this.showSteps();
    if (this.fates) this.showOrders();
  },

  // Rows are reused: a button that is replaced under the pointer loses its click.
  fillLadder(asks, bids, seen) {
    const ladder = $("ladder");
    if (!ladder.children.length) {
      const row = () => {
        const button = html("button", { type: "button" });
        const node = html("div", { className: "level" }, html("span", { className: "price" }),
          html("span", { className: "qty" }), html("span", { className: "line" }), button);
        node.setAttribute("role", "row");
        button.addEventListener("click", () => node.act());
        return node;
      };
      ladder.append(...Array.from({ length: 5 }, row), html("div", { className: "mid" }), ...Array.from({ length: 5 }, row));
    }
    const rows = [...ladder.children];
    for (let k = 0; k < 5; k++) {
      this.fillRow(rows[4 - k], asks[asks.length - 1 - k], seen);
      this.fillRow(rows[6 + k], bids[k], seen);
    }
    const bid = bids[0]?.[1][0];
    const ask = asks.at(-1)?.[1][0];
    rows[5].textContent = bid && ask
      ? `Sellers above, buyers below. The gap is ${Math.round((ask - bid) / 100)} cent${ask - bid === 100 ? "" : "s"}.`
      : "One side is empty.";
  },

  fillRow(node, entry, { mine, traded, most }) {
    node.style.visibility = entry ? "visible" : "hidden";
    if (!entry) return;
    const [side, [raw, qty]] = entry;
    const [priceCell, qtyCell, line, button] = node.children;
    const i = mine.get(side + raw);
    priceCell.textContent = price(raw);
    qtyCell.textContent = number(qty);
    node.classList.toggle("hit", traded.has(side + raw));
    const part = (shares, cls) => {
      const piece = html("i", { className: cls });
      piece.style.width = `${(94 * shares) / most}%`;
      return piece;
    };
    if (i === undefined) {
      line.replaceChildren(part(qty, ""));
      button.textContent = side === "B" ? "Buy" : "Sell";
      button.ariaLabel = `${button.textContent} 100 shares at ${price(raw)}`;
      node.act = () => this.send(side, raw);
    } else {
      const ahead = Math.min(qty, this.known(i, "queue").ahead ?? qty);
      line.replaceChildren(part(ahead, "ahead"), part(this.orders[i].qty, "you"), part(qty - ahead, ""));
      button.textContent = "Cancel";
      button.ariaLabel = `Cancel your order at ${price(raw)}`;
      node.act = () => this.cancel(i);
    }
  },

  verdict(i, rule) {
    const known = this.known(i, rule);
    const after = `${Math.max(0, (known.time - this.orders[i].time) / SECOND).toFixed(1)} s`;
    if (known.state === "filled") return { big: `Filled after ${after}`, small: `at $${price(this.orders[i].price)}` };
    if (known.state === "waiting") {
      if (rule === "naive") return { big: "Waiting", small: "Fills as soon as anyone trades at your price." };
      if (known.ahead === undefined) return { big: "Waiting", small: "On its way to the exchange." };
      return {
        big: known.ahead === 0 ? "You are next" : `${number(known.ahead)} shares ahead`,
        small: `${number(known.first)} were ahead when you joined.`,
      };
    }
    const part = known.filled ? ` after ${known.filled} shares` : ", nothing traded";
    return { big: known.state === "rejected" ? "Rejected" : "Cancelled" + part, small: "" };
  },

  showLatest() {
    const i = this.orders.length - 1;
    if (i < 0) {
      if (!$("mine").children.length || this.latest !== -1) {
        $("mine").replaceChildren(html("p", { className: "mute", textContent: "None yet. Press Buy next to a price." }));
      }
      this.latest = -1;
      return;
    }
    const verdicts = RULES.map(rule => this.verdict(i, rule.key));
    const text = JSON.stringify([i, verdicts]);
    if (text === this.latest) return; // Unchanged: don't make screen readers say it again.
    this.latest = text;
    $("mine").replaceChildren(...RULES.map((rule, r) =>
      html("div", { className: `card ${rule.cls}` },
        html("h3", { textContent: rule.key === "naive" ? "What a simple backtest says" : "What the real queue allows" }),
        html("p", { className: "big", textContent: verdicts[r].big }),
        html("p", { className: "mute", textContent: verdicts[r].small }))));
  },

  showOrders() {
    const rows = this.orders.map((order, i) => [
      clock(order.time), order.side === "B" ? "Buy" : "Sell", price(order.price),
      ...RULES.map(rule => this.verdict(i, rule.key).big),
    ]).reverse();
    const text = JSON.stringify(rows);
    if (text === this.listed) return;
    this.listed = text;
    if (rows.length) table($("all"), ["Sent", "Side", "Price", ...RULES.map(rule => rule.name)], rows);
    else $("all").replaceChildren(html("tbody", {}, html("tr", {}, html("td", { className: "mute", textContent: "Nothing sent yet." }))));
  },

  steps: [
    ["sent", "Join the line", "Press Buy on the first line below the gap. Your 100 shares go to the back of the queue: blue is ahead of you, yellow is you."],
    ["moved", "Watch the blue part shrink", "Shares ahead of you trade or are cancelled. New orders go behind you."],
    ["early", "See the simple rule fill too soon", "It says “filled” when anyone trades at your price, though others were first. If the price moves away instead, cancel and join again."],
    ["ended", "Wait for your turn, or cancel", "The real queue fills you only when everyone ahead is gone."],
    ["ran", "See it over hundreds of orders", "One order proves nothing."],
  ],

  showSteps() {
    this.orders.forEach((order, i) => {
      const queue = this.known(i, "queue");
      if (queue.ahead < queue.first) this.reached.add("moved");
      if (queue.state === "waiting" && this.known(i, "naive").state === "filled") this.reached.add("early");
      if (queue.state !== "waiting") this.reached.add("ended");
    });
    const next = this.steps.findIndex(([id]) => !this.reached.has(id));
    const state = [...this.reached].join() + next;
    if (state === this.stepped) return;
    this.stepped = state;
    $("steps").replaceChildren(...this.steps.map(([id, title, text], k) => {
      const item = html("li", { className: k === next ? "now" : this.reached.has(id) ? "done" : "" },
        html("strong", { textContent: title }), html("p", { textContent: text }));
      item.dataset.n = k + 1;
      if (id === "ran") item.append(html("button", { type: "button", className: "primary", textContent: "Compare over 20 markets", onclick: () => { location.hash = "backtest"; } }));
      return item;
    }));
  },
};

// ---------------------------------------------------------------- two kinds of backtest

const HORIZONS = ["at once", "10 ms", "0.1 s", "1 s", "10 s"];

async function runBacktests(call) {
  const count = Number($("bt-count").value);
  const hold = Number($("bt-hold").value) * 1000;
  const button = $("bt-form").querySelector("button");
  button.disabled = true;
  try {
    const sums = Object.fromEntries(RULES.map(rule => [rule.key, { orders: 0, complete: 0, shares: 0, marks: [0, 0, 0, 0, 0], ahead: 0 }]));
    let better = 0;
    let messages = 0;
    for (let seed = 1; seed <= count; seed++) {
      $("bt-state").textContent = `Market ${seed} of ${count}`;
      await breathe();
      call("demo_open", seed, MINUTES);
      messages += call("demo_view", OPEN + MINUTES * 60 * SECOND).messages;
      const answer = call("demo_backtest", hold);
      for (const rule of RULES) {
        const one = answer[rule.key];
        const sum = sums[rule.key];
        sum.orders += one.orders;
        sum.complete += one.complete;
        sum.shares += one.shares;
        sum.ahead += one.ahead / count;
        one.mark_outs.forEach((mark, i) => { sum.marks[i] += mark * one.shares; });
      }
      better += answer.naive.mark_outs[3] > answer.queue.mark_outs[3] ? 1 : 0;
    }
    $("bt-state").textContent = `${number(messages)} messages replayed`;
    queueTab.reached.add("ran");
    const marks = Object.fromEntries(RULES.map(({ key }) => [key, sums[key].marks.map(m => (sums[key].shares ? m / sums[key].shares : 0))]));
    const { naive, queue } = sums;
    const extra = queue.complete ? naive.complete / queue.complete - 1 : 0;
    $("bt-result").replaceChildren(
      html("p", {}, html("strong", { textContent: `The simple rule fills ${percent(extra)} more bids, and its fills look better. ` }),
        `After one second it was ahead in ${better} of ${count} market${count === 1 ? "" : "s"}.`),
      compare("", [
        ["Bids sent", ...RULES.map(({ key }) => number(sums[key].orders))],
        ["Filled completely", ...RULES.map(({ key }) => `${number(sums[key].complete)} (${percent(sums[key].complete / sums[key].orders)})`)],
        ["Gain per share, at once", ...RULES.map(({ key }) => cents(marks[key][0]))],
        ["Gain per share, after 1 s", ...RULES.map(({ key }) => cents(marks[key][3]))],
      ]),
      lineChart({ title: "Cents gained per share, by time after the fill", labels: HORIZONS, ticks: [0, 1, 2, 3, 4], values: marks, format: v => v.toFixed(1).replace("-", "−") + " ¢", dots: true }),
      html("p", { textContent: "Why: the simple rule also counts fills you wouldn't have got, because someone else was first. You do get the fill when the whole queue is swept away, which is just when the price is about to move against you. Traders call that adverse selection." }));
  } finally {
    button.disabled = false;
  }
}

// ---------------------------------------------------------------- break the feed

const FEED_MINUTES = 10;
const FAULTS = {
  lost: "Lose a message",
  twice: "Send a message twice",
  side: "Swap buy and sell",
  price: "Change a price by 10 cents",
  shares: "Change the number of shares",
  bit: "Flip one bit",
  cut: "Cut the feed off",
};

function checkOne(call) {
  const answer = call("feed_check", 1 + Math.floor(Math.random() * 1e6), FEED_MINUTES, $("fault").value);
  const later = answer.first - answer.damaged;
  const nodes = [];
  if (answer.caught) {
    const when = answer.first === 0 ? "at the final check" : later <= 0 ? "at once" : `${number(later)} message${later === 1 ? "" : "s"} later`;
    nodes.push(html("p", {}, html("span", { className: "good", textContent: "✓ Noticed " }), when + "."));
  } else {
    nodes.push(html("p", {}, html("span", { className: "wrong", textContent: "✗ Not noticed. " }),
      "The feed still describes a possible market, so no check can object. A real feed handler also compares with a second copy of the feed."));
  }
  const total = Math.max(answer.messages, answer.damaged);
  const track = html("div", { className: "track" });
  const mark = (at, cls, place, text) => {
    const share = (100 * at) / total;
    const line = html("b", { className: cls });
    line.style.left = `${share}%`;
    const label = html("span", { className: place, textContent: text });
    label.style[share > 55 ? "right" : "left"] = `${share > 55 ? 100 - share : share}%`;
    track.append(line, label);
  };
  mark(answer.damaged, "", "over", `damaged: message ${number(answer.damaged)}`);
  if (answer.first) mark(answer.first, "caught", "under", `noticed: message ${number(answer.first)}`);
  nodes.push(html("p", { className: "mute", textContent: answer.what + "." }), track);
  if (answer.problems.length) {
    nodes.push(html("p", { textContent: "What the engine wrote:" }), html("pre", { textContent: answer.problems.slice(0, 4).join("\n") }));
  } else if (answer.stopped) {
    nodes.push(html("p", { textContent: "The parser stopped: the message's length or contents are impossible." }));
  }
  $("feed-result").replaceChildren(...nodes);
}

async function blindTest(call) {
  const button = $("blind");
  button.disabled = true;
  const squares = html("div", { className: "squares" });
  const result = html("div");
  $("blind-result").replaceChildren(squares, result);
  const count = { healthy: 0, alarms: 0, damaged: 0, caught: 0 };
  const missed = {};
  try {
    const kinds = Object.keys(FAULTS);
    for (let i = 1; i <= 60; i++) {
      const fault = Math.random() < 0.5 ? "none" : kinds[Math.floor(Math.random() * kinds.length)];
      const { caught, what } = call("feed_check", 1 + Math.floor(Math.random() * 1e6), FEED_MINUTES, fault);
      const healthy = fault === "none";
      const right = caught !== healthy;
      if (healthy) {
        count.healthy++;
        if (caught) count.alarms++;
      } else {
        count.damaged++;
        if (caught) count.caught++;
        else missed[FAULTS[fault]] = (missed[FAULTS[fault]] ?? 0) + 1;
      }
      squares.append(html("i", { className: right ? "ok" : "bad", textContent: right ? "✓" : "✗", title: healthy ? "healthy" : what }));
      $("blind-state").textContent = `Feed ${i} of 60`;
      await breathe();
    }
    $("blind-state").textContent = "";
    const list = Object.entries(missed).map(([name, n]) => `${name.toLowerCase()} (${n})`).join(", ");
    result.replaceChildren(html("p", {},
      html("strong", { textContent: `${count.caught} of ${count.damaged} damaged feeds noticed, ${count.alarms} false alarm${count.alarms === 1 ? "" : "s"} on ${count.healthy} healthy ones. ` }),
      list ? `Missed: ${list}. Those feeds still describe a possible market.` : ""));
  } finally {
    button.disabled = false;
  }
}

async function measureSpeed() {
  $("race").disabled = true;
  $("race-out").textContent = "Measuring…";
  await breathe();
  try {
    const module = await createEngine();
    module.ccall("speed_prepare", null, [], []);
    let best = 0;
    let messages = 0;
    for (let i = 0; i < 7; i++) {
      await breathe();
      const start = performance.now();
      messages = module.ccall("speed_run", "number", [], []);
      best = Math.max(best, messages / (performance.now() - start) / 1000);
    }
    $("race-out").textContent = `${best.toFixed(1)} million messages a second (${number(messages)} messages, best of 7).`;
  } finally {
    $("race").disabled = false;
  }
}

// ---------------------------------------------------------------- the real day

function showRealDay() {
  const pick = [$("r-symbol").value, $("r-strategy").value, $("r-delay").value].join("|");
  const runs = Object.fromEntries(RULES.map(rule => [rule.key, REAL_DAY[`${pick}|${rule.key}`]]));
  const labels = runs.naive.curve.map((_, i) => clock(OPEN + i * 300 * SECOND).slice(0, -3));
  const values = Object.fromEntries(RULES.map(rule => [rule.key, runs[rule.key].curve]));
  const row = (name, field, format) => [name, ...RULES.map(rule => format(runs[rule.key][field]))];
  const gap = runs.naive.profit - runs.queue.profit;
  $("real-result").replaceChildren(
    html("p", {}, html("strong", { textContent: gap >= 0
      ? `The simple rule overstates the day's result by ${dollars(gap)}.`
      : `Here the simple rule shows ${dollars(-gap)} less.` })),
    lineChart({ title: "Profit after fees, through the day", labels, ticks: labels.map((_, i) => i).filter(i => i % 12 === 6), values, format: dollars }),
    compare("", [
      row("Profit after fees", "profit", dollars),
      row("Shares traded", "shares", number),
      row("Profit per share", "cents", cents),
      row("Fill rate", "fill_rate", percent),
      row("Gain per share, at once", "at_once", cents),
      row("Gain per share, after 1 s", "after_1s", cents),
    ]));
}

// ---------------------------------------------------------------- the page

function showTab() {
  const names = [...document.querySelectorAll("main.tab")].map(tab => tab.id);
  const chosen = names.includes(location.hash.slice(1)) ? location.hash.slice(1) : names[0];
  for (const name of names) $(name).hidden = name !== chosen;
  for (const link of document.querySelectorAll(".tabs a")) {
    if (link.hash === "#" + chosen) link.setAttribute("aria-current", "page");
    else link.removeAttribute("aria-current");
  }
  scrollTo(0, 0);
  if (chosen === "backtest" && !$("bt-result").children.length && window.ready) $("bt-form").requestSubmit();
}

function guard(work) {
  return async event => {
    event?.preventDefault();
    try {
      await work(event);
    } catch (error) {
      $("trouble").textContent = `Something went wrong: ${error.message}`;
      $("trouble").hidden = false;
    }
  };
}

guard(async () => {
  for (const [value, text] of Object.entries(FAULTS)) $("fault").append(new Option(text, value));
  addEventListener("hashchange", showTab);
  showTab();
  showRealDay();
  $("real-form").addEventListener("change", showRealDay);
  $("real-form").addEventListener("submit", event => event.preventDefault());
  $("bt-hold").addEventListener("input", () => { $("bt-hold-out").textContent = $("bt-hold").value + " s"; });

  const live = await startEngine();
  const work = await startEngine();
  $("bt-form").addEventListener("submit", guard(() => runBacktests(work)));
  $("feed-form").addEventListener("submit", guard(() => checkOne(work)));
  $("blind").addEventListener("click", guard(() => blindTest(work)));
  $("race").addEventListener("click", guard(measureSpeed));

  const setPlaying = playing => {
    queueTab.playing = playing;
    $("pause").textContent = playing ? "Pause" : "Play";
  };
  $("pause").addEventListener("click", () => setPlaying(!queueTab.playing));
  $("fresh").addEventListener("click", guard(() => {
    queueTab.seed++;
    queueTab.open(live);
    $("pause").disabled = false;
    setPlaying(true);
  }));
  queueTab.open(live);
  window.ready = true;
  showTab();

  let last = performance.now();
  const frame = now => {
    // A page in the background gets no frames. The market then waits as well.
    if (!$("queue").hidden) queueTab.tick(Math.min(100, now - last));
    last = now;
    requestAnimationFrame(frame);
  };
  requestAnimationFrame(frame);
})();
