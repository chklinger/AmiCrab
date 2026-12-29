#!/usr/bin/env node
// Checks every terminal request AmiCrab builds (dumped by
// build/host/test_term_proto DIR) against the parameter validators of the
// installed Gateway, read from its own bundle: terminal.open, .input,
// .resize, .close and device.scopes.requestUpgrade/.waitUpgrade.
//
//   node scripts/check-term-wire.mjs DUMP_DIR [--gateway OPENCLAW_DIST]
//
// Without --gateway every document is only re-parsed by Node. With it the
// validators are imported read-only from that installed package (required
// then); nothing connects to a Gateway. The export aliases of the minified bundle are
// resolved from its export statement by the validators' source names.
//
// With --gateway it also checks (1.0.18), read-only and offline:
//   - the method scopes of the installed Gateway: every terminal method
//     still needs operator.admin, the scope the terminal asks for;
//   - the owner of every dumped terminal.open against the installed
//     Gateway's own launch policy (createTerminalLaunchPolicy) with
//     multi-agent fixture configs: without agentId the Gateway refuses
//     ("... has no explicit owner", the refusal of 1.0.17) or picks its
//     default agent; with AmiCrab's agentId the PTY belongs to exactly
//     that agent, also when the config marks another agent as default.
import { mkdtempSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { pathToFileURL } from "node:url";

const [, , dumpDir, flag, distArg] = process.argv;
if (!dumpDir || (flag !== undefined && (flag !== "--gateway" || !distArg))) {
  process.stderr.write("usage: check-term-wire.mjs DUMP_DIR [--gateway OPENCLAW_DIST]\n");
  process.exit(2);
}
const dist = flag === "--gateway" ? distArg : null;
const wanted = {
  "terminal.open": "validateTerminalOpenParams",
  "terminal.input": "validateTerminalInputParams",
  "terminal.resize": "validateTerminalResizeParams",
  "terminal.close": "validateTerminalCloseParams",
  "device.scopes.requestUpgrade": "validateScopeUpgradeRequest",
  "device.scopes.waitUpgrade": "validateScopeUpgradeWait",
};
const names = Object.values(wanted);
if (dist === null) {
  let parsed = 0;
  const methods = new Set();
  for (const file of readdirSync(dumpDir).filter((name) => name.endsWith(".json"))) {
    const document = JSON.parse(readFileSync(join(dumpDir, file), "utf8"));
    if (document.type !== "req" || !wanted[document.method] || typeof document.params !== "object")
      throw new Error(`${file}: not a terminal request frame`);
    methods.add(document.method);
    parsed += 1;
  }
  if (methods.size !== names.length) throw new Error(`only ${methods.size} of ${names.length} methods dumped`);
  process.stdout.write(`TERM_WIRE_OK parsed-only documents=${parsed} methods=${methods.size}\n`);
  process.exit(0);
}
let bundle = null;
let aliases = null;
for (const file of readdirSync(dist).filter((name) => /^src-[A-Za-z0-9_-]+\.mjs$/.test(name))) {
  const text = readFileSync(join(dist, file), "utf8");
  const found = {};
  for (const name of names) {
    const match = text.match(new RegExp(`\\b${name} as ([A-Za-z0-9_$]+)`));
    if (match) found[name] = match[1];
  }
  if (Object.keys(found).length === names.length) {
    bundle = join(dist, file);
    aliases = found;
    break;
  }
}
if (!bundle) throw new Error(`no bundle in ${dist} exports all terminal validators`);
const module = await import(pathToFileURL(bundle).href);
const version = JSON.parse(readFileSync(join(dist, "..", "package.json"), "utf8")).version;

let checked = 0;
const seen = new Set();
for (const file of readdirSync(dumpDir).filter((name) => name.endsWith(".json")).sort()) {
  const document = JSON.parse(readFileSync(join(dumpDir, file), "utf8"));
  if (document.type !== "req" || typeof document.id !== "string" || typeof document.params !== "object")
    throw new Error(`${file}: not a request frame`);
  const name = wanted[document.method];
  if (!name) throw new Error(`${file}: unexpected method ${document.method}`);
  const validate = module[aliases[name]];
  if (typeof validate !== "function") throw new Error(`${name} is not a function in ${bundle}`);
  if (!validate(document.params)) {
    throw new Error(`${file}: ${document.method} params rejected: ${JSON.stringify(validate.errors ?? null)}`);
  }
  seen.add(document.method);
  checked += 1;
}
for (const method of Object.keys(wanted)) if (!seen.has(method)) throw new Error(`no dumped ${method}`);
// Negative controls: the validators are live (a wrong shape is refused).
if (module[aliases.validateTerminalOpenParams]({ cols: 0, rows: 24 })) throw new Error("open validator accepts cols 0");
if (module[aliases.validateTerminalInputParams]({ sessionId: "s", data: 1 })) throw new Error("input validator accepts a number");
if (module[aliases.validateScopeUpgradeRequest]({ scopes: [] })) throw new Error("upgrade validator accepts no scopes");
if (!module[aliases.validateTerminalOpenParams]({ agentId: "ops", cols: 80, rows: 24 }))
  throw new Error("open validator refuses agentId");
if (module[aliases.validateTerminalOpenParams]({ agentId: "", cols: 80, rows: 24 }))
  throw new Error("open validator accepts an empty agentId");

// Method scopes of the installed Gateway.
let scopeText = null;
for (const file of readdirSync(dist).filter((name) => /^core-method-policy-[A-Za-z0-9_-]+\.mjs$/.test(name))) {
  const text = readFileSync(join(dist, file), "utf8");
  if (text.includes("[`terminal.open`,")) scopeText = text;
}
if (!scopeText) throw new Error(`no core method policy in ${dist} lists terminal.open`);
for (const method of ["terminal.open", "terminal.input", "terminal.resize", "terminal.close"]) {
  const match = scopeText.match(new RegExp("\\[`" + method.replace(".", "\\.") + "`,`[^`]*`,`([^`]*)`"));
  if (!match) throw new Error(`no scope for ${method}`);
  if (match[1] !== "operator.admin") throw new Error(`${method} needs ${match[1]}, not operator.admin`);
}

// Owner of every dumped terminal.open under multi-agent fixtures.
let launch = null;
let policyAlias = null;
for (const file of readdirSync(dist).filter((name) => /^launch-[A-Za-z0-9_-]+\.mjs$/.test(name))) {
  const text = readFileSync(join(dist, file), "utf8");
  const match = text.match(/\bcreateTerminalLaunchPolicy as ([A-Za-z0-9_$]+)/);
  if (match && text.includes("//!src/gateway/terminal/launch.ts")) {
    launch = join(dist, file);
    policyAlias = match[1];
  }
}
if (!launch) throw new Error(`no terminal launch policy bundle in ${dist}`);
const createPolicy = (await import(pathToFileURL(launch).href))[policyAlias];
if (typeof createPolicy !== "function") throw new Error("createTerminalLaunchPolicy is not a function");
const workspace = mkdtempSync(join(tmpdir(), "amicrab-term-owner-"));
const longAgent = "a234567890123456789012345678901234567890123456789012345678901_-";
const roster = (defaultId) => ({
  agents: {
    list: ["main", "ops", longAgent].map((id) => ({ id, workspace, ...(id === defaultId ? { default: true } : {}) })),
  },
});
const fixtures = {
  "multi-agent": roster(null),
  "multi-agent-default-main": roster("main"),
  "multi-agent-default-ops": roster("ops"),
};
let owners = 0;
let refusalsReproduced = 0;
try {
  for (const file of readdirSync(dumpDir).filter((name) => name.endsWith(".json")).sort()) {
    const document = JSON.parse(readFileSync(join(dumpDir, file), "utf8"));
    if (document.method !== "terminal.open") continue;
    const agentId = document.params.agentId;
    for (const [name, config] of Object.entries(fixtures)) {
      const plan = createPolicy(config).resolve(agentId);
      if (agentId === undefined) {
        if (name === "multi-agent") {
          if (plan.ok || plan.block?.kind !== "owner-required" || !/has no explicit owner/.test(plan.block.message))
            throw new Error(`${file}: ${name}: no refusal without agentId: ${JSON.stringify(plan)}`);
          refusalsReproduced += 1;
        }
        continue;
      }
      if (!plan.ok) throw new Error(`${file}: ${name}: agent ${agentId} refused: ${JSON.stringify(plan.block)}`);
      if (plan.plan.agentId !== agentId)
        throw new Error(`${file}: ${name}: agent ${agentId} became ${plan.plan.agentId}`);
      owners += 1;
    }
  }
  // Controls: the policy is live (a wrong agent and the default are seen).
  if (createPolicy(fixtures["multi-agent"]).resolve("nobody").block?.kind !== "unknown-agent")
    throw new Error("launch policy accepts an unknown agent");
  if (createPolicy(fixtures["multi-agent-default-ops"]).resolve(undefined).plan?.agentId !== "ops")
    throw new Error("launch policy default changed: re-check the owner rule");
} finally {
  rmSync(workspace, { recursive: true, force: true });
}
if (owners === 0) throw new Error("no dumped terminal.open names an agent");
if (refusalsReproduced === 0) throw new Error("no dumped terminal.open without agentId");
process.stdout.write(
  `TERM_WIRE_OK gateway=${version} documents=${checked} methods=${seen.size} admin-scope=4 ` +
    `owner-checks=${owners} owner-refusal-reproduced=${refusalsReproduced}\n`,
);
