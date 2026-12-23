#!/usr/bin/env node
// Validates the sidebar's sessions.* requests that test_session_archive
// dumped ("name<TAB>json" per line): each is parsed as a request frame and,
// when an installed Gateway dist is found (OPENCLAW_DIST), its params are
// checked with that Gateway's own compiled validators. Only local files are
// read; no Gateway is contacted.
// Usage: check-session-requests.mjs <dump-file> [--require-gateway]

import { readFileSync, readdirSync } from "node:fs";
import { join } from "node:path";

const [, , file, flag] = process.argv;
if (!file) {
  process.stderr.write("usage: check-session-requests.mjs <dump-file> [--require-gateway]\n");
  process.exit(2);
}

const byMethod = {
  "sessions.list": "validateSessionsListParams",
  "sessions.patch": "validateSessionsPatchParams",
  "sessions.create": "validateSessionsCreateParams",
};

async function loadValidators() {
  const dist = process.env.OPENCLAW_DIST;
  if (!dist) return null;
  let names;
  try { names = readdirSync(dist).filter((name) => name.endsWith(".mjs")); } catch { return null; }
  for (const name of names) {
    const text = readFileSync(join(dist, name), "utf8");
    if (!text.includes("validateSessionsPatchParams as ")) continue;
    const module = await import(join(dist, name));
    const found = {};
    for (const validator of Object.values(byMethod)) {
      const alias = new RegExp(`${validator} as (\\w+)`).exec(text)?.[1];
      if (alias && typeof module[alias] === "function") found[validator] = module[alias];
    }
    if (Object.keys(found).length === Object.keys(byMethod).length) return { found, source: name };
  }
  return null;
}

const gateway = await loadValidators();
if (!gateway && flag === "--require-gateway") {
  process.stderr.write("Gateway validators not found (set OPENCLAW_DIST)\n");
  process.exit(1);
}
const lines = readFileSync(file, "utf8").split("\n").filter(Boolean);
if (lines.length === 0) throw new Error("no requests");
let validated = 0;
for (const line of lines) {
  const tab = line.indexOf("\t");
  const name = line.slice(0, tab);
  const frame = JSON.parse(line.slice(tab + 1));
  const validator = byMethod[frame.method];
  if (frame.type !== "req" || !validator || typeof frame.params !== "object")
    throw new Error(`${name}: not a sessions request frame`);
  if (frame.method === "sessions.patch" && "archived" in frame.params &&
      (typeof frame.params.expectedSessionId !== "string" || frame.params.expectedArchived !== !frame.params.archived))
    throw new Error(`${name}: lifecycle change without its expectations`);
  if (gateway) {
    const check = gateway.found[validator];
    if (!check(frame.params))
      throw new Error(`${name}: rejected by ${validator}: ${JSON.stringify(check.errors?.slice(0, 2))}`);
    validated += 1;
  }
}
process.stdout.write(`SESSION_REQUESTS_OK documents=${lines.length} gateway_validated=${validated}` +
  `${gateway ? ` source=${gateway.source}` : ""}\n`);
