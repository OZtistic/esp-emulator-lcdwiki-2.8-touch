import init, { WasmEmulator } from "./pkg/esp_emu.js";
import { CosimPump } from "./cosim.js";

const FIRMWARE_URL = "./lcdwiki_es3c28p_demo.bin";
const BOARD_URL = "./board.json";
const PART_NAMES = ["display", "touch", "codec", "led", "battery"];

const startButton = document.getElementById("start");
const clearButton = document.getElementById("clear-btn");
const statusPill = document.getElementById("status-pill");
const uartCount = document.getElementById("uart-count");
const logElement = document.getElementById("uart-log");
const canvas = document.getElementById("lcd");
const ctx = canvas.getContext("2d");
const statusParts = document.getElementById("status-parts");
const statusStage = document.getElementById("status-stage");
const statusFrame = document.getElementById("status-frame");
const statusTouch = document.getElementById("status-touch");

const workers = {};
const attached = new Set();
let emu = null;
let pump = null;
let rendering = false;
let frameCount = 0;
let touchDown = false;
let failed = false;
let uartBytes = 0;

ctx.fillStyle = "#000";
ctx.fillRect(0, 0, canvas.width, canvas.height);

function formatBytes(n) {
  if (n < 1024) return `${n} B`;
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)} KiB`;
  return `${(n / 1048576).toFixed(2)} MiB`;
}

function appendLog(text) {
  if (!text) return;
  logElement.textContent += text.endsWith("\n") ? text : text + "\n";
  logElement.scrollTop = logElement.scrollHeight;
  uartBytes += text.length;
  uartCount.textContent = formatBytes(uartBytes);
}

function logLine(text) {
  appendLog(text + "\n");
}

function setPartState(name, state) {
  const element = document.getElementById(`part-${name}`);
  element.textContent = state;
  element.dataset.state = state;
}

function updatePartCount() {
  statusParts.textContent = `${attached.size}/${PART_NAMES.length}`;
}

function fail(message) {
  if (failed) return;
  failed = true;
  const text = message instanceof Error ? message.message : String(message);
  logLine(`[error] ${text}`);
  statusStage.textContent = "Error - reload to retry";
  statusPill.dataset.state = "error";
  console.error(text);
}

async function fetchBytes(url, label) {
  const response = await fetch(url, { cache: "no-store" });
  if (!response.ok) throw new Error(`could not fetch ${label}: HTTP ${response.status}`);
  return new Uint8Array(await response.arrayBuffer());
}

function drawFrame(bytes) {
  if (bytes.byteLength < 8) return;
  const header = new DataView(bytes.buffer, bytes.byteOffset, 8);
  const first = header.getUint16(0, true);
  const rows = header.getUint16(2, true);
  const width = header.getUint16(4, true);
  const height = header.getUint16(6, true);
  if (width !== canvas.width || height !== canvas.height || rows === 0) return;
  const need = 8 + rows * width * 4;
  if (bytes.byteLength < need) return;
  const rgba = new Uint8ClampedArray(bytes.buffer, bytes.byteOffset + 8, rows * width * 4);
  ctx.putImageData(new ImageData(rgba, width, rows), 0, first);
  frameCount += 1;
  statusFrame.textContent = `${frameCount} (${rows} rows)`;
}

function requestRender() {
  if (!workers.display || rendering) return;
  rendering = true;
  workers.display.worker.postMessage({ type: "render" });
}

function makeWorker(name) {
  const worker = new Worker("./part-worker.js", { type: "module" });
  const chan = new MessageChannel();

  worker.onmessage = (event) => {
    const message = event.data;
    if (message.type === "ready") {
      attached.add(name);
      setPartState(name, "ready");
      updatePartCount();
      logLine(`[part] ${name}: ready`);
    } else if (message.type === "rendered") {
      if (name !== "display") return;
      rendering = false;
      if (message.bytes) drawFrame(message.bytes);
    } else if (message.type === "error") {
      if (name === "display") rendering = false;
      setPartState(name, "error");
      fail(`${name}: ${message.text}`);
    }
  };

  workers[name] = { worker, chan };
  return workers[name];
}

function onOutput(text) {
  appendLog(text);
  for (const line of text.split("\n")) {
    const trimmed = line.trim();
    if (trimmed.startsWith("STAGE:")) statusStage.textContent = trimmed;
  }
}

async function start() {
  startButton.disabled = true;
  statusPill.dataset.state = "running";
  statusStage.textContent = "Loading...";

  try {
    const boardResponse = await fetch(BOARD_URL, { cache: "no-store" });
    if (!boardResponse.ok) {
      throw new Error(`could not fetch board.json: HTTP ${boardResponse.status}`);
    }
    const board = await boardResponse.json();

    for (const name of PART_NAMES) {
      if (!board.parts?.[name]?.module) {
        throw new Error(`board.json has no ${name} part`);
      }
    }

    const [firmwareBytes, ...partBytes] = await Promise.all([
      fetchBytes(FIRMWARE_URL, "firmware"),
      ...PART_NAMES.map((name) => fetchBytes(`./${board.parts[name].module}`, board.parts[name].module)),
    ]);

    await init();
    emu = new WasmEmulator("esp32s3");
    emu.set_psram_size(8 * 1024 * 1024);
    emu.load_default_rom();
    emu.load_firmware(firmwareBytes);

    const partEntries = PART_NAMES.map((name, index) => {
      const { worker, chan } = makeWorker(name);
      const config = { pins: board.parts[name].pins || {} };
      if (board.parts[name].addr !== undefined) config.addr = board.parts[name].addr;
      return { name, worker, chan, config, bytes: partBytes[index] };
    });

    pump = new CosimPump(
      emu,
      Object.fromEntries(partEntries.map((p) => [p.name, { port: p.chan.port1, worker: p.worker }])),
    );

    for (const part of partEntries) {
      part.worker.postMessage(
        { type: "start", port: part.chan.port2, module: part.bytes.buffer, config: part.config },
        [part.chan.port2, part.bytes.buffer],
      );
    }

    const ready = await pump.pumpUntil(() => failed || attached.size === PART_NAMES.length, 15000);
    if (failed) return;
    if (!ready) {
      throw new Error("the five parts did not all attach within 15 s");
    }

    workers.display.worker.postMessage({ type: "input", kind: "redraw" });
    pump.start(onOutput, fail);
    statusPill.dataset.state = "ready";
    setInterval(requestRender, 50);
  } catch (error) {
    fail(error);
  }
}

function panelPoint(event) {
  const rect = canvas.getBoundingClientRect();
  const x = Math.max(0, Math.min(canvas.width - 1, Math.floor(((event.clientX - rect.left) / rect.width) * canvas.width)));
  const y = Math.max(0, Math.min(canvas.height - 1, Math.floor(((event.clientY - rect.top) / rect.height) * canvas.height)));
  return { x, y };
}

function showPointer(point) {
  statusTouch.textContent = `x=${point.x} y=${point.y}`;
}

function sendTouch(kind) {
  workers.touch.worker.postMessage({ type: "input", kind });
}

canvas.addEventListener("pointerdown", (event) => {
  if (event.button !== 0 || !workers.touch) return;
  event.preventDefault();
  canvas.setPointerCapture(event.pointerId);
  touchDown = true;
  const point = panelPoint(event);
  showPointer(point);
  sendTouch(`down:${point.x},${point.y}`);
});

canvas.addEventListener("pointermove", (event) => {
  const point = panelPoint(event);
  showPointer(point);
  if (touchDown) sendTouch(`move:${point.x},${point.y}`);
});

function endTouch(event) {
  if (!touchDown) return;
  touchDown = false;
  sendTouch("up");
  if (canvas.hasPointerCapture(event.pointerId)) {
    canvas.releasePointerCapture(event.pointerId);
  }
}

canvas.addEventListener("pointerup", endTouch);
canvas.addEventListener("pointercancel", endTouch);

clearButton.addEventListener("click", () => {
  logElement.textContent = "";
  uartBytes = 0;
  uartCount.textContent = "0 B";
});

startButton.addEventListener("click", start);
