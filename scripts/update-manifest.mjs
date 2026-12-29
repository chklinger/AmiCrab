#!/usr/bin/env node
// AmiCrab online update manifests. Node.js only, no packages.
//
//   node scripts/update-manifest.mjs keygen --out DIR
//       A new disposable TEST key pair: DIR/update-test.key (secret, mode
//       0600) and DIR/update-test.pub (32-byte public key, hex). DIR must
//       not hold a key yet. Inside this source tree only under build/.
//       There is no release key file: the release key lives only in the
//       build machine's Keychain (scripts/release-sign.mjs, docs/RELEASE.md).
//   node scripts/update-manifest.mjs header --pub FILE --out FILE.h
//       oc_update_test_key.h for a test build (refuses a release key).
//   node scripts/update-manifest.mjs make --key FILE --version a.b.c
//       --build N --date DD.MM.YYYY --tag va.b.c --archive FILE.lha
//       --stage DRAWER [--notes FILE] --out FILE
//       Writes a signed TEST manifest (QA builds). The archive's size and
//       SHA-256 come from FILE.lha, the drawer name from the basename of
//       --stage, the file list from the online-update files present in
//       --stage. Release manifests are made only by
//       `scripts/release-sign.mjs release`; a key file never signs one.
//   node scripts/update-manifest.mjs verify --pub FILE|HEX --channel C FILE
//       An independent check (Node's Ed25519) of a manifest: syntax,
//       key id, channel, signature. Exit 0 when valid.
//   node scripts/update-manifest.mjs sign-raw --key FILE --in BODY --out FILE
//       Signs an arbitrary body with a test key (tests of malformed
//       manifests only).
//
// The format is described in include/openclaw/oc_update_manifest.h. The
// functions buildBody, signedManifest and verifyManifestData are shared
// with scripts/release-sign.mjs.
import { createHash, createPrivateKey, createPublicKey, generateKeyPairSync, sign, verify } from 'node:crypto';
import { chmodSync, existsSync, mkdirSync, readFileSync, statSync, writeFileSync } from 'node:fs';
import { basename, dirname, join, resolve, sep } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

export const CONTEXT = 'AmiCrab-Update-Signature-1\n';
const FORMAT = 'AmiCrab-Update 1';
// The online update's files (oc_update_scope_kind in src/oc_update.c), in this order.
const ONLINE_FILES = [
  'AmiCrab', 'OpenClawNode', 'OpenClawStart', 'README.txt', 'AmiCrab.guide',
  'Help/deutsch/AmiCrab.guide', 'Catalogs/deutsch/OpenClaw.catalog', 'LICENSE', 'THIRD-PARTY-NOTICES.txt',
];
const PKCS8_PREFIX = Buffer.from('302e020100300506032b657004220420', 'hex');
const SPKI_PREFIX = Buffer.from('302a300506032b6570032100', 'hex');
const TREE = resolve(dirname(fileURLToPath(import.meta.url)), '..');

export class ManifestError extends Error {}

function fail(message) {
  throw new ManifestError(message);
}

function args(list) {
  const out = { _: [] };
  for (let i = 0; i < list.length; i++) {
    if (list[i].startsWith('--')) {
      const name = list[i].slice(2);
      if (i + 1 >= list.length || list[i + 1].startsWith('--')) out[name] = true;
      else out[name] = list[++i];
    } else out._.push(list[i]);
  }
  return out;
}

const sha256 = (data) => createHash('sha256').update(data).digest('hex');
export const keyId = (pub) => sha256(pub).slice(0, 16);

function privateFromSeed(seed) {
  return createPrivateKey({ key: Buffer.concat([PKCS8_PREFIX, seed]), format: 'der', type: 'pkcs8' });
}

function publicRaw(key) {
  const der = createPublicKey(key).export({ format: 'der', type: 'spki' });
  return der.subarray(der.length - 32);
}

function publicFromRaw(raw) {
  return createPublicKey({ key: Buffer.concat([SPKI_PREFIX, raw]), format: 'der', type: 'spki' });
}

function insideTree(path) {
  const p = resolve(path);
  return p === TREE || p.startsWith(TREE + sep);
}

function loadKey(file) {
  let data;
  try { data = JSON.parse(readFileSync(file, 'utf8')); } catch { fail(`cannot read key ${file}`); }
  if (data.kind === 'amicrab-update-release-key')
    fail('a release key file is never used: release manifests are signed with the Keychain key (scripts/release-sign.mjs release)');
  if (data.kind !== 'amicrab-update-test-key') fail('not an AmiCrab update test key');
  const channel = 'test';
  const seed = Buffer.from(data.seed, 'hex');
  if (seed.length !== 32) fail('bad key');
  const key = privateFromSeed(seed);
  return { key, channel, pub: publicRaw(key) };
}

function loadPub(value) {
  let hex = value;
  if (existsSync(value)) hex = readFileSync(value, 'utf8').trim();
  if (!/^[0-9a-f]{64}$/.test(hex)) fail('public key must be 64 lowercase hex digits');
  return Buffer.from(hex, 'hex');
}

