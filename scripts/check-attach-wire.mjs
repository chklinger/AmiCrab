#!/usr/bin/env node
// Checks the chat.send frames with pictures that test_chat_attach wrote
// (<name>.frame, <name>.<i>.png, <name>.expect): each frame is read as a
// masked RFC 6455 client frame, unmasked, parsed as a Gateway request and
// compared with what the test meant to send. Every attachment, in order
// (0.9.32: up to four), must decode to exactly its PNG's bytes, and each
// PNG must be a valid image of the announced size. With OPENCLAW_DIST naming an installed Gateway dist, the
// params are also checked by that Gateway's own chat.send validator and its
// attachment normalizer. Files (0.9.35; "file<TAB>type<TAB>name" in the
// .expect, bytes in <name>.<i>.bin) must be "type":"file" with that type,
// "origin":"file", their sizeBytes and exactly their bytes, mixed with
// pictures in the order attached.
// With --gateway-parse every frame's attachments also go through the
// Gateway's own parseMessageWithAttachments (acceptNonImage, as chat.send
// calls it): every file must be offloaded with its name, type and size and
// the stored bytes must equal the sent ones. That writes the Gateway's media
// store, so it runs only with HOME and OPENCLAW_STATE_DIR naming one fresh
// directory outside the real ~/.openclaw (the Makefile makes one).
// Only local files are read; no Gateway is contacted.
// Usage: check-attach-wire.mjs <dir> [--require-gateway] [--gateway-parse]

import { readFileSync, readdirSync } from "node:fs";
import { join, resolve, sep } from "node:path";
import { userInfo } from "node:os";
import { inflateSync, crc32 } from "node:zlib";

const [, , dir, ...flags] = process.argv;
const flag = flags.includes("--require-gateway") ? "--require-gateway" : undefined;
const wantParse = flags.includes("--gateway-parse");
if (!dir) {
  process.stderr.write("usage: check-attach-wire.mjs <dir> [--require-gateway] [--gateway-parse]\n");
  process.exit(2);
}

// The one masked text frame a client may send: FIN, opcode 1, MASK.
export function readClientFrame(bytes) {
  if (bytes.length < 6) throw new Error("frame too short");
  if (bytes[0] !== 0x81) throw new Error(`first byte ${bytes[0].toString(16)}: not one final text frame`);
  if ((bytes[1] & 0x80) === 0) throw new Error("client frame without mask");
  let length = bytes[1] & 0x7f;
  let offset = 2;
  if (length === 126) {
    length = bytes.readUInt16BE(2);
    if (length < 126) throw new Error("16-bit length for a short payload");
    offset = 4;
  } else if (length === 127) {
    if (bytes.readUInt32BE(2) !== 0) throw new Error("payload beyond 4 GiB");
    length = bytes.readUInt32BE(6);
    if (length < 65536) throw new Error("64-bit length for a short payload");
    offset = 10;
  }
  const mask = bytes.subarray(offset, offset + 4);
  offset += 4;
  if (bytes.length !== offset + length) throw new Error(`frame holds ${bytes.length - offset} payload bytes, header says ${length}`);
  const payload = Buffer.alloc(length);
  for (let i = 0; i < length; i++) payload[i] = bytes[offset + i] ^ mask[i & 3];
  return payload;
}

// Signature, chunk CRCs, IHDR, and a zlib stream of exactly the rows.
export function readPng(png) {
  if (png.subarray(0, 8).toString("hex") !== "89504e470d0a1a0a") throw new Error("PNG signature");
  let offset = 8;
  let header = null;
  let end = false;
  const idat = [];
  while (offset < png.length) {
    const length = png.readUInt32BE(offset);
    const type = png.subarray(offset + 4, offset + 8).toString("latin1");
    const data = png.subarray(offset + 8, offset + 8 + length);
    if (crc32(png.subarray(offset + 4, offset + 8 + length)) !== png.readUInt32BE(offset + 8 + length))
      throw new Error(`PNG ${type} CRC`);
    if (type === "IHDR") header = { width: data.readUInt32BE(0), height: data.readUInt32BE(4), depth: data[8], type: data[9] };
    if (type === "IDAT") idat.push(data);
    if (type === "IEND") end = true;
    offset += 12 + length;
  }
  if (!header || !end || offset !== png.length) throw new Error("PNG chunks");
  const channels = header.type === 2 ? 3 : 1;
  const stride = Math.ceil((header.width * channels * header.depth) / 8);
  if (inflateSync(Buffer.concat(idat)).length !== (stride + 1) * header.height) throw new Error("PNG rows");
  return header;
}

