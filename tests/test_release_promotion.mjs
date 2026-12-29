// Tests of the release trust key, the Keychain release signing and the
// promotion of one signed archive + manifest (scripts/release-sign.mjs,
// scripts/release-key.mjs, scripts/promote-release.mjs,
// scripts/update-manifest.mjs, tools/release-signer/main.swift). Run by
// `make test-release`.
//
// Every key here is a disposable fixture in a temporary directory outside
// the tree, deleted afterwards. The login Keychain is never opened: the
// orchestration is tested with a fake signer (a script holding a fixture
// seed), the real Swift helper only with a disposable keychain file
// (--test-keychain). Each test works on a copy of oc_update_keys.h.
import assert from 'node:assert/strict';
import { execFileSync, spawnSync } from 'node:child_process';
import { createHash, createPrivateKey, generateKeyPairSync, sign as nodeSign } from 'node:crypto';
import {
  chmodSync, copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync,
} from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { after, before, describe, test } from 'node:test';
import { fileURLToPath } from 'node:url';
import { readHeader, trustKey } from '../scripts/release-key.mjs';
import { buildBody, signedManifest, signedMessage } from '../scripts/update-manifest.mjs';

const TREE = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const KEYS_H = join(TREE, 'include', 'openclaw', 'oc_update_keys.h');
const CHECKER = join(TREE, 'build', 'host', 'update-check');
const RK = join(TREE, 'scripts', 'release-key.mjs');
const RS = join(TREE, 'scripts', 'release-sign.mjs');
const PR = join(TREE, 'scripts', 'promote-release.mjs');
const UM = join(TREE, 'scripts', 'update-manifest.mjs');
const vh = readFileSync(join(TREE, 'include', 'openclaw', 'oc_version.h'), 'latin1');
const VERSION = /^#define OC_APP_VERSION "([^"]+)"$/m.exec(vh)[1];
const DATE = /^#define OC_APP_DATE "([^"]+)"$/m.exec(vh)[1];
const NAME = `AmiCrab-${VERSION}-Workbench`;
const sha256 = (d) => createHash('sha256').update(d).digest('hex');
const keyId = (pub) => sha256(pub).slice(0, 16);
const PKCS8_PREFIX = Buffer.from('302e020100300506032b657004220420', 'hex');

let ROOT;
const run = (script, args) => spawnSync(process.execPath, [script, ...args], { encoding: 'utf8', timeout: 120000 });

// A fixture key in memory (channel 'release' or 'test'); a test key also as files.
function fixtureKey(dir, channel) {
  mkdirSync(dir, { recursive: true });
  const { privateKey, publicKey } = generateKeyPairSync('ed25519');
  const der = privateKey.export({ format: 'der', type: 'pkcs8' });
  const spki = publicKey.export({ format: 'der', type: 'spki' });
  const pub = spki.subarray(spki.length - 32);
  const seed = der.subarray(der.length - 32);
  const k = { key: privateKey, pub, seed, channel };
  if (channel === 'test') {
    k.keyFile = join(dir, 'update-test.key');
    writeFileSync(k.keyFile, JSON.stringify({ kind: 'amicrab-update-test-key', seed: seed.toString('hex') }) + '\n', { mode: 0o600 });
    k.pubFile = join(dir, 'update-test.pub');
    writeFileSync(k.pubFile, pub.toString('hex') + '\n');
  }
  return k;
}

// A stand-in for tools/release-signer with the helper's interface and exit
// codes; its "Keychain" is the file keychain.seed beside it. mode: 'ok',
// 'badsig' (answers a wrong signature), 'hang' (never answers).
function fakeSigner(dir, { seed, mode = 'ok' } = {}) {
  mkdirSync(dir, { recursive: true });
  if (seed) writeFileSync(join(dir, 'keychain.seed'), seed.toString('hex'));
  writeFileSync(join(dir, 'mode'), mode);
  const exe = join(dir, 'signer.cjs');
  writeFileSync(exe, `#!${process.execPath}
const { appendFileSync, existsSync, readFileSync, writeFileSync } = require('node:fs');
const { createPrivateKey, createPublicKey, generateKeyPairSync, sign } = require('node:crypto');
const dir = __dirname, seedFile = dir + '/keychain.seed', mode = readFileSync(dir + '/mode', 'utf8');
const argv = process.argv.slice(2);
appendFileSync(dir + '/calls.log', argv.slice(0, 1).join(' ') + '\\n');
if (mode === 'hang') setInterval(() => {}, 1000);
else {
const die = (c, m) => { process.stderr.write('fake-signer: ' + m + '\\n'); process.exit(c); };
const key = () => existsSync(seedFile) ? createPrivateKey({ key: Buffer.concat([Buffer.from('${PKCS8_PREFIX.toString('hex')}', 'hex'),
  Buffer.from(readFileSync(seedFile, 'utf8'), 'hex')]), format: 'der', type: 'pkcs8' }) : null;
const pubOf = (k) => { const d = createPublicKey(k).export({ format: 'der', type: 'spki' }); return d.subarray(d.length - 32).toString('hex'); };
if (argv[0] === 'init') {
  if (key()) die(6, 'exists');
  const { privateKey } = generateKeyPairSync('ed25519');
  const der = privateKey.export({ format: 'der', type: 'pkcs8' });
  writeFileSync(seedFile, der.subarray(der.length - 32).toString('hex'), { flag: 'wx' });
  process.stdout.write('pub ' + pubOf(privateKey) + '\\n');
} else if (argv[0] === 'public') {
  const k = key(); if (!k) die(3, 'no key');
  process.stdout.write('pub ' + pubOf(k) + '\\n');
} else if (argv[0] === 'sign') {
  const k = key(); if (!k) die(3, 'no key');
  if (pubOf(k) !== argv[2]) die(4, 'wrong key');
  const sig = sign(null, readFileSync(0), k);
  if (mode === 'badsig') sig[0] ^= 1;
  process.stdout.write('sig ' + sig.toString('hex') + '\\n');
} else die(2, 'usage');
}
`);
  chmodSync(exe, 0o755);
  const calls = () => (existsSync(join(dir, 'calls.log')) ? readFileSync(join(dir, 'calls.log'), 'utf8').trim().split('\n') : []);
  return { exe, calls, seedFile: join(dir, 'keychain.seed') };
}