function keygen(opts) {
  const channel = opts.channel || 'test';
  if (channel !== 'test')
    fail('only disposable test keys are made here; the release key is made once in the Keychain (scripts/release-sign.mjs init)');
  if (!opts.out || opts.out === true) fail('--out DIR');
  const dir = resolve(opts.out);
  if (insideTree(dir) && !dir.startsWith(join(TREE, 'build') + sep))
    fail('inside the source tree a test key may only be made under build/');
  const name = 'update-test';
  mkdirSync(dir, { recursive: true });
  const keyFile = join(dir, `${name}.key`);
  const pubFile = join(dir, `${name}.pub`);
  if (existsSync(keyFile) || existsSync(pubFile)) fail(`${dir} already holds a key; it is never replaced`);
  const { privateKey } = generateKeyPairSync('ed25519');
  const der = privateKey.export({ format: 'der', type: 'pkcs8' });
  const seed = der.subarray(der.length - 32);
  const pub = publicRaw(privateKey);
  writeFileSync(keyFile, JSON.stringify({ kind: `amicrab-update-${channel}-key`, seed: seed.toString('hex') }) + '\n',
    { mode: 0o600, flag: 'wx' });
  chmodSync(keyFile, 0o600);
  writeFileSync(pubFile, pub.toString('hex') + '\n', { flag: 'wx' });
  process.stdout.write(`${channel} key ${keyId(pub)}: ${keyFile}\n`);
}

function header(opts) {
  if (!opts.pub || !opts.out) fail('--pub FILE --out FILE.h');
  if (!basename(String(opts.pub)).startsWith('update-test')) fail('only a test key goes into a test build header');
  const pub = loadPub(opts.pub);
  const bytes = [...pub].map((b) => `0x${b.toString(16).padStart(2, '0')}`);
  const lines = [];
  for (let i = 0; i < 32; i += 8) lines.push('    ' + bytes.slice(i, i + 8).join(', '));
  const text = `/* Generated by scripts/update-manifest.mjs header: a disposable TEST key
 * (id ${keyId(pub)}). Only for OC_UPDATE_TEST_BUILD; never committed. */
#ifndef OC_UPDATE_TEST_KEY_H
#define OC_UPDATE_TEST_KEY_H
#define OC_UPDATE_TEST_KEY_ID "${keyId(pub)}"
#define OC_UPDATE_TEST_KEY_BYTES \\
${lines.join(', \\\n')}
#endif
`;
  writeFileSync(opts.out, text);
}

function safeName(name, slash) {
  if (typeof name !== 'string' || name.length === 0) return false;
  const parts = slash ? name.split('/') : [name];
  return parts.every((p) => p.length > 0 && p !== '.' && p !== '..' && /^[A-Za-z0-9._-]+$/.test(p));
}

function noteLines(file) {
  if (!file) return [];
  const raw = readFileSync(file);
  // Notes are ISO-8859-1 on the Amiga; UTF-8 input is converted.
  let text = raw.toString('utf8');
  if (text.includes('�')) text = raw.toString('latin1');
  const lines = text.replace(/\r\n/g, '\n').replace(/\n+$/, '').split('\n');
  for (const line of lines) {
    const bytes = Buffer.from(line, 'latin1');
    if (Buffer.from(bytes.toString('latin1'), 'latin1').toString('latin1') !== line) fail(`note not ISO-8859-1: ${line}`);
    if (bytes.length > 95) fail(`note longer than 95 bytes: ${line}`);
    for (const b of bytes) if (!((b >= 0x20 && b <= 0x7e) || b >= 0xa0)) fail(`note has a control character: ${line}`);
  }
  if (lines.length > 24) fail('at most 24 note lines');
  return lines;
}

function signBody(body, key) {
  const message = Buffer.concat([Buffer.from(CONTEXT, 'latin1'), body]);
  return sign(null, message, key).toString('hex');
}

// The exact bytes an Ed25519 signature of a manifest covers.
export function signedMessage(body) {
  return Buffer.concat([Buffer.from(CONTEXT, 'latin1'), body]);
}

