#!/usr/bin/env node
// Remote update of AmiCrab (the OpenClaw Companion) on an Amiga node (0.6.14 or later)
// through `openclaw nodes invoke`, without anybody at the Amiga.
//
//   node scripts/remote-update.mjs --node <id|name> --package <dir> [options]
//
// 1. device.info: install drawer, running version, trust mode.
// 2. fs.hash of every updatable package file on the Amiga; unchanged files
//    are skipped (--force uploads all).
// 3. Upload each changed file as <drawer>/<name>.new in 32 KiB chunks
//    (fs.writeFile with offset), then fs.hash it on the Amiga.
// 4. app.update with the manifest {version, files:[{name, sha256, size}]}:
//    the node verifies every upload, swaps <name> -> <name>.bak and
//    <name>.new -> <name> (rollback on any failure), answers, and restarts
//    through OpenClawStart RESTART, which rolls back again if the new node
//    does not reach the Gateway within --confirm seconds.
// 5. Wait until the node is connected again with the new version, then
//    check device.info and that OpenClawUpdate.pending is gone. Once that
//    confirmation succeeds, OpenClawStart also restarts a chat GUI that was
//    open when the update began; its unfinished composer draft is restored.
//
// Help, notices and locale catalogs (AmiCrab.guide, Credits.txt, LICENSE,
// THIRD-PARTY-NOTICES.txt, Help/<language>/AmiCrab.guide,
// Catalogs/<language>/OpenClaw.catalog) are
// not part of app.update (a 0.9.17 node does not know them): each changed
// one is uploaded as <name>.new, verified with fs.hash, and then renamed over
// the old file (fs.mkdir creates missing drawers first). The user's locale
// settings are never touched; LOCALE: is not written.
//
// 0.9.22: the chat program is AmiCrab with its own tool icon AmiCrab.info,
// installed in a drawer the user chose. The drawer comes from the node's
// device.info (installDir), never from a fixed path. Start-OpenClawNode,
// Stop-OpenClawNode and Uninstall-AmiCrab name that drawer; the installers
// generate them (OpenClawStart SETUP), so they are never sent. A node older
// than 0.9.22 does not know AmiCrab as a program: update it once with the
// Installer into its existing drawer.
//
// Identity, credentials and OpenClawNode.prefs are never sent.
//
// Options:
//   --profile NAME        openclaw --profile NAME (isolated Gateways)
//   --files a,b           only these package files
//   --force               upload files whose hash already matches
//   --chunk BYTES         upload chunk size (default 32768, max 33789)
//   --confirm SECONDS     watchdog window for the new node (default 120)
//   --approved            add "approved":true (needed in EXEC=SAFE mode)
//   --no-restart          swap only; the new version runs after a manual restart
//   --reconnect SECONDS   how long to wait for the new version (default 300)
//   --corrupt NAME        rollback proof: upload NAME with one flipped byte;
//                         the update must be refused and nothing may change
//   --expect-rollback     watchdog proof: the new node is expected not to come
//                         online; the old version must return
//   --version V           version to announce (default: $VER of the package's OpenClawNode)
//   --json FILE           write a machine-readable report