// The release key block of the header without a key (the state before init).
const EMPTY_BLOCK = `/* No release key exists yet: set to 1 and fill in the 32 bytes. */
#define OC_UPDATE_RELEASE_KEY_PRESENT 0
#define OC_UPDATE_RELEASE_KEY_BYTES \\
    ${Array(16).fill('0x00').join(', ')}, \\
    ${Array(16).fill('0x00').join(', ')}
`;

// A disposable copy of oc_update_keys.h in the empty (no release key) state,
// independent of whether the real tree already trusts a key. The real
// header is only read, never written.
function freshHeader(dir) {
  mkdirSync(dir, { recursive: true });
  const h = join(dir, 'oc_update_keys.h');
  const real = readHeader(KEYS_H);
  const start = real.start + '#ifndef OC_UPDATE_TEST_BUILD\n'.length;
  writeFileSync(h, real.text.slice(0, start) + EMPTY_BLOCK + real.text.slice(real.end), 'latin1');
  assert.equal(readHeader(h).present, false, 'fixture header is in the empty state');
  return h;
}

// A disposable byte copy of the real header in whatever state it is.
function configuredHeader(dir) {
  mkdirSync(dir, { recursive: true });
  const h = join(dir, 'oc_update_keys.h');
  copyFileSync(KEYS_H, h);
  return h;
}

