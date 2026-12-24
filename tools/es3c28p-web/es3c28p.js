import init, { WasmEmulator } from "./pkg/esp_emu.js";
import { CosimPump } from "./cosim.js";

const FIRMWARE_URL = "./lcdwiki_es3c28p_demo.bin";
const BOARD_URL = "./board.json";
const PART_NAMES = ["display", "touch", "codec", "led", "battery"];

const $ = (id) => document.getElementById(id);
const logEl = $("log");
const put = (s, cls = "") => {
  const d = document.createElement("div");
  if (cls) d.className = cls;
  d.textContent = s;
  logEl.appendChild(d);
  while (logEl.childElementCount > 600) logEl.firstChild.remove();
  logEl.scrollTop = logEl.scrollHeight;
  $("last-line").textContent = "· " + s;
};

function status(text, kind = "") {
  $("status").textContent = text;
  $("status-dot").className = "dot " + kind;
}
function fail(text) {
  status("failed", "warn");
  put(text, "warn");
}

// --- wires: a line from each card to the device, moving while it carries ------

const wires = {};
function layWires() {
  const svg = $("wires");
  const box = svg.getBoundingClientRect();
  const dev = $("body").getBoundingClientRect();
  for (const side of ["left", "right"]) {
    const cards = [...$(side).querySelectorAll("[data-wire]")];
    cards.forEach((card, i) => {
      const c = card.getBoundingClientRect();
      const [x1, x2] = side === "left" ? [c.right, dev.left] : [c.left, dev.right];
      const y1 = c.top + c.height / 2;
      const y2 = dev.top + dev.height * (0.2 + (0.6 * (i + 0.5)) / cards.length);
      const mid = (x1 + x2) / 2;
      const name = card.dataset.wire;
      wires[name] ??= svg.appendChild(document.createElementNS("http://www.w3.org/2000/svg", "path"));
      wires[name].setAttribute("d", `M${x1 - box.left} ${y1 - box.top} C${mid - box.left} ${y1 - box.top}, ${mid - box.left} ${y2 - box.top}, ${x2 - box.left} ${y2 - box.top}`);
    });
  }
}
new ResizeObserver(layWires).observe($("stage"));
const pulses = {};
/** Light a wire for a moment. */
function pulse(name, ms = 260) {
  wires[name]?.classList.add("on");
  clearTimeout(pulses[name]);
  pulses[name] = setTimeout(() => wires[name]?.classList.remove("on"), ms);
}

// --- the screen ---------------------------------------------------------------

const canvas = $("screen");
const ctx = canvas.getContext("2d");
const [W, H] = [canvas.width, canvas.height];
ctx.fillRect(0, 0, W, H);
let frames = 0;

/** What the panel handed out: first row, row count, width, height as 16-bit words, then rows of RGBA. */
function draw(bytes) {
  const v = new DataView(bytes.buffer, bytes.byteOffset, 8);
  const [first, rows, width, height] = [v.getUint16(0, true), v.getUint16(2, true), v.getUint16(4, true), v.getUint16(6, true)];
  if (width !== W || height !== H || rows === 0) return;
  const rgba = new Uint8ClampedArray(bytes.buffer, bytes.byteOffset + 8, rows * width * 4);
  ctx.putImageData(new ImageData(rgba, width, rows), 0, first);
  frames++;
}

async function fetchBytes(url) {
  try {
    const res = await fetch(url, { cache: "no-store" });
    return res.ok ? await res.arrayBuffer() : null;
  } catch {
    return null;
  }
}

// --- start the board ----------------------------------------------------------

let rendering = false;

