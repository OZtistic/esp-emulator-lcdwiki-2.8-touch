import init, { WasmEmulator } from "./pkg/esp_emu.js";
import { CosimPump } from "./cosim.js";

const FIRMWARE_URL = "./lcdwiki_es3c28p_demo.bin";
const BOARD_URL = "./board.json";
const PART_NAMES = ["display", "touch", "codec", "led", "battery"];

const $ = (id) => document.getElementById(id);
const logEl = $("log");

// --- log: colour, wrap, pause, clear, save ------------------------------------

const ERROR_WORDS = ["error", "panic", "assert", "guru meditation", "timed out", "failed", "stalled", "abort"];
function lineClass(line) {
  const t = line.trim();
  const lower = t.toLowerCase();
  if (ERROR_WORDS.some((w) => lower.includes(w))) return "err";
  if (lower.includes("warning") || t.startsWith("W (") || t.startsWith("E (")) return "warn";
  if (t.startsWith("STAGE:")) return t.slice(6).trim() === "ready" ? "ready" : "stage";
  if (t.startsWith("TOUCH:")) return "touch";
  if (t.startsWith("SD:")) return "sd";
  if (t.startsWith("BATTERY:")) return "battery";
  return "";
}

let logLines = [];
let pendingLines = [];
let logPaused = false;

function appendLine(entry) {
  const d = document.createElement("div");
  if (entry.cls) d.className = entry.cls;
  d.textContent = entry.s;
  logEl.appendChild(d);
  while (logEl.childElementCount > 600) logEl.firstChild.remove();
  logEl.scrollTop = logEl.scrollHeight;
  $("last-line").textContent = "· " + entry.s;
}

const put = (s, cls = lineClass(s)) => {
  const entry = { s, cls };
  logLines.push(entry);
  if (logPaused) pendingLines.push(entry);
  else appendLine(entry);
};

$("pause-log").onclick = () => {
  logPaused = !logPaused;
  $("pause-log").classList.toggle("on", logPaused);
  $("pause-log").textContent = logPaused ? "Resume log" : "Pause log";
  if (!logPaused) {
    for (const entry of pendingLines) appendLine(entry);
    pendingLines = [];
  }
};
$("wrap-log").onclick = () => {
  const nowrap = logEl.classList.toggle("nowrap");
  $("wrap-log").classList.toggle("on", !nowrap);
};
$("clear-log").onclick = () => {
  logLines = [];
  pendingLines = [];
  logEl.replaceChildren();
  $("last-line").textContent = "";
};