async function loadGateway() {
  const dist = process.env.OPENCLAW_DIST;
  if (!dist) return null;
  let names;
  try { names = readdirSync(dist).filter((name) => name.endsWith(".mjs")); } catch { return null; }
  const found = {};
  for (const name of names) {
    const text = readFileSync(join(dist, name), "utf8");
    for (const [key, symbol] of [["validate", "validateChatSendParams"], ["normalize", "normalizeRpcAttachmentsToChatAttachments"],
      ...(wantParse && name.startsWith("chat-attachments-") ? [["parse", "parseMessageWithAttachments"]] : [])]) {
      if (found[key]) continue;
      const alias = new RegExp(`${symbol} as (\\w+)`).exec(text)?.[1];
      if (!alias) continue;
      const module = await import(join(dist, name));
      if (typeof module[alias] === "function") found[key] = { call: module[alias], source: name };
    }
    if (found.validate && found.normalize && (!wantParse || found.parse)) break;
  }
  return found.validate ? found : null;
}

// The parser writes the media store: only into a private, fresh state.
if (wantParse) {
  const state = process.env.OPENCLAW_STATE_DIR ? resolve(process.env.OPENCLAW_STATE_DIR) : "";
  const scratch = process.env.HOME ? resolve(process.env.HOME) : "";
  // The account's real home from the user database, not from HOME.
  const realHome = resolve(userInfo().homedir);
  if (!state || !scratch || !state.startsWith(scratch + sep) || scratch === realHome ||
      (state + sep).startsWith(join(realHome, ".openclaw") + sep)) {
    process.stderr.write("--gateway-parse needs HOME and OPENCLAW_STATE_DIR inside one fresh scratch directory\n");
    process.exit(2);
  }
}
const gateway = await loadGateway();
if (!gateway && flag === "--require-gateway") {
  process.stderr.write("Gateway chat.send validator not found (set OPENCLAW_DIST)\n");
  process.exit(1);
}
if (wantParse && !gateway?.parse) {
  process.stderr.write("Gateway parseMessageWithAttachments not found (set OPENCLAW_DIST)\n");
  process.exit(1);
}

