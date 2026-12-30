// The published WebAssembly must give the same answers as the normal C++ program, letter for
// letter. Run by `make site-test`:  node same_answers.mjs ENGINE_JS NATIVE_PROGRAM
import { execFileSync } from "node:child_process";
import { createRequire } from "node:module";
import { resolve } from "node:path";

const [engineFile, native] = process.argv.slice(2);
const engine = await createRequire(import.meta.url)(resolve(engineFile))();
const call = (name, ...values) =>
  engine.ccall(name, "string", values.map(v => typeof v), values);
const program = (...values) =>
  execFileSync(native, values.map(String), { encoding: "utf8", maxBuffer: 1e8 }).trimEnd();

let compared = 0;
function same(what, web, normal) {
  compared++;
  if (web !== normal || web.startsWith('{"error"')) {
    console.error(`${what} differs:\n  web    ${web.slice(0, 400)}\n  native ${normal.slice(0, 400)}`);
    process.exit(1);
  }
}

const OPEN = 34_200e9;
const at = seconds => OPEN + seconds * 1e9;
for (const seed of [1, 2, 3, 77]) {
  call("demo_open", seed, 20);
  for (const seconds of [0, 61.5, 600, 5, 1200]) { // Back to 5: it must start again.
    same(`view ${seed} ${seconds}`, call("demo_view", at(seconds)), program("view", seed, 20, at(seconds)));
  }
  const { bids, asks } = JSON.parse(call("demo_view", at(60)));
  const orders = [
    `${at(60)} B ${bids[0][0]} 100 0`,
    `${at(60)} S ${asks[1][0]} 300 ${at(500)}`,
    `${at(90)} B ${asks[0][0] + 100} 5000 0`, // Trades on arrival.
  ].join("\n");
  same(`orders ${seed}`, call("demo_orders", orders), program("orders", seed, 20, orders));
  same(`backtest ${seed}`, call("demo_backtest", 5000), program("backtest", seed, 20, 5000));
}
for (const fault of ["none", "lost", "twice", "shares", "price", "side", "bit", "cut"]) {
  for (let seed = 1; seed <= 12; seed++) {
    same(`feed ${fault} ${seed}`, call("feed_check", seed, 10, fault), program("feed", seed, 10, fault));
  }
}
console.log(`${compared} answers are the same in the browser build and the native build`);