/** Local time as YYYYMMDD-HHmmss, for file names. */
function stamp() {
  const d = new Date();
  const p = (n) => String(n).padStart(2, "0");
  return `${d.getFullYear()}${p(d.getMonth() + 1)}${p(d.getDate())}-${p(d.getHours())}${p(d.getMinutes())}${p(d.getSeconds())}`;
}
function download(blob, name) {
  const url = URL.createObjectURL(blob);
  const a = document.createElement("a");
  a.href = url;
  a.download = name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

$("save-log").onclick = () => {
  const text = logLines.length ? logLines.map((l) => l.s).join("\n") + "\n" : "";
  download(new Blob([text], { type: "text/plain" }), `es3c28p-uart-${stamp()}.log`);
};

function status(text, kind = "") {
  $("status").textContent = text;
  $("status-dot").className = kind ? "dot " + kind : "dot";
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
let landscape = false;
const ZOOM_MODES = ["fit", "1x", "2x"];
let zoomMode = "1x";
const panelSize = () => (landscape ? [320, 240] : [240, 320]);

/** Largest scale that keeps the screen inside the stage and the window. */
function fitScale(pw, ph) {
  const stage = $("stage");
  const style = getComputedStyle(stage);
  const padX = parseFloat(style.paddingLeft) + parseFloat(style.paddingRight);
  const padY = parseFloat(style.paddingTop) + parseFloat(style.paddingBottom);
  const gap = parseFloat(style.columnGap) || 0;
  const narrow = window.matchMedia("(max-width: 1230px)").matches;
  const availW = narrow
    ? stage.clientWidth - padX
    : stage.clientWidth - padX - $("left").offsetWidth - $("right").offsetWidth - gap * 2;
  const headerH = document.querySelector("header").getBoundingClientRect().height;
  const consoleEl = $("console");
  const consoleH = consoleEl.open
    ? consoleEl.getBoundingClientRect().height
    : consoleEl.querySelector("summary").getBoundingClientRect().height;
  const underH = $("under").getBoundingClientRect().height;
  const hintH = $("hint").getBoundingClientRect().height;
  const bodyExtra = 28; // 13 px padding and 1 px border on each side of the white body
  const availH = window.innerHeight - headerH - consoleH - padY - underH - hintH - 24 - bodyExtra;
  return Math.min((availW - bodyExtra) / pw, availH / ph);
}

function applyZoom() {
  const [pw, ph] = panelSize();
  const scale = zoomMode === "fit"
    ? Math.max(0.25, Math.min(4, fitScale(pw, ph)))
    : zoomMode === "2x" ? 2 : 1;
  $("device").style.setProperty("--zoom", String(scale));
  $("panel-size").textContent = `${pw} × ${ph}`;
  $("zoom-1x").title = `Show the screen at 1x (${pw} × ${ph})`;
  $("zoom-2x").title = `Show the screen at 2x (${pw * 2} × ${ph * 2})`;
  for (const mode of ZOOM_MODES) {
    const button = $(`zoom-${mode}`);
    button.classList.toggle("on", zoomMode === mode);
    button.setAttribute("aria-pressed", String(zoomMode === mode));
  }
}

for (const mode of ZOOM_MODES) {
  $(`zoom-${mode}`).onclick = () => {
    zoomMode = mode;
    applyZoom();
  };
}
window.addEventListener("resize", () => { if (zoomMode === "fit") applyZoom(); });
$("console").addEventListener("toggle", () => { if (zoomMode === "fit") applyZoom(); });
applyZoom();

/** What the panel handed out: first row, row count, width, height as 16-bit words, then rows of RGBA. */
function draw(bytes) {
  const v = new DataView(bytes.buffer, bytes.byteOffset, 8);
  const [first, rows, width, height] = [v.getUint16(0, true), v.getUint16(2, true), v.getUint16(4, true), v.getUint16(6, true)];
  if (width !== W || height !== H || rows === 0) return;
  const rgba = new Uint8ClampedArray(bytes.buffer, bytes.byteOffset + 8, rows * width * 4);
  ctx.putImageData(new ImageData(rgba, width, rows), 0, first);
  frames++;
  if (frames === 1) $("save-png").disabled = false;
}

$("rotate").onclick = () => {
  landscape = !landscape;
  const button = $("rotate");
  $("device").classList.toggle("landscape", landscape);
  button.classList.toggle("on", landscape);
  button.setAttribute("aria-pressed", String(landscape));
  button.textContent = landscape ? "Back to portrait" : "Rotate to landscape";
  button.title = landscape
    ? "Turn the picture 90 degrees clockwise back to portrait (240 × 320)"
    : "Turn the picture 90 degrees anticlockwise to landscape (320 × 240)";
  applyZoom();
};

$("save-png").onclick = () => {
  // Save the screen as shown: 240 x 320 portrait, or 320 x 240 landscape.
  let out = canvas;
  if (landscape) {
    out = document.createElement("canvas");
    out.width = H;
    out.height = W;
    const c = out.getContext("2d");
    c.translate(0, W);
    c.rotate(-Math.PI / 2);
    c.drawImage(canvas, 0, 0);
  }
  out.toBlob((blob) => {
    if (blob) download(blob, `es3c28p-screen-${stamp()}.png`);
  }, "image/png");
};

async function fetchBytes(url) {
  try {
    const res = await fetch(url, { cache: "no-store" });
    return res.ok ? await res.arrayBuffer() : null;
  } catch {
    return null;
  }
}

// --- shared state set up by Start ---------------------------------------------

let emu = null;
let board = null;
let parts = null;
let send = null;
let pump = null;
let running = false;
let runId = 0;
let frameId = 0;
let stateTimers = [];

// --- speaker: Listen only, what the codec plays on this computer ---------------

let ac = null;
let listening = false;
let pulling = false;
let playAt = 0;
let soundRate = 0;
// Start this far ahead so a short delay in the page or a worker makes no gap.
// The emulator can run slower than real time while the firmware makes sound,
// so this lead covers the whole boot tune without a break.
const AUDIO_LEAD_S = 1.0;
// Drop sound only when it is too far ahead to be useful. A catch-up burst can
// build a lead; playing it late is smoother than throwing part of it away.
const AUDIO_MAX_LEAD_S = 1.5;
const audio = () => (ac ??= new AudioContext());
function pull() {
  if (!parts || !listening || pulling || document.hidden) return;
  pulling = true;
  parts.codec.worker.postMessage({ type: "audio_out" });
}
function heard(bytes) {
  pulling = false;
  if (!ac || !bytes.length || !soundRate) return;
  const samples = new Int16Array(bytes.buffer, bytes.byteOffset, bytes.length >> 1);
  // The codec keeps sending silence when the firmware is quiet. Scheduling it
  // only costs time, so skip a buffer with no sound in it.
  let hasSound = false;
  for (let i = 0; i < samples.length; i++) {
    if (samples[i] !== 0) { hasSound = true; break; }
  }
  if (!hasSound) { pull(); return; }
  const buf = ac.createBuffer(1, samples.length, soundRate);
  const ch = buf.getChannelData(0);
  for (let i = 0; i < samples.length; i++) ch[i] = samples[i] / 32768;
  const now = ac.currentTime;
  // After silence or a late arrival, start again with the lead. While the
  // lead is small enough, schedule the next piece right where the last ends.
  if (playAt < now) playAt = now + AUDIO_LEAD_S;
  if (playAt <= now + AUDIO_MAX_LEAD_S) {
    const src = ac.createBufferSource();
    src.buffer = buf;
    src.connect(ac.destination);
    src.start(playAt);
    playAt += buf.duration;
  }
  pull(); // it may hold more
}
$("listen").onclick = async () => {
  listening = !listening;
  $("listen").classList.toggle("on", listening);
  $("listen").textContent = listening ? "Listening" : "Listen";
  if (listening) await audio().resume();
  else playAt = 0;
};
function stopListening() {
  listening = false;
  pulling = false;
  playAt = 0;
  soundRate = 0;
  $("listen").classList.remove("on");
  $("listen").textContent = "Listen";
  if (ac) {
    ac.close().catch(() => {});
    ac = null;
  }
}
setInterval(pull, 40);

// --- speaker, LED and battery readback ----------------------------------------

let micMutedNow = true;
function codecState(v) {
  const playing = v.playing === "true";
  const db = Number(v["level-dbfs"] ?? -99);
  $("level").style.width = playing ? `${Math.max(0, Math.min(100, ((db + 60) / 60) * 100))}%` : "0";
  $("level-val").textContent = playing ? `${db} dB` : "–";
  if (v["play-hz"] > 0) {
    $("speaker-note").textContent = playing
      ? `Playing at ${v["play-hz"] / 1000} kHz, volume ${v["volume-db"]} dB.${listening ? "" : " Press Listen to hear it."}`
      : v.amplifier === "true" && v.muted !== "true" ? `Open at ${v["play-hz"] / 1000} kHz, silent.` : "Open, muted.";
  }
  const micEnabled = v["mic-enabled"] === "true";
  const micMuted = v["mic-muted"] === "true";
  micMutedNow = micMuted;
  $("mic-note").textContent = micEnabled
    ? `Microphone: enabled at ${Number(v["record-hz"]) / 1000} kHz, ${micMuted ? "muted" : "on"}.`
    : "Microphone: off.";
  $("mic-mute").disabled = !micEnabled;
  $("mic-mute").textContent = micMuted ? "Unmute microphone" : "Mute microphone";
  if (playing) pulse("codec", 400);
}
$("mic-mute").onclick = () => {
  send("codec", `set:mic-muted=${micMutedNow ? 0 : 1}`);
  parts.codec.worker.postMessage({ type: "state" });
};

function ledState(v) {
  const framesN = Number(v.frames ?? 0);
  const pixels = Number(v.pixels ?? 0);
  const color = v["0"] ? String(v["0"]).toLowerCase() : "";
  const state = framesN === 0 ? "no frame" : pixels === 0 ? "no pixels" : "set";
  $("led-note").textContent = `State: ${state} · Frames: ${framesN} · Pixels: ${pixels}`;
  $("led-swatch").style.background = color || "#303030";
  $("led-hex").textContent = color ? `Color: ${color}` : "Color: -";
}

const batteryRest = $("battery-rest");
const batteryLoad = $("battery-load");
const batteryRes = $("battery-res");
let restHeld = false;
let lastBattery = { battery: -1, adc: -1, drop: -1 };
const samples = [];

function restText(mv) {
  return `Rest: ${(mv / 1000).toFixed(2)} V (${mv} mV)`;
}
function batteryState(v) {
  const batteryMv = Number(v.battery_mv);
  const adcMv = Number(v.adc_mv);
  const ocvMv = Number(v.ocv_mv ?? 0);
  const dropMv = Number(v.drop_mv ?? 0);
  if (batteryMv === lastBattery.battery && adcMv === lastBattery.adc && dropMv === lastBattery.drop) return;
  lastBattery = { battery: batteryMv, adc: adcMv, drop: dropMv };
  $("battery-val").textContent = `Battery: ${batteryMv} mV`;
  $("adc-val").textContent = `ADC: ${adcMv} mV`;
  $("drop-val").textContent = `Drop: ${dropMv} mV`;
  if (ocvMv > 0) $("rest-val").textContent = restText(ocvMv);
  // Move the slider to the loaded terminal voltage, unless the user holds it.
  if (!restHeld) batteryRest.value = String(batteryMv);
  const time = new Date().toTimeString().slice(0, 8);
  samples.unshift(`${time} ${batteryMv} / ${adcMv} mV`);
  if (samples.length > 6) samples.length = 6;
  $("battery-samples").replaceChildren(
    ...samples.map((s) => {
      const d = document.createElement("div");
      d.textContent = s;
      return d;
    }),
  );
}

function debounce(fn, ms) {
  let timer;
  const run = () => {
    clearTimeout(timer);
    timer = setTimeout(() => {
      timer = 0;
      if (send) fn();
    }, ms);
  };
  run.cancel = () => {
    clearTimeout(timer);
    timer = 0;
  };
  return run;
}
const sendVoltage = debounce(() => {
  send("battery", `set:voltage=${(Number(batteryRest.value) / 1000).toFixed(2)}`);
}, 120);
const sendLoad = debounce(() => {
  send("battery", `set:load-ma=${batteryLoad.value}`);
}, 120);
const sendRes = debounce(() => {
  send("battery", `set:resistance-mohm=${batteryRes.value}`);
}, 120);

batteryRest.addEventListener("pointerdown", () => { restHeld = true; });
window.addEventListener("pointerup", () => { restHeld = false; });
window.addEventListener("pointercancel", () => { restHeld = false; });
batteryRest.addEventListener("input", () => {
  $("rest-val").textContent = restText(Number(batteryRest.value));
  sendVoltage();
});
function setLoad(ma) {
  batteryLoad.value = String(ma);
  $("battery-load-val").textContent = `${ma} mA`;
  sendLoad();
}
batteryLoad.addEventListener("input", () => {
  $("battery-load-val").textContent = `${batteryLoad.value} mA`;
  sendLoad();
});
$("battery-idle").onclick = () => setLoad(40);
$("battery-wifi").onclick = () => setLoad(355);
batteryRes.addEventListener("input", () => {
  $("battery-res-val").textContent = `${batteryRes.value} mOhm`;
  sendRes();
});

// --- SD card: pick an image, save it, read the firmware's report --------------

let sdCard = null;
let sdAttachedCard = null;
const sd = { mount: false, size: "", files: [], note: "" };
function renderSd() {
  const root = sd.files.join(", ") || "(no files)";
  if (sdCard && sdAttachedCard !== sdCard) {
    const old = sdAttachedCard && sd.mount
      ? `Mounted: yes · ${sdAttachedCard.name} · ${sd.size} MiB · Root: ${root}`
      : sdAttachedCard ? `Mounted: no · ${sdAttachedCard.name} attached` : "Mounted: no";
    const action = sdAttachedCard ? "replace the mounted card" : "mount it";
    $("sd-note").textContent = `${old} · Selected: ${sdCard.name} (not mounted). Press Reset chip to ${action}.`
      + (sd.note ? ` · ${sd.note}` : "");
  } else if (sd.mount) {
    const name = sdAttachedCard?.name || "card";
    $("sd-note").textContent = `Mounted: yes · ${name} · ${sd.size} MiB · Root: ${root}` + (sd.note ? ` · ${sd.note}` : "");
  } else if (sdAttachedCard) {
    $("sd-note").textContent = `Mounted: no · ${sdAttachedCard.name} attached` + (sd.note ? ` · ${sd.note}` : "");
  } else {
    $("sd-note").textContent = sd.note
      ? `Mounted: no · ${sd.note}`
      : "No card. Pick a card image or create a test card, then press Reset chip.";
  }
}
function syncCardUi() {
  $("sd-save").disabled = !(sdAttachedCard && sdAttachedCard === sdCard);
}
function sdLine(line) {
  const s = line.trim();
  const t = s.split(/\s+/);
  if (t[0] !== "SD:" || t.length < 2) return;
  if (t[1] === "mounted" && t[3] === "MiB") {
    sd.mount = true;
    sd.size = t[2];
    sd.files = [];
    sd.note = "";
  } else if (t[1] === "no" && t[2] === "card") {
    sd.mount = false;
    sd.size = "";
    sd.files = [];
    sd.note = "Card image is invalid or unreadable.";
  } else if (t[1] === "file" && sd.mount) {
    const name = s.slice(8).trim();
    if (name && !sd.files.includes(name)) sd.files.push(name);
  } else if (t[1] === "could") {
    sd.note = s;
  } else {
    return;
  }
  renderSd();
}
/** A 4 MiB FAT16 sample card with one HELLO.TXT file, made in the tab. */
function makeTestCard() {
  const total = 4 * 1024 * 1024;
  const sectors = total / 512;
  const fatSectors = 32;
  const rootSectors = 32;
  const dataStart = 1 + 2 * fatSectors + rootSectors;
  const img = new Uint8Array(total);
  const v = new DataView(img.buffer);
  const put = (offset, text) => {
    for (let i = 0; i < text.length; i++) img[offset + i] = text.charCodeAt(i);
  };
  put(0, "\xeb\x3c\x90MSDOS5.0");
  v.setUint16(11, 512, true);
  img[13] = 1;
  v.setUint16(14, 1, true);
  img[16] = 2;
  v.setUint16(17, 512, true);
  v.setUint16(19, sectors, true);
  img[21] = 0xf8;
  v.setUint16(22, fatSectors, true);
  v.setUint16(24, 63, true);
  v.setUint16(26, 255, true);
  img[36] = 0x80;
  img[38] = 0x29;
  v.setUint32(39, 0x45533343, true);
  put(43, "ES3C28P    FAT16   ");
  img[510] = 0x55;
  img[511] = 0xaa;
  for (let n = 1; n <= 2; n++) {
    const off = (1 + (n - 1) * fatSectors) * 512;
    v.setUint16(off, 0xfff8, true);
    v.setUint16(off + 2, 0xffff, true);
    v.setUint16(off + 4, 0xffff, true);
  }
  const root = (1 + 2 * fatSectors) * 512;
  put(root, "HELLO   TXT");
  img[root + 11] = 0x20;
  v.setUint16(root + 26, 2, true);
  v.setUint32(root + 28, 6, true);
  put(dataStart * 512, "hello\n");
  return img;
}

function cardProblem(bytes) {
  if (bytes.length < 512) return "file is smaller than one sector";
  const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (bytes[510] !== 0x55 || bytes[511] !== 0xaa) return "no boot sector signature";
  const sectorSize = v.getUint16(11, true);
  if (![512, 1024, 2048, 4096].includes(sectorSize)) return `invalid sector size ${sectorSize}`;
  const clusterSize = bytes[13];
  if (clusterSize === 0 || (clusterSize & (clusterSize - 1)) !== 0) return "invalid cluster size";
  const sectors = v.getUint16(19, true) || v.getUint32(32, true);
  if (!sectors) return "sector count is zero";
  if (bytes[16] === 0) return "no FAT copies";
  return "";
}

function selectCard(bytes, name, note) {
  sdCard = { name, bytes };
  sd.note = note;
  renderSd();
  syncCardUi();
}

$("sd-pick").onclick = () => $("sd-file").click();
$("sd-test").onclick = () => {
  selectCard(makeTestCard(), "test-card.img", "Test card created");
};
$("sd-file").onchange = async () => {
  const file = $("sd-file").files?.[0];
  if (!file) return;
  const bytes = new Uint8Array(await file.arrayBuffer());
  $("sd-file").value = "";
  const problem = cardProblem(bytes);
  if (problem) {
    sd.note = `Card image looks invalid: ${problem}`;
    renderSd();
    return;
  }
  selectCard(bytes, file.name, `${file.name} picked`);
};
$("sd-save").onclick = () => {
  const img = emu.sd_image();
  if (!img || !img.length) {
    sd.mount = false;
    sd.note = "No card image to save. Pick a card and press Reset chip first.";
    renderSd();
    return;
  }
  download(new Blob([img], { type: "application/octet-stream" }), "es3c28p-card.img");
};

// --- quick actions: Tap center, Battery 3.6 V, Reset chip, Restart + ready ----

let readyTimer = null;
let waitingForReady = false;

function restartChip() {
  if (sdCard) {
    if (sdAttachedCard) {
      emu.sd_eject();
      sdAttachedCard = null;
    }
    const slot = board.devices?.sd?.slot ?? 1;
    emu.sd_attach(new Uint8Array(sdCard.bytes), `slot=${slot}`);
    sdAttachedCard = sdCard;
    sd.mount = false;
    sd.size = "";
    sd.files = [];
    sd.note = "";
    renderSd();
    syncCardUi();
  }
  emu.restart();
  send("display", "redraw");
  put("chip reset", "dim");
}

function waitForReady() {
  clearTimeout(readyTimer);
  waitingForReady = true;
  put("restart + ready: waiting for STAGE: ready", "dim");
  readyTimer = setTimeout(() => {
    readyTimer = null;
    if (!waitingForReady) return;
    waitingForReady = false;
    put("restart + ready: timed out waiting for STAGE: ready");
  }, 15000);
}

function tapPoint(x, y) {
  if (!send) return;
  const myRun = runId;
  $("touch-readout").textContent = `${x},${y}`;
  send("touch", `down:${x},${y}`);
  setTimeout(() => { if (send && myRun === runId) send("touch", "up"); }, 80);
}

$("tap-center").onclick = () => tapPoint(120, 160);
$("battery-36").onclick = () => {
  batteryRest.value = "3600";
  $("rest-val").textContent = restText(3600);
  send("battery", "set:voltage=3.60");
  parts.battery.worker.postMessage({ type: "state" });
};
$("restart").onclick = () => {
  try {
    restartChip();
  } catch (e) {
    fail(String((e && e.message) || e));
  }
};
$("restart-ready").onclick = () => {
  try {
    restartChip();
    waitForReady();
  } catch (e) {
    fail(String((e && e.message) || e));
  }
};

// --- touch: the pointer on the glass is a finger on the panel -----------------

const at = (ev) => {
  const r = canvas.getBoundingClientRect();
  const u = (ev.clientX - r.left) / r.width;
  const v = (ev.clientY - r.top) / r.height;
  // Landscape turns the picture 90 degrees anticlockwise: display x is
  // the portrait y, and display y is the portrait x from the right edge.
  const x = Math.floor((landscape ? 1 - v : u) * W);
  const y = Math.floor((landscape ? u : v) * H);
  const point = `${Math.max(0, Math.min(W - 1, x))},${Math.max(0, Math.min(H - 1, y))}`;
  $("touch-readout").textContent = point;
  return point;
};
let down = false;
canvas.addEventListener("pointerdown", (ev) => {
  if (!send || ev.button !== 0) return;
  canvas.setPointerCapture(ev.pointerId);
  down = true;
  send("touch", "down:" + at(ev));
});
canvas.addEventListener("pointermove", (ev) => {
  if (!send) return;
  const point = at(ev);
  if (down) send("touch", "move:" + point);
});
canvas.addEventListener("pointerleave", () => {
  if (!down) $("touch-readout").textContent = "-";
});
const KEY_STEP = 8;
const KEY_MOVES = {
  portrait: { ArrowLeft: [-KEY_STEP, 0], ArrowRight: [KEY_STEP, 0], ArrowUp: [0, -KEY_STEP], ArrowDown: [0, KEY_STEP] },
  landscape: { ArrowLeft: [0, -KEY_STEP], ArrowRight: [0, KEY_STEP], ArrowUp: [KEY_STEP, 0], ArrowDown: [-KEY_STEP, 0] },
};
const keyPoint = { x: 120, y: 160 };
const showKeyPoint = () => {
  $("touch-readout").textContent = `${keyPoint.x},${keyPoint.y}`;
};
canvas.addEventListener("keydown", (ev) => {
  if (!send) return;
  const move = KEY_MOVES[landscape ? "landscape" : "portrait"][ev.key];
  if (move) {
    ev.preventDefault();
    keyPoint.x = Math.max(0, Math.min(W - 1, keyPoint.x + move[0]));
    keyPoint.y = Math.max(0, Math.min(H - 1, keyPoint.y + move[1]));
    showKeyPoint();
  } else if (ev.key === "Enter" || ev.key === " ") {
    ev.preventDefault();
    showKeyPoint();
    tapPoint(keyPoint.x, keyPoint.y);
  }
});
const lift = () => { if (down) { down = false; if (send) send("touch", "up"); } };
canvas.addEventListener("pointerup", lift);
canvas.addEventListener("pointercancel", lift);

// --- stop: back to the resting state, ready for the next Start ----------------

const RUN_CONTROLS = ["restart", "restart-ready", "tap-center", "battery-36", "listen", "sd-pick",
  "sd-test", "battery-rest", "battery-idle", "battery-wifi", "battery-load", "battery-res"];
const REST_DISABLED = [...RUN_CONTROLS, "sd-save", "save-png", "mic-mute"];

function resetControls() {
  for (const id of REST_DISABLED) $(id).disabled = true;
  const startButton = $("start");
  startButton.disabled = false;
  startButton.textContent = "Start";
  startButton.title = "Start the firmware and the five virtual parts";
}

function resetReadouts() {
  status("idle");
  $("stage-readout").textContent = "-";
  $("touch-readout").textContent = "-";
  $("fps").textContent = "–";
  $("display-note").textContent = "Press Start to run the demo.";
  $("touch-note").textContent = "Press Start to run the demo.";
  $("level").style.width = "0";
  $("level-val").textContent = "–";
  $("speaker-note").textContent = "Silent until the firmware plays something.";
  $("mic-note").textContent = "Microphone: waiting for codec state.";
  $("mic-mute").textContent = "Mute microphone";
  micMutedNow = true;
  $("led-swatch").style.background = "#303030";
  $("led-hex").textContent = "Color: -";
  $("led-note").textContent = "State: - · Frames: - · Pixels: -";
  batteryRest.value = "3700";
  $("rest-val").textContent = restText(3700);
  batteryLoad.value = "0";
  $("battery-load-val").textContent = "0 mA";
  batteryRes.value = "150";
  $("battery-res-val").textContent = "150 mOhm";
  $("battery-val").textContent = "Battery: -";
  $("adc-val").textContent = "ADC: -";
  $("drop-val").textContent = "Drop: -";
  samples.length = 0;
  lastBattery = { battery: -1, adc: -1, drop: -1 };
  $("battery-samples").textContent = "No samples yet.";
}

function stopRun() {
  running = false;
  runId++;
  cancelAnimationFrame(frameId);
  frameId = 0;
  for (const timer of stateTimers) clearInterval(timer);
  stateTimers = [];
  clearTimeout(readyTimer);
  readyTimer = null;
  waitingForReady = false;
  sendVoltage.cancel();
  sendLoad.cancel();
  sendRes.cancel();
  stopListening();
  if (pump) {
    try { pump.stop(); } catch { /* the loop may have stopped by itself */ }
    pump = null;
  }
  if (parts) {
    for (const p of Object.values(parts)) {
      try { p.chan.port1.close(); } catch { /* already closed */ }
      try { p.worker.terminate(); } catch { /* already stopped */ }
    }
    parts = null;
  }
  if (emu) {
    try { emu.free(); } catch { /* already freed */ }
    emu = null;
  }
  board = null;
  send = null;
  rendering = false;
  down = false;
  restHeld = false;
  keyPoint.x = 120;
  keyPoint.y = 160;
  for (const name of Object.keys(wires)) wires[name].classList.remove("on");
  for (const name of Object.keys(pulses)) clearTimeout(pulses[name]);
  ctx.fillStyle = "#000000";
  ctx.fillRect(0, 0, W, H);
  frames = 0;
  sdCard = null;
  sdAttachedCard = null;
  sd.mount = false;
  sd.size = "";
  sd.files = [];
  sd.note = "";
  renderSd();
  syncCardUi();
  resetReadouts();
  resetControls();
  document.body.classList.remove("running");
}

// --- start the board ----------------------------------------------------------

let rendering = false;

$("start").onclick = () => {
  if (running) {
    stopRun();
    put("stopped", "dim");
    return;
  }
  if ($("start").disabled) return;
  startRun();
};

async function startRun() {
  const myRun = ++runId;
  const startButton = $("start");
  startButton.disabled = true;
  startButton.textContent = "Starting...";
  status("loading");
  try {
    const boardResponse = await fetch(BOARD_URL, { cache: "no-store" });
    if (!boardResponse.ok) throw new Error(`could not fetch board.json: HTTP ${boardResponse.status}`);
    board = await boardResponse.json();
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
    emu = new WasmEmulator("esp32s3");
    emu.set_psram_size(8 * 1024 * 1024);
    emu.load_default_rom();
    emu.load_firmware(new Uint8Array(fw));

    // Each part in its own worker, loaded by the generic host.
    const attached = new Set();
    parts = {};
    PART_NAMES.forEach((name, i) => {
      const at = board.parts[name];
      const worker = new Worker("./part-worker.js", { type: "module" });
      const chan = new MessageChannel();
      worker.onmessage = (ev) => {
        if (myRun !== runId) return;
        const m = ev.data;
        if (m.type === "ready") {
          attached.add(name);
          if (name === "display" || name === "touch") $(`${name}-note`).textContent = "Ready.";
        } else if (m.type === "rendered") {
          if (name !== "display") return;
          rendering = false;
          if (m.bytes) draw(m.bytes);
        } else if (m.type === "state" && m.values) {
          if (name === "codec") codecState(m.values);
          else if (name === "led") ledState(m.values);
          else if (name === "battery") batteryState(m.values);
        } else if (m.type === "audio_rate" && name === "codec") {
          soundRate = m.sounds;
        } else if (m.type === "audio" && name === "codec") {
          heard(m.bytes);
        } else if (m.type === "error") {
          // A render that failed has no `rendered` reply: ask again next frame.
          if (name === "display") rendering = false;
          fail(`${name}: ${m.text}`);
        }
      };
      parts[name] = { worker, chan, at, module: modules[i] };
    });
    send = (name, kind, wire = name) => { parts[name].worker.postMessage({ type: "input", kind }); pulse(wire); };
    pump = new CosimPump(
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
        put(line);
        if (line.startsWith("STAGE:")) {
          const stage = line.slice(6).trim();
          $("stage-readout").textContent = stage || "-";
          if (waitingForReady && stage === "ready") {
            waitingForReady = false;
            clearTimeout(readyTimer);
            readyTimer = null;
            put("restart + ready: STAGE: ready", "dim");
          }
        }
        if (line.startsWith("SD:")) { pulse("sd"); sdLine(line); }
      }
    }, (e) => {
      if (myRun !== runId) return;
      stopRun();
      fail(String((e && e.message) || e));
    });
    if (myRun !== runId) return;

    running = true;
    document.body.classList.add("running");
    status("running", "ok");
    startButton.disabled = false;
    startButton.textContent = "Stop";
    startButton.title = "Stop the firmware and the five virtual parts";

    for (const id of RUN_CONTROLS) $(id).disabled = false;

    // --- the picture, and the numbers ---------------------------------------------

    // One request at a time: asked again only once the last was answered.
    const frame = () => {
      if (!running) return;
      if (!rendering) {
        rendering = true;
        parts.display.worker.postMessage({ type: "render" });
      }
      frameId = requestAnimationFrame(frame);
    };
    frameId = requestAnimationFrame(frame);

    for (const name of ["codec", "led", "battery"]) parts[name].worker.postMessage({ type: "state" });
    stateTimers.push(setInterval(() => {
      if (parts) parts.codec.worker.postMessage({ type: "state" });
    }, 250));
    stateTimers.push(setInterval(() => {
      if (!parts) return;
      parts.battery.worker.postMessage({ type: "state" });
      parts.led.worker.postMessage({ type: "state" });
    }, 500));

    let [lastFrames, lastWall] = [frames, performance.now()];
    stateTimers.push(setInterval(() => {
      const wall = performance.now();
      $("fps").textContent = `${Math.round(((frames - lastFrames) * 1000) / (wall - lastWall))} fps`;
      [lastFrames, lastWall] = [frames, wall];
    }, 1000));
  } catch (e) {
    stopRun();
    fail(String((e && e.message) || e));
  }
}
