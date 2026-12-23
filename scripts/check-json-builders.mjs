#!/usr/bin/env node
// Re-parses every request document test_json_builders dumped
// ("name<TAB>json" per line) with Node's JSON.parse.
import { readFileSync } from "node:fs";

const lines = readFileSync(process.argv[2], "utf8").split("\n").filter(Boolean);
for (const line of lines) {
  const tab = line.indexOf("\t");
  const name = line.slice(0, tab);
  const document = JSON.parse(line.slice(tab + 1));
  if (document.type !== "req" || typeof document.method !== "string" || typeof document.params !== "object")
    throw new Error(`${name}: not a request frame`);
}
if (lines.length === 0) throw new Error("no documents");
process.stdout.write(`JSON_BUILDERS_OK documents=${lines.length}\n`);