// The unsigned manifest body (Buffer, ISO-8859-1). Throws ManifestError.
export function buildBody({ channel, pub, version, build, date, tag, archive: archiveFile, stage, notes }) {
  if (channel !== 'test' && channel !== 'release') fail('channel test|release');
  if (!Buffer.isBuffer(pub) || pub.length !== 32) fail('public key');
  if (!/^(0|[1-9][0-9]{0,3})\.(0|[1-9][0-9]{0,3})\.(0|[1-9][0-9]{0,3})$/.test(version)) fail('--version a.b.c');
  if (!/^(0|[1-9][0-9]{0,4})$/.test(build) || Number(build) > 65535) fail('--build 0..65535');
  if (!/^[0-9.-]{1,47}$/.test(date)) fail('--date');
  if (!safeName(tag, false)) fail('--tag');
  const archive = basename(archiveFile);
  if (!safeName(archive, false) || !archive.endsWith('.lha')) fail('archive name');
  const drawer = basename(resolve(stage));
  if (!safeName(drawer, false)) fail('drawer name');
  let archiveData;
  try { archiveData = readFileSync(archiveFile); } catch { fail(`cannot read ${archiveFile}`); }
  if (archiveData.length === 0 || archiveData.length > 4 * 1024 * 1024) fail('archive size');
  const files = [];
  for (const name of ONLINE_FILES) {
    const path = join(stage, ...name.split('/'));
    if (!existsSync(path) || !statSync(path).isFile()) continue;
    const data = readFileSync(path);
    files.push(`file ${name} ${data.length} ${sha256(data)}`);
  }
  if (!files.some((f) => f.startsWith('file AmiCrab '))) fail('the stage has no AmiCrab');
  const lines_ = noteLines(notes);
  const lines = [
    FORMAT, `channel ${channel}`, `key ${keyId(pub)}`, `version ${version}`, `build ${build}`,
    `date ${date}`, `tag ${tag}`, `archive ${archive}`, `archive-size ${archiveData.length}`,
    `archive-sha256 ${sha256(archiveData)}`, `drawer ${drawer}`, `files ${files.length}`, ...files,
    `notes ${lines_.length}`, ...lines_.map((n) => (n === '' ? 'note' : `note ${n}`)),
  ];
  return Buffer.from(lines.join('\n') + '\n', 'latin1');
}

// Body + signature line; refuses a malformed signature and a manifest over 8192 bytes.
export function signedManifest(body, sigHex) {
  if (!/^[0-9a-f]{128}$/.test(sigHex)) fail('signature must be 128 lowercase hex digits');
  const out = Buffer.concat([body, Buffer.from(`signature ${sigHex}\n`, 'latin1')]);
  if (out.length > 8192) fail('manifest larger than 8192 bytes');
  return out;
}

// Node's independent check of a whole manifest; throws ManifestError.
export function verifyManifestData(data, pub, channel) {
  if (data.length > 8192) fail('too large');
  const text = data.toString('latin1');
  if (!text.endsWith('\n') || text.includes('\r')) fail('line endings');
  const lines = text.slice(0, -1).split('\n');
  const last = lines.pop();
  const m = /^signature ([0-9a-f]{128})$/.exec(last);
  if (!m) fail('signature line');
  if (lines[0] !== FORMAT) fail('format line');
  if (lines[1] !== `channel ${channel}`) fail('channel');
  if (lines[2] !== `key ${keyId(pub)}`) fail('key id');
  const body = Buffer.from(lines.join('\n') + '\n', 'latin1');
  if (!verify(null, signedMessage(body), publicFromRaw(pub), Buffer.from(m[1], 'hex'))) fail('signature not valid');
}

function make(opts) {
  for (const k of ['key', 'version', 'build', 'date', 'tag', 'archive', 'stage', 'out'])
    if (!opts[k] || opts[k] === true) fail(`--${k} missing`);
  const { key, channel, pub } = loadKey(opts.key);
  if (opts.channel && opts.channel !== channel) fail(`this key signs only the channel ${channel}`);
  const body = buildBody({ channel, pub, version: opts.version, build: opts.build, date: opts.date, tag: opts.tag,
    archive: opts.archive, stage: opts.stage, notes: opts.notes });
  writeFileSync(opts.out, signedManifest(body, signBody(body, key)));
  process.stdout.write(`${channel} manifest ${opts.version}+${opts.build}: ${opts.out}\n`);
}

function signRaw(opts) {
  if (!opts.key || !opts.in || !opts.out) fail('--key FILE --in BODY --out FILE');
  const { key } = loadKey(opts.key);
  const body = readFileSync(opts.in);
  writeFileSync(opts.out, Buffer.concat([body, Buffer.from(`signature ${signBody(body, key)}\n`, 'latin1')]));
}

function verifyManifest(opts) {
  const file = opts._[0];
  if (!file || !opts.pub || !opts.channel) fail('verify --pub FILE|HEX --channel C FILE');
  verifyManifestData(readFileSync(file), loadPub(opts.pub), opts.channel);
  process.stdout.write('manifest verified\n');
}

function main(argv) {
  const [command, ...rest] = argv;
  const opts = args(rest);
  switch (command) {
    case 'keygen': keygen(opts); break;
    case 'header': header(opts); break;
    case 'make': make(opts); break;
    case 'verify': verifyManifest(opts); break;
    case 'sign-raw': signRaw(opts); break;
    default: fail('keygen | header | make | verify | sign-raw');
  }
}

if (process.argv[1] && import.meta.url === pathToFileURL(resolve(process.argv[1])).href) {
  try {
    main(process.argv.slice(2));
  } catch (e) {
    if (!(e instanceof ManifestError)) throw e;
    process.stderr.write(`update-manifest: ${e.message}\n`);
    process.exitCode = 1;
  }
}