import { execFile } from "node:child_process";
import { createHash } from "node:crypto";
import { readFileSync, existsSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { promisify } from "node:util";

const run = promisify(execFile);
const UPDATABLE = ["AmiCrab", "AmiCrab.info", "OpenClawNode", "OpenClawStart", "README.txt"];
// Data files outside app.update, uploaded and renamed one by one.
const DOCUMENTS = ["AmiCrab.guide", "Credits.txt", "LICENSE", "THIRD-PARTY-NOTICES.txt",
  "Help/deutsch/AmiCrab.guide", "Catalogs/deutsch/OpenClaw.catalog"];
// The first node whose app.update knows the AmiCrab program.
const MIN_NODE_VERSION = [0, 9, 22];

function versionAtLeast(text, minimum) {
  const parts = /^(\d+)\.(\d+)\.(\d+)/.exec(text ?? "");
  if (!parts) return false;
  for (let i = 0; i < 3; i++) {
    const value = Number(parts[i + 1]);
    if (value !== minimum[i]) return value > minimum[i];
  }
  return true;
}

function parseArgs(argv) {
  const options = { chunk: 32768, confirm: 120, reconnect: 300, restart: true, files: null };
  for (let i = 0; i < argv.length; i++) {
    const arg = argv[i];
    const value = () => { if (i + 1 >= argv.length) throw new Error(`${arg} needs a value`); return argv[++i]; };
    switch (arg) {
      case "--node": options.node = value(); break;
      case "--package": options.package = value(); break;
      case "--profile": options.profile = value(); break;
      case "--files": options.files = value().split(",").map((s) => s.trim()).filter(Boolean); break;
      case "--force": options.force = true; break;
      case "--chunk": options.chunk = Number(value()); break;
      case "--confirm": options.confirm = Number(value()); break;
      case "--approved": options.approved = true; break;
      case "--no-restart": options.restart = false; break;
      case "--reconnect": options.reconnect = Number(value()); break;
      case "--corrupt": options.corrupt = value(); break;
      case "--expect-rollback": options.expectRollback = true; break;
      case "--json": options.json = value(); break;
      case "--version": options.version = value(); break;
      default: throw new Error(`unknown option ${arg}`);
    }
  }
  if (!options.node || !options.package) throw new Error("--node and --package are required");
  if (!(options.chunk > 0 && options.chunk <= 33789)) throw new Error("--chunk must be 1..33789");
  return options;
}

const options = parseArgs(process.argv.slice(2));
const started = Date.now();
const report = { node: options.node, package: options.package, steps: [], invokes: 0, uploadedBytes: 0 };
const say = (line) => { process.stdout.write(`${line}\n`); report.steps.push(line); };
const seconds = (ms) => (ms / 1000).toFixed(1);

function openclawArgs(args) {
  return options.profile ? ["--profile", options.profile, ...args] : args;
}

// fs.listDir: the plain array, or {entries,truncated:true} for a drawer too
// big for one answer (#48). A cut listing cannot prove a file is absent.
async function listNames(path) {
  const listing = await invoke("fs.listDir", { path });
  if (Array.isArray(listing)) return listing;
  if (listing?.truncated) throw new Error(`${path}: listing truncated; cannot check its entries`);
  throw new Error(`${path}: unexpected fs.listDir answer`);
}

async function invoke(command, params = {}, timeoutMs = 30000) {
  report.invokes += 1;
  const args = openclawArgs(["nodes", "invoke", "--node", options.node, "--command", command,
    "--params", JSON.stringify(params), "--invoke-timeout", String(timeoutMs),
    "--timeout", String(timeoutMs + 15000), "--json"]);
  let stdout;
  try {
    ({ stdout } = await run("openclaw", args, { maxBuffer: 64 * 1024 * 1024 }));
  } catch (error) {
    stdout = error.stdout ?? "";
  }
  const start = stdout.indexOf("{");
  let parsed;
  try { parsed = JSON.parse(stdout.slice(start, stdout.lastIndexOf("}") + 1)); } catch {
    throw new Error(`${command}: unreadable CLI output: ${stdout.slice(0, 300)}`);
  }
  if (parsed.ok) return parsed.payload ?? JSON.parse(parsed.payloadJSON ?? "{}");
  const error = new Error(`${command}: ${parsed.error?.message ?? "failed"}`);
  error.remote = parsed.error?.message ?? "";
  throw error;
}

async function describe() {
  try {
    const { stdout } = await run("openclaw", openclawArgs(["nodes", "describe", "--node", options.node, "--json"]),
      { maxBuffer: 4 * 1024 * 1024 });
    return JSON.parse(stdout.slice(stdout.indexOf("{")));
  } catch {
    return null;
  }
}

function join2(dir, name) {
  return /[:/]$/.test(dir) ? `${dir}${name}` : `${dir}/${name}`;
}

function packageVersion(dir) {
  const binary = readFileSync(join(dir, "OpenClawNode")).toString("latin1");
  const match = /\$VER: OpenClawNode ([^ ]+) \(/.exec(binary);
  if (!match) throw new Error("no $VER in the package's OpenClawNode");
  return match[1];
}

async function remoteHash(path) {
  try { return await invoke("fs.hash", { path }, 120000); } catch (error) {
    if (/NOT_FOUND/.test(error.remote ?? "")) return null;
    throw error;
  }
}

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

async function waitForVersion(version, sinceMs, deadlineSeconds) {
  const deadline = Date.now() + deadlineSeconds * 1000;
  let sawOffline = false;
  while (Date.now() < deadline) {
    const node = await describe();
    if (node && !node.connected) sawOffline = true;
    if (node?.connected && node.version === version && (node.connectedAtMs ?? 0) >= sinceMs) return { node, sawOffline };
    await sleep(3000);
  }
  return null;
}

try {
  const version = options.version ?? packageVersion(options.package);
  report.version = version;
  const before = await describe();
  if (!before?.connected) throw new Error(`node ${options.node} is not connected`);
  for (const command of ["fs.hash", "app.update"]) {
    if (!before.commands?.includes(command))
      throw new Error(`node does not offer ${command} (0.6.13 or older, Gateway allow list, or command surface not approved): install 0.6.14 by hand first`);
  }
  if (!versionAtLeast(before.version, MIN_NODE_VERSION))
    throw new Error(`node runs ${before.version}: install ${MIN_NODE_VERSION.join(".")} once with the Installer into its existing drawer`);
  const info = await invoke("device.info");
  const dir = info.installDir;
  if (!dir) throw new Error("device.info reports no installDir");
  if (info.execMode !== "trusted" && !options.approved)
    throw new Error("node runs EXEC=SAFE: set EXEC=TRUSTED in OpenClawNode.prefs or pass --approved");
  say(`node ${before.displayName} ${before.version} (${info.execMode}) at ${dir}; package ${version}`);
  report.fromVersion = before.version;
  const extra = options.approved ? { approved: true } : {};

  // Documents first: independent of the program swap, each one verified.
  const documents = (options.files ?? DOCUMENTS).filter((name) => DOCUMENTS.includes(name) &&
    existsSync(join(options.package, ...name.split("/"))));
  if (!options.corrupt) {
    for (const name of documents) {
      const data = readFileSync(join(options.package, ...name.split("/")));
      const sha256 = createHash("sha256").update(data).digest("hex");
      const path = join2(dir, name);
      const live = await remoteHash(path);
      if (live && live.sha256 === sha256 && live.bytes === data.length && !options.force) {
        say(`  ${name}: unchanged`);
        continue;
      }
      const parts = name.split("/").slice(0, -1);
      let drawer = dir;
      for (const part of parts) {
        drawer = join2(drawer, part);
        let present = true;
        try { await invoke("fs.listDir", { path: drawer }); } catch { present = false; }
        if (!present) await invoke("fs.mkdir", { path: drawer, idempotencyKey: `doc-${version}-mkdir-${drawer}-${started}`, ...extra });
      }
      const temporary = `${path}.new`;
      for (let offset = 0; offset < data.length; offset += options.chunk) {
        const part = data.subarray(offset, Math.min(data.length, offset + options.chunk));
        const result = await invoke("fs.writeFile", { path: temporary, dataBase64: part.toString("base64"), offset,
          ...(offset === 0 ? { overwrite: true } : {}), idempotencyKey: `doc-${version}-${name}-${offset}-${started}`, ...extra }, 60000);
        if (result.size !== offset + part.length) throw new Error(`${temporary}: size ${result.size} after chunk at ${offset}`);
        report.uploadedBytes += part.length;
      }
      const check = await invoke("fs.hash", { path: temporary }, 120000);
      if (check.sha256 !== sha256 || check.bytes !== data.length) throw new Error(`${temporary}: SHA-256 differs after upload`);
      if (live) await invoke("fs.delete", { path, idempotencyKey: `doc-${version}-delete-${name}-${started}`, ...extra });
      await invoke("fs.rename", { path: temporary, toPath: path, idempotencyKey: `doc-${version}-rename-${name}-${started}`, ...extra });
      const final = await invoke("fs.hash", { path }, 120000);
      if (final.sha256 !== sha256) throw new Error(`${path}: SHA-256 differs after rename`);
      say(`  ${name}: ${data.length} bytes uploaded, verified and in place`);
    }
  }

  // Plan: which files differ from the installed ones.
  let names = options.files ?? UPDATABLE;
  names = names.filter((name) => UPDATABLE.includes(name) && existsSync(join(options.package, name)));
  const plan = [];
  const liveBefore = {};
  for (const name of names) {
    const data = readFileSync(join(options.package, name));
    const sha256 = createHash("sha256").update(data).digest("hex");
    const live = await remoteHash(join2(dir, name));
    liveBefore[name] = live?.sha256 ?? null;
    if (live && live.sha256 === sha256 && live.bytes === data.length && !options.force && options.corrupt !== name) {
      say(`  ${name}: unchanged`);
      continue;
    }
    plan.push({ name, data, sha256, size: data.length });
  }
  if (plan.length === 0) {
    say(documents.length !== 0 ? "programs unchanged; documents checked" : "nothing to update");
    if (options.json) writeFileSync(options.json, `${JSON.stringify(report, null, 2)}\n`);
    process.exit(0);
  }

  // Upload in chunks, then verify on the Amiga.
  const uploadStart = Date.now();
  for (const file of plan) {
    const target = join2(dir, `${file.name}.new`);
    const data = Buffer.from(file.data);
    if (options.corrupt === file.name) data[data.length >> 1] ^= 0x5a;
    for (let offset = 0; offset < data.length || offset === 0; offset += options.chunk) {
      const part = data.subarray(offset, Math.min(data.length, offset + options.chunk));
      const result = await invoke("fs.writeFile", { path: target, dataBase64: part.toString("base64"), offset,
        ...(offset === 0 ? { overwrite: true } : {}), idempotencyKey: `upd-${version}-${file.name}-${offset}-${started}`, ...extra }, 60000);
      if (result.size !== offset + part.length) throw new Error(`${target}: size ${result.size} after chunk at ${offset}`);
      report.uploadedBytes += part.length;
      if (data.length === 0) break;
    }
    if (options.corrupt !== file.name) {
      const check = await invoke("fs.hash", { path: target }, 120000);
      if (check.sha256 !== file.sha256 || check.bytes !== file.size) throw new Error(`${target}: SHA-256 differs after upload`);
    }
    say(`  ${file.name}: ${file.size} bytes uploaded${options.corrupt === file.name ? " (deliberately corrupted)" : " and verified on the Amiga"}`);
  }
  report.uploadSeconds = seconds(Date.now() - uploadStart);

  const manifest = { version, files: plan.map(({ name, sha256, size }) => ({ name, sha256, size })),
    restart: options.restart, confirmSeconds: options.confirm, idempotencyKey: `app-update-${version}-${started}`, ...extra };
  const swapStart = Date.now();
  let applied;
  try {
    applied = await invoke("app.update", manifest, 300000);
  } catch (error) {
    if (!options.corrupt) throw error;
    say(`app.update refused as expected: ${error.remote}`);
    for (const file of plan) {
      const live = await remoteHash(join2(dir, file.name));
      if ((live?.sha256 ?? null) !== liveBefore[file.name]) throw new Error(`${file.name} changed despite the refused update`);
    }
    const after = await describe();
    if (!after?.connected || after.version !== before.version) throw new Error("node not running the previous version");
    say(`ROLLBACK_PROOF_OK: installed files unchanged, node still ${after.version}, connected`);
    report.result = "ROLLBACK_PROOF_OK";
    report.totalSeconds = seconds(Date.now() - started);
    if (options.json) writeFileSync(options.json, `${JSON.stringify(report, null, 2)}\n`);
    process.exit(0);
  }
  if (options.corrupt) throw new Error("the corrupted upload was installed");
  report.swapSeconds = seconds(Date.now() - swapStart);
  say(`app.update: ${applied.detail}`);
  if (!options.restart) {
    report.result = "SWAPPED_NO_RESTART";
  } else if (options.expectRollback) {
    const back = await waitForVersion(before.version, swapStart, options.confirm + options.reconnect);
    if (!back) throw new Error(`previous version ${before.version} did not come back`);
    for (const file of plan) {
      const live = await remoteHash(join2(dir, file.name));
      if ((live?.sha256 ?? null) !== liveBefore[file.name]) throw new Error(`${file.name} not restored by the watchdog`);
    }
    const listing = await listNames(dir);
    if (listing.includes("OpenClawUpdate.pending")) throw new Error("pending record left after the watchdog rollback");
    say(`WATCHDOG_ROLLBACK_OK: ${before.version} back online after ${seconds(Date.now() - swapStart)} s, files restored`);
    report.result = "WATCHDOG_ROLLBACK_OK";
  } else {
    const back = await waitForVersion(version, swapStart, options.reconnect);
    if (!back) throw new Error(`node did not come back as ${version} within ${options.reconnect} s`);
    report.reconnectSeconds = seconds(Date.now() - swapStart);
    const now = await invoke("device.info");
    if (now.version !== version) throw new Error(`device.info reports ${now.version}`);
    let pending = true;
    for (let i = 0; i < 20 && pending; i++) {
      const listing = await listNames(dir);
      pending = listing.includes("OpenClawUpdate.pending");
      if (pending) await sleep(2000);
    }
    if (pending) throw new Error("OpenClawUpdate.pending still present: the new node did not confirm");
    say(`UPDATE_OK: ${before.version} -> ${version}, online again after ${report.reconnectSeconds} s`);
    report.result = "UPDATE_OK";
  }
  report.totalSeconds = seconds(Date.now() - started);
  say(`invokes=${report.invokes} uploaded=${report.uploadedBytes} bytes upload=${report.uploadSeconds}s total=${report.totalSeconds}s`);
  if (options.json) writeFileSync(options.json, `${JSON.stringify(report, null, 2)}\n`);
} catch (error) {
  report.result = "FAILED";
  report.error = String(error.message ?? error);
  say(`REMOTE_UPDATE_FAILED: ${report.error}`);
  if (options.json) writeFileSync(options.json, `${JSON.stringify(report, null, 2)}\n`);
  process.exit(1);
}
