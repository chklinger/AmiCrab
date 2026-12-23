#!/usr/bin/env node
// Inflates every <name>.png in a directory with zlib, checks chunk CRCs and
// filter bytes, and compares the unfiltered rows with <name>.raw.
// Usage: check-png-roundtrip.mjs <dir>

import { readFileSync, readdirSync, existsSync } from "node:fs";
import { join } from "node:path";
import { inflateSync, crc32 } from "node:zlib";

const dir = process.argv[2];
if (!dir) process.exit(2);
let checked = 0;
for (const name of readdirSync(dir).filter((file) => file.endsWith(".png")).sort()) {
  const png = readFileSync(join(dir, name));
  const rawPath = join(dir, name.replace(/\.png$/, ".raw"));
  if (!existsSync(rawPath)) continue;
  const expected = readFileSync(rawPath);
  if (png.subarray(0, 8).toString("hex") !== "89504e470d0a1a0a") throw new Error(`${name}: signature`);
  let offset = 8;
  let header = null;
  const idat = [];
  let end = false;
  while (offset < png.length) {
    const length = png.readUInt32BE(offset);
    const type = png.subarray(offset + 4, offset + 8).toString("latin1");
    const data = png.subarray(offset + 8, offset + 8 + length);
    if (crc32(png.subarray(offset + 4, offset + 8 + length)) !== png.readUInt32BE(offset + 8 + length))
      throw new Error(`${name}: ${type} CRC`);
    if (type === "IHDR") header = { width: data.readUInt32BE(0), height: data.readUInt32BE(4), depth: data[8], type: data[9] };
    if (type === "IDAT") {
      if (length > 16384) throw new Error(`${name}: IDAT larger than 16 KiB`);
      idat.push(data);
    }
    if (type === "IEND") end = true;
    offset += 12 + length;
  }
  if (!header || !end) throw new Error(`${name}: missing IHDR/IEND`);
  const raw = inflateSync(Buffer.concat(idat));
  const stride = Math.ceil((header.width * (header.type === 2 ? 3 : 1) * header.depth) / 8);
  if (raw.length !== (stride + 1) * header.height) throw new Error(`${name}: inflated size`);
  for (let y = 0; y < header.height; y++) {
    if (raw[y * (stride + 1)] !== 0) throw new Error(`${name}: filter byte at row ${y}`);
    const row = raw.subarray(y * (stride + 1) + 1, (y + 1) * (stride + 1));
    if (!row.equals(expected.subarray(y * stride, (y + 1) * stride))) throw new Error(`${name}: row ${y} differs`);
  }
  checked += 1;
}
if (checked === 0) throw new Error("no PNG checked");
process.stdout.write(`PNG_ROUNDTRIP_OK images=${checked}\n`);