const names = readdirSync(dir).filter((file) => file.endsWith(".frame")).sort();
if (names.length === 0) throw new Error("no frames");
let validated = 0;
let parsed = 0;
let bytes = 0;
let pictures = 0;
let files = 0;
for (const file of names) {
  const name = file.replace(/\.frame$/, "");
  const fail = (text) => { throw new Error(`${name}: ${text}`); };
  const [sessionKey, run, textKind, ...rest] = readFileSync(join(dir, `${name}.expect`), "utf8").split("\n");
  const wanted = rest.filter((line) => line !== "").map((line) => {
    const parts = line.split("\t");
    return parts.length === 3 && parts[0] === "file" ? { file: true, mime: parts[1], name: parts[2] } : { file: false, name: line };
  });
  const fileNames = wanted.map((entry) => entry.name);
  if (fileNames.length < 1 || fileNames.length > 4) fail(`expects ${fileNames.length} attachments`);
  const pngs = wanted.map((entry, index) => readFileSync(join(dir, `${name}.${index}.${entry.file ? "bin" : "png"}`)));
  let payload;
  try { payload = readClientFrame(readFileSync(join(dir, file))); } catch (error) { fail(error.message); }
  const text = payload.toString("utf8");
  if (!Buffer.from(text, "utf8").equals(payload)) fail("payload is not valid UTF-8");
  const frame = JSON.parse(text);
  if (frame.type !== "req" || frame.method !== "chat.send" || typeof frame.id !== "string") fail("not a chat.send request");
  const params = frame.params;
  if (params.sessionKey !== sessionKey) fail(`sessionKey ${params.sessionKey}`);
  if (params.idempotencyKey !== run) fail(`idempotencyKey ${params.idempotencyKey}`);
  if (typeof params.message !== "string" || (params.message === "") !== (textKind === "empty")) fail("message");
  if (!Array.isArray(params.attachments) || params.attachments.length !== fileNames.length)
    fail(`${fileNames.length} attachments expected, got ${params.attachments?.length}`);
  params.attachments.forEach((attachment, index) => {
    const at = `attachment ${index}`;
    const entry = wanted[index];
    if (entry.file) {
      const keys = Object.keys(attachment).sort().join(",");
      if (attachment.type !== "file" || attachment.mimeType !== entry.mime || attachment.fileName !== entry.name ||
          attachment.origin !== "file" || attachment.sizeBytes !== pngs[index].length ||
          keys !== "content,fileName,mimeType,origin,sizeBytes,type")
        fail(`${at} ${JSON.stringify({ ...attachment, content: undefined })}`);
      if (/[:/]/.test(attachment.fileName)) fail(`${at}: file name carries a drawer or volume`);
      if (typeof attachment.content !== "string" || !/^[A-Za-z0-9+/]*={0,2}$/.test(attachment.content) ||
          attachment.content.length % 4 !== 0) fail(`${at}: content is not padded standard base64`);
      const decoded = Buffer.from(attachment.content, "base64");
      if (decoded.toString("base64") !== attachment.content) fail(`${at}: content is not canonical base64`);
      if (!decoded.equals(pngs[index])) fail(`${at}: content decodes to ${decoded.length} bytes that differ from the ${pngs[index].length} file bytes`);
      return;
    }
    if (attachment.type !== "image" || attachment.mimeType !== "image/png" || attachment.fileName !== fileNames[index])
      fail(`${at} ${JSON.stringify({ ...attachment, content: undefined })}`);
    if (typeof attachment.content !== "string" || !/^[A-Za-z0-9+/]*={0,2}$/.test(attachment.content) ||
        attachment.content.length % 4 !== 0) fail(`${at}: content is not padded standard base64`);
    const decoded = Buffer.from(attachment.content, "base64");
    if (decoded.toString("base64") !== attachment.content) fail(`${at}: content is not canonical base64`);
    if (!decoded.equals(pngs[index])) fail(`${at}: content decodes to ${decoded.length} bytes that differ from the ${pngs[index].length} PNG bytes`);
    let header;
    try { header = readPng(decoded); } catch (error) { fail(`${at}: ${error.message}`); }
    if (attachment.width !== header.width || attachment.height !== header.height)
      fail(`${at}: announced ${attachment.width}x${attachment.height}, PNG is ${header.width}x${header.height}`);
  });
  if (gateway) {
    if (!gateway.validate.call(params))
      fail(`rejected by validateChatSendParams: ${JSON.stringify(gateway.validate.call.errors?.slice(0, 2))}`);
    if (gateway.normalize) {
      const normalized = gateway.normalize.call(params.attachments);
      if (normalized.length !== params.attachments.length ||
          normalized.some((entry, index) => entry.content !== params.attachments[index].content ||
            entry.mimeType !== (wanted[index].file ? wanted[index].mime : "image/png") || entry.fileName !== fileNames[index] ||
            (wanted[index].file && (entry.origin !== "file" || entry.sizeBytes !== pngs[index].length))))
        fail("the Gateway's attachment normalizer changed, reordered or dropped an attachment");
    }
    validated += 1;
  }
  if (wantParse) {
    const normalized = gateway.normalize.call(params.attachments);
    const logged = [];
    const log = { warn: (m) => logged.push(m), info: () => {}, error: (m) => logged.push(m) };
    let result;
    try {
      result = await gateway.parse.call(params.message, normalized,
        { acceptNonImage: true, maxBytes: 20971520, supportsImages: true, log });
    } catch (error) { fail(`the Gateway's parser refused it: ${error.message}`); }
    const sentFiles = wanted.map((entry, index) => ({ ...entry, bytes: pngs[index] })).filter((entry) => entry.file);
    if (result.media.length !== sentFiles.length) fail(`parser offloaded ${result.media.length} of ${sentFiles.length} files`);
    sentFiles.forEach((entry, index) => {
      const fact = result.media[index];
      if (fact.fileName !== entry.name || fact.origin !== "file" || fact.sizeBytes !== entry.bytes.length)
        fail(`parser fact ${index}: ${JSON.stringify({ ...fact, path: undefined })}`);
      if (!readFileSync(fact.path).equals(entry.bytes)) fail(`parser stored other bytes for ${entry.name}`);
      if (!result.message.includes(`[media attached: ${fact.url}]`)) fail(`message lacks the marker of ${entry.name}`);
    });
    if (result.images.length + result.imageOrder.filter((kind) => kind === "offloaded").length !==
        wanted.filter((entry) => !entry.file).length) fail("parser lost a picture");
    parsed += 1;
  }
  pictures += wanted.filter((entry) => !entry.file).length;
  files += wanted.filter((entry) => entry.file).length;
  bytes += pngs.reduce((sum, png) => sum + png.length, 0);
}
process.stdout.write(`ATTACH_WIRE_OK frames=${names.length} pictures=${pictures} files=${files} bytes=${bytes} gateway_validated=${validated} gateway_parsed=${parsed}` +
  `${gateway ? ` source=${gateway.validate.source}${gateway.normalize ? "+" + gateway.normalize.source : ""}` : ""}\n`);