// A stored (-lh0-) level-2 LhA entry; enough for AmiCrab's table check.
function lhaEntry(drawer, name, data) {
  const exts = [Buffer.concat([Buffer.from([1]), Buffer.from(name, 'latin1')])];
  if (drawer) exts.push(Buffer.concat([Buffer.from([2]), Buffer.from(drawer.replace(/\//g, '\xff'), 'latin1')]));
  const chain = [];
  exts.forEach((e, i) => {
    chain.push(e);
    const next = Buffer.alloc(2);
    next.writeUInt16LE(i + 1 < exts.length ? exts[i + 1].length + 2 : 0);
    chain.push(next);
  });
  const ext = Buffer.concat(chain);
  const head = Buffer.alloc(26);
  head.writeUInt16LE(26 + ext.length, 0);
  head.write('-lh0-', 2, 'latin1');
  head.writeUInt32LE(data.length, 7);
  head.writeUInt32LE(data.length, 11);
  head.writeUInt32LE(0x5f5e1000, 15);
  head[19] = 0x20;
  head[20] = 2;
  head.writeUInt16LE(0, 21);
  head[23] = 0x41;
  head.writeUInt16LE(exts[0].length + 2, 24);
  return Buffer.concat([head, ext, data]);
}

// A staged production package (fake programs that carry what the checks look for).
function makeStage(dir, pub, { amicrab, node } = {}) {
  const stage = join(dir, NAME);
  const files = {
    AmiCrab: amicrab || Buffer.concat([Buffer.from(`\0$VER: AmiCrab ${VERSION} (${DATE})\0`, 'latin1'), pub, Buffer.from('program')]),
    OpenClawNode: node || Buffer.from(`node ${VERSION}`),
    OpenClawStart: Buffer.from(`start ${VERSION}`),
    'README.txt': Buffer.from(`AmiCrab ${VERSION} readme\n`),
    'AmiCrab.guide': Buffer.from('@database guide\n'),
    'Help/deutsch/AmiCrab.guide': Buffer.from('@database deutsch\n'),
    'Catalogs/deutsch/OpenClaw.catalog': Buffer.from('FORMCTLG'),
    LICENSE: Buffer.from('licence\n'),
    'THIRD-PARTY-NOTICES.txt': Buffer.from('notices\n'),
    Install: Buffer.from('; installer\n'),
  };
  const entries = [];
  for (const [rel, data] of Object.entries(files)) {
    mkdirSync(dirname(join(stage, rel)), { recursive: true });
    writeFileSync(join(stage, rel), data);
    const parts = rel.split('/');
    entries.push(lhaEntry([NAME, ...parts.slice(0, -1)].join('/'), parts[parts.length - 1], data));
  }
  writeSums(stage);
  const archive = join(dir, `${NAME}.lha`);
  writeFileSync(archive, Buffer.concat([...entries, Buffer.from([0])]));
  return { stage, archive };
}

function writeSums(stage) {
  const list = (d, p = '') => readdirSync(join(d, p), { withFileTypes: true }).flatMap((e) =>
    e.isDirectory() ? list(d, p ? `${p}/${e.name}` : e.name) : [p ? `${p}/${e.name}` : e.name]);
  const names = list(stage).filter((f) => f !== 'SHA256SUMS').sort();
  writeFileSync(join(stage, 'SHA256SUMS'), names.map((f) => `${sha256(readFileSync(join(stage, f)))}  ${f}\n`).join(''));
}

// A manifest signed by a fixture key, without the release tools' own
// checks (so that the refusals of bundle/promote can be tested).
function sign({ key, archive, stage, out, version = VERSION, build = '0', notes }) {
  try {
    const body = buildBody({ channel: key.channel, pub: key.pub, version, build, date: DATE, tag: `v${version}`,
      archive, stage, notes });
    writeFileSync(out, signedManifest(body, nodeSign(null, signedMessage(body), key.key).toString('hex')));
    return { status: 0, stderr: '' };
  } catch (e) {
    return { status: 1, stderr: String(e.message) };
  }
}

// A complete, valid release: trusted key, stage, archive, manifest.
function release(name) {
  const dir = join(ROOT, name);
  const k = fixtureKey(join(dir, 'kc'), 'release');
  const header = freshHeader(join(dir, 'tree'));
  trustKey(k.pub, header);
  const pkg = makeStage(join(dir, 'pkg'), k.pub);
  const manifest = join(dir, 'pkg', 'AmiCrab-Update.txt');
  const s = sign({ key: k, archive: pkg.archive, stage: pkg.stage, out: manifest });
  assert.equal(s.status, 0, s.stderr);
  return { dir, k, header, ...pkg, manifest };
}

const common = (r) => ['--header', r.header, '--checker', CHECKER];

before(() => {
  ROOT = mkdtempSync(join(tmpdir(), 'amicrab-release-test-'));
  execFileSync('make', ['-s', 'build/host/update-check'], { cwd: TREE, stdio: 'ignore' });
});
after(() => rmSync(ROOT, { recursive: true, force: true }));

const sig = (s, h, extra = []) => ['--signer', s.exe, '--header', h, ...extra];

describe('release key: one-time init from the Keychain signer', () => {
  test('the tree reports its key state', () => {
    const r = run(RK, ['check']);
    assert.equal(r.status, 0);
    assert.match(r.stdout, /^RELEASE_KEY (absent|present id=[0-9a-f]{16})/);
    const req = run(RK, ['check', '--require', '--header', freshHeader(join(ROOT, 'absent'))]);
    assert.equal(req.status, 3);
  });

  test('a configured header (copy of this tree) keeps its key and is never replaced', () => {
    const pristineReal = readFileSync(KEYS_H, 'latin1');
    const real = readHeader(KEYS_H);
    const h = configuredHeader(join(ROOT, 'configured'));
    // Empty-state fixture becomes configured with a fixture key.
    const k = fixtureKey(join(ROOT, 'configured', 'k'), 'release');
    const fixture = freshHeader(join(ROOT, 'configured', 'fixture'));
    assert.equal(trustKey(k.pub, fixture).changed, true);
    assert.ok(readHeader(fixture).pub.equals(k.pub));
    const configured = [fixture];
    if (real.present) {
      configured.push(h);
      const c = run(RK, ['check', '--require', '--header', h]);
      assert.equal(c.status, 0, c.stderr);
      assert.match(c.stdout, new RegExp(`RELEASE_KEY present id=${keyId(real.pub)}`));
      assert.equal(trustKey(real.pub, h).changed, false, 'same key again changes nothing');
    }
    const other = fixtureKey(join(ROOT, 'configured', 'o'), 'release');
    for (const file of configured) {
      const before = readFileSync(file, 'latin1');
      assert.throws(() => trustKey(other.pub, file), /never replaced/);
      assert.equal(readFileSync(file, 'latin1'), before);
    }
    assert.equal(readFileSync(KEYS_H, 'latin1'), pristineReal, 'real header untouched');
  });

  test('init creates the key once and enters exactly its public half; again changes nothing', () => {
    const s = fakeSigner(join(ROOT, 'init', 'signer'));
    const header = freshHeader(join(ROOT, 'init', 'tree'));
    const before = readFileSync(header, 'latin1');
    const r = run(RS, ['init', ...sig(s, header)]);
    assert.equal(r.status, 0, r.stderr);
    const m = /^RELEASE_KEY created id=([0-9a-f]{16}) pub=([0-9a-f]{64})$/m.exec(r.stdout);
    assert.ok(m, r.stdout);
    assert.equal(keyId(Buffer.from(m[2], 'hex')), m[1]);
    const after = readFileSync(header, 'latin1');
    assert.match(after, /^#define OC_UPDATE_RELEASE_KEY_PRESENT 1$/m);
    assert.ok(!after.includes(readFileSync(s.seedFile, 'utf8')), 'the secret never reaches the header');
    assert.ok(!r.stdout.includes(readFileSync(s.seedFile, 'utf8')) && !r.stderr.includes(readFileSync(s.seedFile, 'utf8')));
    assert.equal(after.split('#ifndef OC_UPDATE_TEST_BUILD')[0], before.split('#ifndef OC_UPDATE_TEST_BUILD')[0]);
    assert.ok(after.includes('void oc_update_trust_get(oc_update_trust *trust);'));
    const chk = run(RK, ['check', '--require', '--header', header]);
    assert.match(chk.stdout, new RegExp(`id=${m[1]} pub=${m[2]}`));
    assert.equal(run(RS, ['check', ...sig(s, header)]).status, 0);
    const seed = readFileSync(s.seedFile, 'utf8');
    const again = run(RS, ['init', ...sig(s, header)]);
    assert.equal(again.status, 0, again.stderr);
    assert.match(again.stdout, /RELEASE_KEY present .*\nheader unchanged/);
    assert.equal(readFileSync(header, 'latin1'), after);
    assert.equal(readFileSync(s.seedFile, 'utf8'), seed, 'never regenerated');
    assert.equal(s.calls().filter((c) => c === 'init').length, 1);
  });

  test('init never makes a new key for a tree that trusts one, and never replaces a trusted key', () => {
    const header = freshHeader(join(ROOT, 'noregen', 'tree'));
    const trusted = fixtureKey(join(ROOT, 'noregen', 'k'), 'release');
    trustKey(trusted.pub, header);
    const pristine = readFileSync(header, 'latin1');
    // The Keychain lost its key: refused, nothing is created.
    const empty = fakeSigner(join(ROOT, 'noregen', 'empty'));
    let r = run(RS, ['init', ...sig(empty, header)]);
    assert.equal(r.status, 3);
    assert.match(r.stderr, /never made silently/);
    assert.ok(!existsSync(empty.seedFile));
    assert.ok(!empty.calls().includes('init'));
    // Another key in the Keychain: refused.
    const other = fakeSigner(join(ROOT, 'noregen', 'other'), { seed: fixtureKey(join(ROOT, 'noregen', 'o'), 'release').seed });
    r = run(RS, ['init', ...sig(other, header)]);
    assert.equal(r.status, 4);
    assert.equal(run(RS, ['check', ...sig(other, header)]).status, 4);
    assert.equal(readFileSync(header, 'latin1'), pristine);
    // A key already in the Keychain and a fresh tree: that key is entered, not a new one.
    const kept = fakeSigner(join(ROOT, 'noregen', 'kept'), { seed: trusted.seed });
    const fresh = freshHeader(join(ROOT, 'noregen', 'fresh'));
    r = run(RS, ['init', ...sig(kept, fresh)]);
    assert.equal(r.status, 0, r.stderr);
    assert.match(r.stdout, new RegExp(`RELEASE_KEY present id=${keyId(trusted.pub)}`));
    assert.ok(!kept.calls().includes('init'));
  });

  test('init refuses a disposable test key from build/ and an all-zero key', () => {
    const buildDir = mkdtempSync(join(TREE, 'build', 'release-key-test-'));
    try {
      const t = fixtureKey(join(buildDir, 'updtest'), 'test');
      const s = fakeSigner(join(ROOT, 'disguised'), { seed: t.seed });
      const header = freshHeader(join(ROOT, 'disguised-tree'));
      const pristine = readFileSync(header, 'latin1');
      const r = run(RS, ['init', ...sig(s, header)]);
      assert.equal(r.status, 1);
      assert.match(r.stderr, /disposable test key/);
      assert.equal(readFileSync(header, 'latin1'), pristine);
      assert.throws(() => trustKey(Buffer.alloc(32), header), /all-zero/);
    } finally {
      rmSync(buildDir, { recursive: true, force: true });
    }
  });

  test('the trusted header compiles and AmiCrab trusts exactly that key', () => {
    const k = fixtureKey(join(ROOT, 'cc', 'k'), 'release');
    const inc = join(ROOT, 'cc', 'inc');
    const header = freshHeader(join(inc, 'openclaw'));
    trustKey(k.pub, header);
    const main = join(ROOT, 'cc', 'main.c');
    writeFileSync(main, `#include <stdio.h>
#include "openclaw/oc_update_keys.h"
int main(void) { oc_update_trust t; unsigned i; oc_update_trust_get(&t);
  printf("%d %s ", t.present, t.channel); for (i = 0; i < 32; i++) printf("%02x", t.key[i]);
  printf(" %d\\n", oc_update_is_test_build()); return 0; }
`);
    const exe = join(ROOT, 'cc', 'trust');
    execFileSync('cc', ['-std=c89', '-Wall', '-Werror', '-I', inc, '-I', join(TREE, 'include'), main,
      join(TREE, 'src', 'oc_update_keys.c'), '-o', exe]);
    assert.equal(execFileSync(exe, { encoding: 'utf8' }), `1 release ${k.pub.toString('hex')} 0\n`);
  });

  test('no release key file exists any more; QA test keys stay as they were', () => {
    const t = fixtureKey(join(ROOT, 'qa'), 'test');
    const out = join(ROOT, 'qa', 'oc_update_test_key.h');
    assert.equal(run(UM, ['header', '--pub', t.pubFile, '--out', out]).status, 0);
    assert.match(readFileSync(out, 'latin1'), /OC_UPDATE_TEST_KEY_BYTES/);
    const g = run(UM, ['keygen', '--channel', 'release', '--out', join(ROOT, 'qa-rel')]);
    assert.equal(g.status, 1);
    assert.match(g.stderr, /Keychain/);
    assert.ok(!existsSync(join(ROOT, 'qa-rel')));
    const relFile = join(ROOT, 'qa', 'old-release.key');
    writeFileSync(relFile, JSON.stringify({ kind: 'amicrab-update-release-key', seed: t.seed.toString('hex') }) + '\n');
    const pkg = makeStage(join(ROOT, 'qa', 'pkg'), t.pub);
    const m = run(UM, ['make', '--key', relFile, '--version', VERSION, '--build', '0', '--date', DATE, '--tag', `v${VERSION}`,
      '--archive', pkg.archive, '--stage', pkg.stage, '--out', join(ROOT, 'qa', 'm.txt')]);
    assert.equal(m.status, 1);
    assert.match(m.stderr, /never used/);
    const tm = run(UM, ['make', '--key', t.keyFile, '--version', VERSION, '--build', '1', '--date', DATE, '--tag', `v${VERSION}`,
      '--archive', pkg.archive, '--stage', pkg.stage, '--out', join(ROOT, 'qa', 't.txt')]);
    assert.equal(tm.status, 0, tm.stderr);
    assert.equal(run(UM, ['verify', '--pub', t.pubFile, '--channel', 'test', join(ROOT, 'qa', 't.txt')]).status, 0);
  });
});

describe('one command: signed release set from the staged drawer and archive', () => {
  function setup(name, signerOpts) {
    const dir = join(ROOT, name);
    const k = fixtureKey(join(dir, 'k'), 'release');
    const header = freshHeader(join(dir, 'tree'));
    trustKey(k.pub, header);
    const s = fakeSigner(join(dir, 'signer'), { seed: k.seed, ...signerOpts });
    const pkg = makeStage(join(dir, 'pkg'), k.pub);
    return { dir, k, header, s, ...pkg };
  }
  const releaseArgs = (x, out, extra = []) => ['release', '--archive', x.archive, '--stage', x.stage, '--out', out,
    ...sig(x.s, x.header, ['--checker', CHECKER]), ...extra];

  test('release signs, checks and bundles; the set promotes and AmiCrab accepts it', () => {
    const x = setup('one');
    const notes = join(x.dir, 'notes.txt');
    writeFileSync(notes, 'Release signing in the Keychain.\n');
    const out = join(x.dir, 'set');
    const r = run(RS, releaseArgs(x, out, ['--notes', notes]));
    assert.equal(r.status, 0, r.stderr);
    assert.match(r.stdout, new RegExp(`^RELEASE_SET ${VERSION.replace(/\./g, '\\.')}\\+0 key=${keyId(x.k.pub)} `));
    assert.deepEqual(readdirSync(out).sort(), [`${NAME}.lha`, 'AmiCrab-Update.txt', 'PROMOTION.txt', 'SHA256SUMS'].sort());
    assert.ok(!readdirSync(x.dir).some((n) => n.includes('.manifest-')), 'no temporary manifest left behind');
    const m = readFileSync(join(out, 'AmiCrab-Update.txt'), 'latin1');
    assert.match(m, new RegExp(`^channel release\\nkey ${keyId(x.k.pub)}\\nversion ${VERSION.replace(/\./g, '\\.')}\\nbuild 0\\ndate ${DATE.replace(/\./g, '\\.')}\\ntag v`, 'm'));
    assert.match(m, /^note Release signing in the Keychain\.$/m);
    assert.equal(sha256(readFileSync(join(out, `${NAME}.lha`))), sha256(readFileSync(x.archive)));
    assert.equal(run(PR, ['verify', '--set', out, '--header', x.header, '--checker', CHECKER]).status, 0);
    const to = join(x.dir, 'nas');
    mkdirSync(to);
    const p = run(PR, ['promote', '--set', out, '--to', to, '--header', x.header, '--checker', CHECKER]);
    assert.equal(p.status, 0, p.stderr);
    assert.match(execFileSync(CHECKER, [join(to, 'AmiCrab-Update.txt'), x.k.pub.toString('hex'), 'release',
      join(to, `${NAME}.lha`)], { encoding: 'utf8' }), /^OK /);
    assert.deepEqual(x.s.calls(), ['public', 'sign']);
    // Made once.
    const again = run(RS, releaseArgs(x, out));
    assert.equal(again.status, 1);
    assert.match(again.stderr, /never replaced/);
  });

  test('release fails closed: no trusted key, no or another Keychain key, wrong names, bad signature, no answer', () => {
    const refuse = (x, args, code, pattern) => {
      const out = join(x.dir, `set-${Math.random().toString(16).slice(2)}`);
      const r = run(RS, releaseArgs(x, out, args));
      assert.equal(r.status, code, `${r.stdout}${r.stderr}`);
      assert.match(r.stderr, pattern);
      assert.ok(!existsSync(out));
      return r;
    };
    let x = setup('closed-nokey');
    const empty = freshHeader(join(x.dir, 'empty'));
    let r = run(RS, ['release', '--archive', x.archive, '--stage', x.stage, '--out', join(x.dir, 's'),
      '--signer', x.s.exe, '--header', empty, '--checker', CHECKER]);
    assert.equal(r.status, 3);
    assert.match(r.stderr, /no release key/);
    assert.deepEqual(x.s.calls(), [], 'the signer is not even asked');
    x = setup('closed-empty');
    rmSync(x.s.seedFile);
    refuse(x, [], 3, /holds no release signing key/);
    x = setup('closed-other');
    writeFileSync(x.s.seedFile, fixtureKey(join(x.dir, 'o'), 'release').seed.toString('hex'));
    refuse(x, [], 4, /not the key the tree trusts/);
    assert.ok(!x.s.calls().includes('sign'));
    x = setup('closed-bad', { mode: 'badsig' });
    refuse(x, [], 1, /signature not valid/);
    x = setup('closed-names');
    const wrong = join(x.dir, 'AmiCrab-0.0.1-Workbench.lha');
    copyFileSync(x.archive, wrong);
    r = run(RS, ['release', '--archive', wrong, '--stage', x.stage, '--out', join(x.dir, 's'), ...sig(x.s, x.header, ['--checker', CHECKER])]);
    assert.equal(r.status, 1);
    assert.match(r.stderr, /--archive must be/);
    // A changed stage is refused by bundle after signing; no set appears.
    writeFileSync(join(x.stage, 'README.txt'), 'changed\n');
    refuse(x, [], 1, /(stage file changed|differs)/);
    // A missing helper.
    x = setup('closed-missing');
    r = run(RS, ['release', '--archive', x.archive, '--stage', x.stage, '--out', join(x.dir, 's'),
      '--signer', join(x.dir, 'nope'), '--header', x.header, '--checker', CHECKER]);
    assert.equal(r.status, 3);
    assert.match(r.stderr, /install-signer/);
  });

  test('a helper that does not answer is ended, nothing is signed', { timeout: 90000 }, () => {
    const x = setup('hang', { mode: 'hang' });
    const t0 = Date.now();
    const r = run(RS, releaseArgs(x, join(x.dir, 'set'), ['--timeout', '2']));
    assert.equal(r.status, 5);
    assert.match(r.stderr, /did not answer in time/);
    assert.ok(Date.now() - t0 < 30000);
    assert.ok(!existsSync(join(x.dir, 'set')));
    assert.equal(run(RS, ['check', ...sig(x.s, x.header, ['--timeout', '41'])]).status, 1);
  });
});

const SWIFT = process.platform === 'darwin' && existsSync('/usr/bin/swiftc');

describe('the native Keychain helper (disposable keychain file only)', { skip: !SWIFT && 'needs macOS swiftc' }, () => {
  test('install once, init once, sign a release; never prompts, never replaced, never regenerated', { timeout: 600000 }, () => {
    const dir = mkdtempSync(join(tmpdir(), 'amicrab-signer-'));
    const signer = join(dir, 'bin', 'amicrab-release-signer');
    const kcFile = join(dir, 'release.amicrab-test.keychain-db');
    const kc = ['--test-keychain', kcFile];
    const searchList = () => execFileSync('/usr/bin/security', ['list-keychains', '-d', 'user'], { encoding: 'utf8' });
    const listBefore = searchList();
    try {
      let r = run(RS, ['install-signer', '--to', signer]);
      assert.equal(r.status, 0, r.stderr);
      assert.match(r.stdout, /RELEASE_SIGNER installed/);
      r = run(RS, ['install-signer', '--to', signer]);
      assert.equal(r.status, 0, r.stderr);
      assert.match(r.stdout, /RELEASE_SIGNER unchanged/);
      const header = freshHeader(join(dir, 'tree'));
      const s = { exe: signer };
      // No key yet.
      r = run(RS, ['check', ...sig(s, header, kc)]);
      assert.equal(r.status, 3);
      r = run(RS, ['init', ...sig(s, header, kc)]);
      assert.equal(r.status, 0, r.stderr);
      const m = /^RELEASE_KEY created id=([0-9a-f]{16}) pub=([0-9a-f]{64})$/m.exec(r.stdout);
      assert.ok(m, r.stdout);
      const pub = Buffer.from(m[2], 'hex');
      assert.equal(run(RS, ['check', ...sig(s, header, kc)]).status, 0);
      // The helper itself refuses a second init and a wrong expected key.
      const h = (args, input) => spawnSync(signer, ['--test-keychain', kcFile, ...args],
        { input: input || '', encoding: 'utf8', timeout: 60000 });
      let x = h(['init']);
      assert.equal(x.status, 6);
      assert.equal(h(['public']).stdout, `pub ${m[2]}\n`);
      x = h(['sign', '--pub', '11'.repeat(32)], 'message');
      assert.equal(x.status, 4);
      assert.equal(x.stdout, '');
      x = h(['sign', '--pub', m[2]], 'x'.repeat(16385));
      assert.equal(x.status, 2);
      assert.equal(h(['--test-keychain', join(dir, 'login.keychain-db'), 'public']).status, 2);
      // Every answer is a public key or a signature, nothing else.
      x = h(['sign', '--pub', m[2]], 'message');
      assert.match(x.stdout, /^sig [0-9a-f]{128}\n$/);
      assert.equal(x.stderr, '');
      // init again: same key, header unchanged.
      const headerText = readFileSync(header, 'latin1');
      r = run(RS, ['init', ...sig(s, header, kc)]);
      assert.equal(r.status, 0, r.stderr);
      assert.match(r.stdout, /header unchanged/);
      assert.equal(readFileSync(header, 'latin1'), headerText);
      // The one command with the real helper; AmiCrab's C code accepts the set.
      const pkg = makeStage(join(dir, 'pkg'), pub);
      const out = join(dir, 'set');
      r = run(RS, ['release', '--archive', pkg.archive, '--stage', pkg.stage, '--out', out,
        ...sig(s, header, [...kc, '--checker', CHECKER])]);
      assert.equal(r.status, 0, r.stderr);
      assert.match(execFileSync(CHECKER, [join(out, 'AmiCrab-Update.txt'), m[2], 'release', join(out, `${NAME}.lha`)],
        { encoding: 'utf8' }), /^OK /);
      // An installed helper with other bytes is never replaced.
      const bytes = readFileSync(signer);
      writeFileSync(signer, Buffer.concat([bytes, Buffer.from('x')]));
      r = run(RS, ['install-signer', '--to', signer]);
      assert.equal(r.status, 1);
      assert.match(r.stderr, /never replaced/);
      writeFileSync(signer, bytes);
    } finally {
      if (existsSync(signer) && existsSync(kcFile)) spawnSync(signer, ['--test-keychain', kcFile, 'discard'], { timeout: 60000 });
      rmSync(dir, { recursive: true, force: true });
    }
    assert.equal(searchList(), listBefore, 'the user keychain search list is unchanged');
  });

  test('the helper source keeps the key inside and never waits for a person', () => {
    const src = readFileSync(join(TREE, 'tools', 'release-signer', 'main.swift'), 'utf8');
    assert.match(src, /SecKeychainSetUserInteractionAllowed\(false\)/);
    assert.match(src, /kSecUseAuthenticationUIFail/);
    assert.match(src, /alarm\(30\)/);
    assert.match(src, /let service = "amicrab-release-signing"/);
    assert.match(src, /let account = "ed25519-release"/);
    assert.ok(!/kSecAttrAccess\b|SecAccessCreate|SecTrustedApplication/.test(src), 'default (restricted) access only');
    assert.ok(!/print\([^)]*rawRepresentation\)(?![^\n]*publicKey)/.test(src.replace(/key\.publicKey\.rawRepresentation|pub/g, '')));
    assert.ok(!/ProcessInfo\.processInfo\.environment\["(?!TMPDIR)/.test(src), 'no secret from the environment');
  });
});

describe('one package, promoted unchanged', () => {
  test('bundle, verify and promote to drawer, web server and GitHub upload: identical bytes everywhere', () => {
    const r = release('ok');
    const set = join(r.dir, 'set');
    const b = run(PR, ['bundle', '--archive', r.archive, '--manifest', r.manifest, '--stage', r.stage, '--out', set, ...common(r)]);
    assert.equal(b.status, 0, b.stderr);
    assert.deepEqual(readdirSync(set).sort(), [`${NAME}.lha`, 'AmiCrab-Update.txt', 'PROMOTION.txt', 'SHA256SUMS'].sort());
    assert.equal(sha256(readFileSync(join(set, `${NAME}.lha`))), sha256(readFileSync(r.archive)));
    assert.equal(sha256(readFileSync(join(set, 'AmiCrab-Update.txt'))), sha256(readFileSync(r.manifest)));
    assert.match(readFileSync(join(set, 'PROMOTION.txt'), 'latin1'), new RegExp(`\\nkey ${keyId(r.k.pub)}\\n`));
    assert.equal(run(PR, ['verify', '--set', set, ...common(r)]).status, 0);
    const digests = [];
    for (const kind of ['nas-drawer', 'lan-http', 'github-upload']) {
      const to = join(r.dir, kind);
      mkdirSync(to);
      const p = run(PR, ['promote', '--set', set, '--to', to, ...common(r)]);
      assert.equal(p.status, 0, p.stderr);
      assert.match(p.stdout, /archive=copied manifest=copied/);
      assert.deepEqual(readdirSync(to).sort(), [`${NAME}.lha`, 'AmiCrab-Update.txt'].sort());
      digests.push(readdirSync(to).sort().map((f) => sha256(readFileSync(join(to, f)))).join());
      // AmiCrab's own C check accepts what lies at the destination.
      assert.match(execFileSync(CHECKER, [join(to, 'AmiCrab-Update.txt'), r.k.pub.toString('hex'), 'release',
        join(to, `${NAME}.lha`)], { encoding: 'utf8' }), /^OK /);
    }
    assert.equal(new Set(digests).size, 1);
    // Promoting again changes nothing.
    const again = run(PR, ['promote', '--set', set, '--to', join(r.dir, 'nas-drawer'), ...common(r)]);
    assert.equal(again.status, 0);
    assert.match(again.stdout, /archive=present manifest=present/);
    // A set is made once.
    const twice = run(PR, ['bundle', '--archive', r.archive, '--manifest', r.manifest, '--stage', r.stage, '--out', set, ...common(r)]);
    assert.equal(twice.status, 1);
    assert.match(twice.stderr, /never replaced/);
  });

  test('promotion without the imported key fails closed', () => {
    const r = release('nokey');
    const set = join(r.dir, 'set');
    assert.equal(run(PR, ['bundle', '--archive', r.archive, '--manifest', r.manifest, '--stage', r.stage, '--out', set, ...common(r)]).status, 0);
    const empty = freshHeader(join(r.dir, 'empty'));
    for (const args of [['verify', '--set', set], ['promote', '--set', set, '--to', r.dir],
      ['bundle', '--archive', r.archive, '--manifest', r.manifest, '--stage', r.stage, '--out', join(r.dir, 'set2')]]) {
      const p = run(PR, [...args, '--header', empty, '--checker', CHECKER]);
      assert.equal(p.status, 3, args[0]);
      assert.match(p.stderr, /no release key/);
    }
    // With another trusted key the set is refused too.
    const other = fixtureKey(join(r.dir, 'other'), 'release');
    const h = freshHeader(join(r.dir, 'otherkey'));
    trustKey(other.pub, h);
    const p = run(PR, ['verify', '--set', set, '--header', h, '--checker', CHECKER]);
    assert.equal(p.status, 1);
    assert.match(p.stderr, /another key/);
  });

  test('bundle refuses QA test builds, wrong builds and changed bytes', () => {
    const refuseBundle = (r, pattern, manifest = r.manifest, archive = r.archive) => {
      const p = run(PR, ['bundle', '--archive', archive, '--manifest', manifest, '--stage', r.stage,
        '--out', join(r.dir, `set-${Math.random().toString(16).slice(2)}`), ...common(r)]);
      assert.equal(p.status, 1, p.stdout);
      assert.match(p.stderr, pattern);
    };
    // An internal update test build in the stage.
    let r = release('mark');
    const qa = makeStage(join(r.dir, 'pkg-qa'), r.k.pub, { node: Buffer.from(`node ${VERSION} AmiCrab-Update-Test-Build`) });
    const mq = join(r.dir, 'pkg-qa', 'AmiCrab-Update.txt');
    assert.equal(sign({ key: r.k, archive: qa.archive, stage: qa.stage, out: mq }).status, 0);
    refuseBundle({ ...r, ...qa }, /OpenClawNode is an internal update test build/, mq, qa.archive);
    // An AmiCrab built before the import (no key embedded), signed consistently.
    r = release('nokeybin');
    const pkg = makeStage(join(r.dir, 'pkg2'), r.k.pub, { amicrab: Buffer.from(`\0$VER: AmiCrab ${VERSION} (${DATE})\0`) });
    const m2 = join(r.dir, 'pkg2', 'AmiCrab-Update.txt');
    assert.equal(sign({ key: r.k, archive: pkg.archive, stage: pkg.stage, out: m2 }).status, 0);
    refuseBundle({ ...r, ...pkg }, /does not embed release key/, m2, pkg.archive);
    // A test-channel manifest (disposable QA key).
    r = release('channel');
    const t = fixtureKey(join(r.dir, 'qa'), 'test');
    const mt = join(r.dir, 'test-manifest.txt');
    assert.equal(sign({ key: t, archive: r.archive, stage: r.stage, out: mt }).status, 0);
    refuseBundle(r, /channel test/, mt);
    // A test build number.
    const mb = join(r.dir, 'build3.txt');
    assert.equal(sign({ key: r.k, archive: r.archive, stage: r.stage, out: mb, build: '3' }).status, 0);
    refuseBundle(r, /build 3/, mb);
    // Another version than the tree's.
    const mv = join(r.dir, 'oldver.txt');
    assert.equal(sign({ key: r.k, archive: r.archive, stage: r.stage, out: mv, version: '0.9.1' }).status, 0);
    refuseBundle(r, /not this tree's/, mv);
    // A changed archive byte.
    const bad = join(r.dir, 'bad', `${NAME}.lha`);
    mkdirSync(dirname(bad));
    const a = readFileSync(r.archive);
    a[a.length - 2] ^= 1;
    writeFileSync(bad, a);
    refuseBundle(r, /archive size or SHA-256/, r.manifest, bad);
    // A manifest byte changed after signing.
    const mm = join(r.dir, 'tampered.txt');
    writeFileSync(mm, readFileSync(r.manifest, 'latin1').replace(`date ${DATE}`, `date ${DATE.replace(/^../, '01')}`), 'latin1');
    refuseBundle(r, /(date|signature)/, mm);
    // A stage file changed after it was staged.
    writeFileSync(join(r.stage, 'README.txt'), 'changed\n');
    refuseBundle(r, /stage file changed/);
  });

  test('a tampered set is refused', () => {
    const r = release('tamper');
    const set = join(r.dir, 'set');
    assert.equal(run(PR, ['bundle', '--archive', r.archive, '--manifest', r.manifest, '--stage', r.stage, '--out', set, ...common(r)]).status, 0);
    writeFileSync(join(set, 'extra.txt'), 'x');
    let p = run(PR, ['promote', '--set', set, '--to', r.dir, ...common(r)]);
    assert.equal(p.status, 1);
    rmSync(join(set, 'extra.txt'));
    const m = join(set, 'AmiCrab-Update.txt');
    writeFileSync(m, readFileSync(m, 'latin1').replace('notes 0', 'notes 0 '), 'latin1');
    p = run(PR, ['verify', '--set', set, ...common(r)]);
    assert.equal(p.status, 1);
    assert.match(p.stderr, /SHA256SUMS differs/);
  });

  test('destinations: no reuse of a version, no downgrade, unknown manifests untouched, older replaced', () => {
    const r = release('dest');
    const set = join(r.dir, 'set');
    assert.equal(run(PR, ['bundle', '--archive', r.archive, '--manifest', r.manifest, '--stage', r.stage, '--out', set, ...common(r)]).status, 0);
    const fresh = (name) => { const d = join(r.dir, name); mkdirSync(d); return d; };
    const refuse = (to, pattern) => {
      const snapshot = readdirSync(to).sort().map((f) => `${f}:${sha256(readFileSync(join(to, f)))}`).join();
      const p = run(PR, ['promote', '--set', set, '--to', to, ...common(r)]);
      assert.equal(p.status, 1, p.stdout);
      assert.match(p.stderr, pattern);
      assert.equal(readdirSync(to).sort().map((f) => `${f}:${sha256(readFileSync(join(to, f)))}`).join(), snapshot);
    };
    // Other bytes under this version's archive name.
    let to = fresh('reuse-archive');
    writeFileSync(join(to, `${NAME}.lha`), 'older bytes of the same version');
    refuse(to, /never re-used/);
    // The same version, signed again with other notes.
    to = fresh('reuse-manifest');
    const notes = join(r.dir, 'notes.txt');
    writeFileSync(notes, 'other notes\n');
    assert.equal(sign({ key: r.k, archive: r.archive, stage: r.stage, out: join(to, 'AmiCrab-Update.txt'), notes }).status, 0);
    refuse(to, /no reuse, no downgrade/);
    // A newer version already offered.
    to = fresh('newer');
    assert.equal(sign({ key: r.k, archive: r.archive, stage: r.stage, out: join(to, 'AmiCrab-Update.txt'), version: '9.0.0' }).status, 0);
    refuse(to, /no reuse, no downgrade/);
    // Something that does not verify.
    to = fresh('unknown');
    writeFileSync(join(to, 'AmiCrab-Update.txt'), 'AmiCrab-Update 1\nchannel release\n');
    refuse(to, /inspect it by hand/);
    // Missing destination.
    const p = run(PR, ['promote', '--set', set, '--to', join(r.dir, 'not-mounted'), ...common(r)]);
    assert.equal(p.status, 1);
    assert.match(p.stderr, /not an existing directory/);
    // An older release is replaced as latest; its archive stays.
    to = fresh('older');
    assert.equal(sign({ key: r.k, archive: r.archive, stage: r.stage, out: join(to, 'AmiCrab-Update.txt'), version: '0.9.1' }).status, 0);
    writeFileSync(join(to, 'AmiCrab-0.9.1-Workbench.lha'), 'old archive');
    const ok = run(PR, ['promote', '--set', set, '--to', to, ...common(r)]);
    assert.equal(ok.status, 0, ok.stderr);
    assert.match(ok.stdout, /manifest=replaced 0\.9\.1\+0/);
    assert.equal(readFileSync(join(to, 'AmiCrab-0.9.1-Workbench.lha'), 'latin1'), 'old archive');
    assert.equal(sha256(readFileSync(join(to, 'AmiCrab-Update.txt'))), sha256(readFileSync(join(set, 'AmiCrab-Update.txt'))));
  });

  test('the package stager checks the release key', () => {
    const text = readFileSync(join(TREE, 'scripts', 'stage-workbench-package.sh'), 'latin1');
    assert.match(text, /release-key\.mjs check --require/);
    assert.match(text, /release-key\.mjs binary --file "\$PACKAGE_DIR\/AmiCrab"/);
    assert.match(text, /AmiCrab-Update-Test-Build/);
  });
});