$("start").onclick = async () => {
  $("start").disabled = true;
  status("loading");
  try {
    const boardResponse = await fetch(BOARD_URL, { cache: "no-store" });
    if (!boardResponse.ok) throw new Error(`could not fetch board.json: HTTP ${boardResponse.status}`);
    const board = await boardResponse.json();
    for (const name of PART_NAMES) {
      if (!board.parts?.[name]?.module) throw new Error(`board.json has no ${name} part`);
    }
    const [fw, ...modules] = await Promise.all([
      fetchBytes(FIRMWARE_URL),
      ...PART_NAMES.map((name) => fetchBytes(`./${board.parts[name].module}`)),
    ]);
    if (!fw) throw new Error("the firmware is missing beside this page");
    if (modules.some((m) => !m)) throw new Error("a part is missing beside this page");

    await init();
    const emu = new WasmEmulator("esp32s3");
    emu.set_psram_size(8 * 1024 * 1024);
    emu.load_default_rom();
    emu.load_firmware(new Uint8Array(fw));

    // Each part in its own worker, loaded by the generic host.
    const attached = new Set();
    const parts = {};
    PART_NAMES.forEach((name, i) => {
      const at = board.parts[name];
      const worker = new Worker("./part-worker.js", { type: "module" });
      const chan = new MessageChannel();
      worker.onmessage = (ev) => {
        const m = ev.data;
        if (m.type === "ready") {
          attached.add(name);
          $(`${name}-note`).textContent = "Ready.";
        } else if (m.type === "rendered") {
          if (name !== "display") return;
          rendering = false;
          if (m.bytes) draw(m.bytes);
        } else if (m.type === "error") {
          // A render that failed has no `rendered` reply: ask again next frame.
          if (name === "display") rendering = false;
          fail(`${name}: ${m.text}`);
        }
      };
      parts[name] = { worker, chan, at, module: modules[i] };
    });
    const send = (name, kind, wire = name) => { parts[name].worker.postMessage({ type: "input", kind }); pulse(wire); };
    const pump = new CosimPump(
      emu,
      Object.fromEntries(Object.entries(parts).map(([n, p]) => [n, { port: p.chan.port1, worker: p.worker }])),
    );
    for (const p of Object.values(parts)) {
      const config = { pins: p.at.pins || {}, ...(p.at.addr !== undefined ? { addr: p.at.addr } : {}) };
      p.worker.postMessage({ type: "start", port: p.chan.port2, module: p.module, config }, [p.chan.port2, p.module]);
    }
    if (!(await pump.pumpUntil(() => attached.size === Object.keys(parts).length, 15000))) {
      throw new Error("the five parts did not all attach within 15 s");
    }
    put(`board: ${Object.keys(parts).join(", ")} attached`, "dim");

    parts.display.worker.postMessage({ type: "input", kind: "redraw" });
    pump.start((out) => {
      for (const raw of out.split("\n")) {
        const line = raw.trimEnd();
        if (!line) continue;
        put(line, /^E \(/.test(line) ? "warn" : "");
      }
    }, (e) => fail(String((e && e.message) || e)));

    status("running", "ok");

    // --- touch: the pointer on the glass is a finger on the panel ---------------

    const at = (ev) => {
      const r = canvas.getBoundingClientRect();
      const x = Math.round(((ev.clientX - r.left) / r.width) * W);
      const y = Math.round(((ev.clientY - r.top) / r.height) * H);
      return `${Math.max(0, Math.min(W - 1, x))},${Math.max(0, Math.min(H - 1, y))}`;
    };
    let down = false;
    canvas.addEventListener("pointerdown", (ev) => {
      if (ev.button !== 0) return;
      canvas.setPointerCapture(ev.pointerId);
      down = true;
      send("touch", "down:" + at(ev));
    });
    canvas.addEventListener("pointermove", (ev) => { if (down) send("touch", "move:" + at(ev)); });
    const lift = () => { if (down) { down = false; send("touch", "up"); } };
    canvas.addEventListener("pointerup", lift);
    canvas.addEventListener("pointercancel", lift);

    // --- the picture, and the numbers ---------------------------------------------

    // One request at a time: asked again only once the last was answered.
    const frame = () => {
      if (!rendering) {
        rendering = true;
        parts.display.worker.postMessage({ type: "render" });
      }
      requestAnimationFrame(frame);
    };
    requestAnimationFrame(frame);

    let [lastFrames, lastWall] = [frames, performance.now()];
    setInterval(() => {
      const wall = performance.now();
      $("fps").textContent = `${Math.round(((frames - lastFrames) * 1000) / (wall - lastWall))} fps`;
      [lastFrames, lastWall] = [frames, wall];
    }, 1000);
  } catch (e) {
    fail(String((e && e.message) || e));
  }
};
