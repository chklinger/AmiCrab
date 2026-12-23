#!/usr/bin/env node
// Checks node.invoke.result frames, one per line, with a real JSON parser and,
// when the installed Gateway is found, with the Gateway's own compiled
// NodeInvokeResultParams validator. PNG snapshots are decoded and verified.
// Usage: check-node-results.mjs <frames-file> [--require-gateway]

import { readFileSync, readdirSync } from "node:fs";
import { join } from "node:path";
import { inflateSync, crc32 } from "node:zlib";

const [, , file, flag] = process.argv;
if (!file) {
  process.stderr.write("usage: check-node-results.mjs <frames-file> [--require-gateway]\n");
  process.exit(2);
}

async function loadGatewayValidator() {
  const dist = process.env.OPENCLAW_DIST ?? "/opt/homebrew/lib/node_modules/openclaw/dist";
  let names;
  try { names = readdirSync(dist).filter((name) => name.endsWith(".mjs")); } catch { return null; }
  for (const name of names) {
    const text = readFileSync(join(dist, name), "utf8");
    if (!text.includes("const validateNodeInvokeResultParams =")) continue;
    const alias = /validateNodeInvokeResultParams as (\w+)/.exec(text)?.[1];
    if (!alias) continue;
    const module = await import(join(dist, name));
    if (typeof module[alias] === "function") return { validate: module[alias], source: name };
  }
  return null;
}

function checkPng(buffer) {
  const signature = "89504e470d0a1a0a";
  if (buffer.subarray(0, 8).toString("hex") !== signature) throw new Error("PNG signature");
  let offset = 8;
  let width = 0;
  let height = 0;
  let colorType = -1;
  let bitDepth = 0;
  const idat = [];
  let chunks = 0;
  let sawEnd = false;
  while (offset < buffer.length) {
    const length = buffer.readUInt32BE(offset);
    const type = buffer.subarray(offset + 4, offset + 8).toString("latin1");
    const data = buffer.subarray(offset + 8, offset + 8 + length);
    const crc = buffer.readUInt32BE(offset + 8 + length);
    if (crc32(buffer.subarray(offset + 4, offset + 8 + length)) !== crc) throw new Error(`CRC of ${type}`);
    if (type === "IHDR") {
      width = data.readUInt32BE(0);
      height = data.readUInt32BE(4);
      bitDepth = data[8];
      colorType = data[9];
    } else if (type === "IDAT") idat.push(data);
    else if (type === "IEND") sawEnd = true;
    chunks += 1;
    offset += 12 + length;
  }
  if (!sawEnd) throw new Error("no IEND");
  const raw = inflateSync(Buffer.concat(idat));
  const channels = colorType === 2 ? 3 : 1;
  const stride = Math.ceil((width * channels * bitDepth) / 8) + 1;
  if (raw.length !== stride * height) throw new Error(`raw size ${raw.length} != ${stride * height}`);
  for (let y = 0; y < height; y++) if (raw[y * stride] > 4) throw new Error(`filter byte row ${y}`);
  return { width, height, colorType, bitDepth, chunks, idatChunks: idat.length };
}

const gateway = await loadGatewayValidator();
if (!gateway && flag === "--require-gateway") {
  process.stderr.write("Gateway validator not found\n");
  process.exit(1);
}
const lines = readFileSync(file, "utf8").split("\n").filter((line) => line.length > 0);
let ok = 0;
let errors = 0;
let pngs = 0;
const codes = new Map();
lines.forEach((line, index) => {
  const where = `frame ${index + 1}`;
  const frame = JSON.parse(line);
  if (frame.type !== "req" || frame.method !== "node.invoke.result" || typeof frame.id !== "string")
    throw new Error(`${where}: not a node.invoke.result request`);
  const params = frame.params;
  if (gateway && !gateway.validate(params)) throw new Error(`${where}: Gateway schema rejects ${line.slice(0, 200)}`);
  if (params.ok) {
    const payload = JSON.parse(params.payloadJSON);
    if (payload && payload.format === "png") {
      const info = checkPng(Buffer.from(payload.base64, "base64"));
      if (info.width !== payload.width || info.height !== payload.height) throw new Error(`${where}: PNG size`);
      pngs += 1;
    }
    ok += 1;
  } else {
    if (Object.keys(params.error).sort().join(",") !== "code,message") throw new Error(`${where}: error fields`);
    codes.set(params.error.code, (codes.get(params.error.code) ?? 0) + 1);
    errors += 1;
  }
});
process.stdout.write(`NODE_RESULTS_OK frames=${lines.length} ok=${ok} errors=${errors} png=${pngs} ` +
  `codes=${[...codes].map(([code, count]) => `${code}:${count}`).join(",")} ` +
  `validator=${gateway ? gateway.source : "json-only"}\n`);
