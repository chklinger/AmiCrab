#!/usr/bin/env node
// One production package, promoted unchanged (AmiCrab online update).
// Node.js only, no packages, no network.
//
// A release is ONE signed archive and ONE signed manifest. They do not
// depend on where they are served: the manifest names no host, URL or
// drawer, and AmiCrab reads the same two files from GitHub, from a web
// server in the LAN or from a drawer (oc_update_net.h). This tool freezes
// the pair once and copies exactly those bytes to every destination.
//
//   node scripts/promote-release.mjs bundle --archive AmiCrab-<v>-Workbench.lha \
//       --manifest AmiCrab-Update.txt --stage build/package/AmiCrab-<v>-Workbench \
//       --out build/release/AmiCrab-<v>
//       Checks everything below and writes the release set: the archive and
//       the manifest byte for byte, SHA256SUMS over both and PROMOTION.txt
//       (version, key id, checksums, stage checksum). An existing set is
//       never overwritten.
//   node scripts/promote-release.mjs verify --set DIR
//       Checks a set again (also done by promote).
//   node scripts/promote-release.mjs promote --set DIR --to DEST
//       Copies the archive, then AmiCrab-Update.txt, into DEST, an existing
//       local directory: a mounted NAS drawer, a web server's document
//       directory or the upload directory of the GitHub release v<v>.
//       Nothing is uploaded or published by this tool.
//
// Every command fails closed (exit 1; exit 3 when no release key is
// imported). It refuses:
//   - a tree without the trusted release key (release-sign.mjs init);
//   - a manifest that is not channel "release", not signed by that key
//     (checked by Node's Ed25519 and by AmiCrab's own C code,
//     build/host/update-check), not version/date of oc_version.h, not build 0,
//     not tag v<version> or with another archive or drawer name;
//   - an archive whose size, SHA-256 or LhA table differs from the manifest;
//   - a stage whose files differ from the manifest or from its SHA256SUMS,
//     a program with the internal test-build mark, an AmiCrab that does not
//     embed the release key;
//   - at the destination: another archive under the same name (a version's
//     bytes are never replaced) and a manifest there that does not verify
//     or names the same or a newer version (no reuse, no downgrade).
// --header FILE (oc_update_keys.h) and --checker PROGRAM override the tree's
// own (tests).
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import {
  copyFileSync, existsSync, lstatSync, mkdirSync, readdirSync, readFileSync, renameSync, rmSync, statSync, writeFileSync,
} from 'node:fs';
import { basename, dirname, join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { checkBinary, DEFAULT_HEADER, keyId, requireKey, TEST_MARK, TREE, TrustError } from './release-key.mjs';

const MANIFEST = 'AmiCrab-Update.txt';
const SET_FILES = ['SHA256SUMS', 'PROMOTION.txt', MANIFEST];
const PROGRAMS = ['AmiCrab', 'OpenClawNode', 'OpenClawStart'];
const sha256 = (data) => createHash('sha256').update(data).digest('hex');

export function treeVersion() {
  const text = readFileSync(join(TREE, 'include', 'openclaw', 'oc_version.h'), 'latin1');
  const version = /^#define OC_APP_VERSION "([^"]+)"$/m.exec(text);
  const date = /^#define OC_APP_DATE "([^"]+)"$/m.exec(text);
  if (!version || !date) throw new TrustError('cannot read oc_version.h');
  return { version: version[1], date: date[1] };
}

// The fields of a manifest (syntax only; the signature is checked twice below).
export function parseManifest(data) {
  const text = data.toString('latin1');
  if (data.length > 8192 || !text.endsWith('\n') || text.includes('\r')) throw new TrustError('manifest malformed');
  const lines = text.slice(0, -1).split('\n');
  if (lines[0] !== 'AmiCrab-Update 1') throw new TrustError('manifest format line');
  const one = (name) => {
    const hit = lines.filter((l) => l.startsWith(name + ' '));
    if (hit.length !== 1) throw new TrustError(`manifest field ${name}`);
    return hit[0].slice(name.length + 1);
  };
  const files = lines.filter((l) => l.startsWith('file ')).map((l) => {
    const m = /^file (\S+) ([0-9]+) ([0-9a-f]{64})$/.exec(l);
    if (!m) throw new TrustError(`manifest file line: ${l}`);
    return { path: m[1], size: Number(m[2]), sha256: m[3] };
  });
  if (String(files.length) !== one('files')) throw new TrustError('manifest file count');
  return {
    channel: one('channel'), key: one('key'), version: one('version'), build: Number(one('build')),
    date: one('date'), tag: one('tag'), archive: one('archive'), archiveSize: Number(one('archive-size')),
    archiveSha256: one('archive-sha256'), drawer: one('drawer'), files,
  };
}

function compareVersion(a, b) {
  const pa = a.version.split('.').map(Number).concat(a.build);
  const pb = b.version.split('.').map(Number).concat(b.build);
  for (let i = 0; i < pa.length; i++) if (pa[i] !== pb[i]) return pa[i] < pb[i] ? -1 : 1;
  return 0;
}

function nodeVerify(manifestFile, pub) {
  try {
    execFileSync(process.execPath, [join(TREE, 'scripts', 'update-manifest.mjs'), 'verify', '--pub', pub.toString('hex'),
      '--channel', 'release', manifestFile], { stdio: ['ignore', 'pipe', 'pipe'] });
  } catch (e) {
    throw new TrustError(`manifest signature (Node): ${String(e.stderr || '').trim() || 'invalid'}`);
  }
}

function cVerify(checker, manifestFile, pub, archiveFile) {
  checker = checker || join(TREE, 'build', 'host', 'update-check');
  if (!existsSync(checker)) throw new TrustError(`${checker} missing: run make build/host/update-check`);
  let out;
  try {
    out = execFileSync(checker, [manifestFile, pub.toString('hex'), 'release', archiveFile], { stdio: ['ignore', 'pipe', 'pipe'] });
  } catch (e) {
    throw new TrustError(`AmiCrab's own check: ${String(e.stdout || '').split('\n')[0] || 'failed'}`);
  }
  if (!String(out).startsWith('OK ')) throw new TrustError(`AmiCrab's own check: ${String(out).split('\n')[0]}`);
}

// Everything about the manifest and archive pair; returns the parsed manifest.
function checkPair({ manifestFile, archiveFile, pub, checker }) {
  const { version, date } = treeVersion();
  const data = readFileSync(manifestFile);
  const m = parseManifest(data);
  const name = `AmiCrab-${version}-Workbench`;
  if (m.channel !== 'release') throw new TrustError(`manifest channel ${m.channel}: only release manifests are promoted`);
  if (m.key !== keyId(pub)) throw new TrustError(`manifest key ${m.key} is not release key ${keyId(pub)}`);
  if (m.version !== version) throw new TrustError(`manifest version ${m.version} is not this tree's ${version}`);
  if (m.build !== 0) throw new TrustError(`manifest build ${m.build}: a release is build 0 (test builds are never promoted)`);
  if (m.date !== date) throw new TrustError(`manifest date ${m.date} is not ${date}`);
  if (m.tag !== `v${version}`) throw new TrustError(`manifest tag ${m.tag} is not v${version}`);
  if (m.archive !== `${name}.lha` || basename(archiveFile) !== m.archive) throw new TrustError(`archive must be ${name}.lha`);
  if (m.drawer !== name) throw new TrustError(`manifest drawer ${m.drawer} is not ${name}`);
  nodeVerify(manifestFile, pub);
  const archive = readFileSync(archiveFile);
  if (archive.length !== m.archiveSize || sha256(archive) !== m.archiveSha256)
    throw new TrustError('archive size or SHA-256 differs from the manifest');
  cVerify(checker, manifestFile, pub, archiveFile);
  return m;
}

function listFiles(dir, prefix = '') {
  const out = [];
  for (const e of readdirSync(join(dir, prefix), { withFileTypes: true })) {
    const rel = prefix ? `${prefix}/${e.name}` : e.name;
    if (e.isSymbolicLink()) throw new TrustError(`symbolic link in the stage: ${rel}`);
    if (e.isDirectory()) out.push(...listFiles(dir, rel));
    else if (e.isFile()) out.push(rel);
  }
  return out;
}

function checkStage(stage, m, pub) {
  if (basename(resolve(stage)) !== m.drawer) throw new TrustError(`stage drawer must be named ${m.drawer}`);
  const sumsFile = join(stage, 'SHA256SUMS');
  if (!existsSync(sumsFile)) throw new TrustError('stage has no SHA256SUMS (scripts/stage-workbench-package.sh)');
  const sums = new Map();
  for (const line of readFileSync(sumsFile, 'latin1').split('\n').filter((l) => l !== '')) {
    const s = /^([0-9a-f]{64}) {2}(.+)$/.exec(line);
    if (!s) throw new TrustError(`stage SHA256SUMS line: ${line}`);
    sums.set(s[2], s[1]);
  }
  const files = listFiles(stage).filter((f) => f !== 'SHA256SUMS').sort();
  if (files.length !== sums.size || !files.every((f) => sums.has(f))) throw new TrustError('stage files differ from its SHA256SUMS');
  for (const f of files)
    if (sha256(readFileSync(join(stage, ...f.split('/')))) !== sums.get(f)) throw new TrustError(`stage file changed: ${f}`);
  for (const f of m.files) {
    if (!sums.has(f.path)) throw new TrustError(`manifest file not in the stage: ${f.path}`);
    if (sums.get(f.path) !== f.sha256 || statSync(join(stage, ...f.path.split('/'))).size !== f.size)
      throw new TrustError(`stage file differs from the manifest: ${f.path}`);
  }
  for (const p of PROGRAMS) {
    const file = join(stage, p);
    if (!existsSync(file)) throw new TrustError(`stage has no ${p}`);
    if (readFileSync(file).includes(Buffer.from(TEST_MARK, 'latin1'))) throw new TrustError(`${p} is an internal update test build`);
  }
  checkBinary(join(stage, 'AmiCrab'), pub);
  const verTag = Buffer.from(`$VER: AmiCrab ${m.version} (${m.date})`, 'latin1');
  if (!readFileSync(join(stage, 'AmiCrab')).includes(verTag)) throw new TrustError(`stage AmiCrab is not ${m.version} (${m.date})`);
  return sha256(readFileSync(sumsFile));
}

function opts(list) {
  const out = {};
  for (let i = 0; i < list.length; i++) {
    if (!list[i].startsWith('--')) throw new TrustError(`unexpected ${list[i]}`);
    const name = list[i].slice(2);
    if (i + 1 >= list.length || list[i + 1].startsWith('--')) throw new TrustError(`--${name} needs a value`);
    out[name] = list[++i];
  }
  return out;
}

function need(o, ...names) {
  for (const n of names) if (!o[n]) throw new TrustError(`--${n} missing`);
}

export function bundle(o) {
  need(o, 'archive', 'manifest', 'stage', 'out');
  const pub = requireKey(o.header);
  const m = checkPair({ manifestFile: o.manifest, archiveFile: o.archive, pub, checker: o.checker });
  const stageSums = checkStage(o.stage, m, pub);
  const out = resolve(o.out);
  if (existsSync(out)) throw new TrustError(`${out} exists; a release set is made once and never replaced`);
  const tmp = join(dirname(out), `.${basename(out)}.tmp-${process.pid}`);
  mkdirSync(tmp, { recursive: true });
  try {
    copyFileSync(o.archive, join(tmp, m.archive));
    copyFileSync(o.manifest, join(tmp, MANIFEST));
    const a = sha256(readFileSync(join(tmp, m.archive)));
    const mf = sha256(readFileSync(join(tmp, MANIFEST)));
    writeFileSync(join(tmp, 'SHA256SUMS'), `${a}  ${m.archive}\n${mf}  ${MANIFEST}\n`);
    writeFileSync(join(tmp, 'PROMOTION.txt'), [
      'AmiCrab release set 1', `version ${m.version}`, `build ${m.build}`, `date ${m.date}`, `tag ${m.tag}`,
      `key ${keyId(pub)}`, `archive ${m.archive}`, `archive-sha256 ${a}`, `manifest-sha256 ${mf}`,
      `stage-sha256sums ${stageSums}`, '',
    ].join('\n'));
    renameSync(tmp, out);
  } catch (e) {
    rmSync(tmp, { recursive: true, force: true });
    throw e;
  }
  verifySet({ ...o, set: out });
  return { out, m };
}

export function verifySet(o) {
  need(o, 'set');
  const pub = requireKey(o.header);
  const dir = resolve(o.set);
  const names = readdirSync(dir).sort();
  const archive = names.find((n) => n.endsWith('.lha'));
  const expected = [...SET_FILES, archive].sort();
  if (!archive || names.length !== expected.length || !names.every((n, i) => n === expected[i]))
    throw new TrustError(`a release set holds exactly ${SET_FILES.join(', ')} and one .lha`);
  for (const n of names) if (!lstatSync(join(dir, n)).isFile()) throw new TrustError(`${n} is not a regular file`);
  const sums = readFileSync(join(dir, 'SHA256SUMS'), 'latin1');
  const want = `${sha256(readFileSync(join(dir, archive)))}  ${archive}\n${sha256(readFileSync(join(dir, MANIFEST)))}  ${MANIFEST}\n`;
  if (sums !== want) throw new TrustError('release set SHA256SUMS differs');
  const record = readFileSync(join(dir, 'PROMOTION.txt'), 'latin1');
  if (!record.includes(`\nkey ${keyId(pub)}\n`)) throw new TrustError('release set was made for another key');
  const m = checkPair({ manifestFile: join(dir, MANIFEST), archiveFile: join(dir, archive), pub, checker: o.checker });
  return { dir, archive, m, pub };
}

function placeAtomically(src, dest) {
  const tmp = join(dirname(dest), `.${basename(dest)}.tmp-${process.pid}`);
  copyFileSync(src, tmp);
  if (sha256(readFileSync(tmp)) !== sha256(readFileSync(src))) {
    rmSync(tmp, { force: true });
    throw new TrustError(`copy of ${basename(src)} differs`);
  }
  renameSync(tmp, dest);
}

export function promote(o) {
  need(o, 'set', 'to');
  const { dir, archive, m, pub } = verifySet(o);
  const to = resolve(o.to);
  if (!existsSync(to) || !statSync(to).isDirectory()) throw new TrustError(`${to} is not an existing directory (mount the drawer first)`);
  const srcArchive = join(dir, archive);
  const srcManifest = join(dir, MANIFEST);
  const dstArchive = join(to, archive);
  const dstManifest = join(to, MANIFEST);
  const same = (a, b) => sha256(readFileSync(a)) === sha256(readFileSync(b));
  let archiveAction = 'copied';
  if (existsSync(dstArchive)) {
    if (!same(srcArchive, dstArchive)) throw new TrustError(`${dstArchive} exists with other bytes; a version is never re-used`);
    archiveAction = 'present';
  }
  let manifestAction = 'copied';
  if (existsSync(dstManifest)) {
    if (same(srcManifest, dstManifest)) manifestAction = 'present';
    else {
      let there;
      try {
        there = parseManifest(readFileSync(dstManifest));
        if (there.channel !== 'release' || there.key !== keyId(pub)) throw new TrustError('not this key');
        nodeVerify(dstManifest, pub);
      } catch {
        throw new TrustError(`${dstManifest} does not verify with release key ${keyId(pub)}; inspect it by hand, nothing was changed`);
      }
      if (compareVersion(there, m) >= 0)
        throw new TrustError(`${dstManifest} already offers ${there.version}+${there.build}; no reuse, no downgrade`);
      manifestAction = `replaced ${there.version}+${there.build}`;
    }
  }
  // The archive first: a manifest never points at a missing archive.
  if (archiveAction === 'copied') placeAtomically(srcArchive, dstArchive);
  if (manifestAction !== 'present') placeAtomically(srcManifest, dstManifest);
  if (!same(srcArchive, dstArchive) || !same(srcManifest, dstManifest)) throw new TrustError('destination read-back differs');
  return { to, archiveAction, manifestAction, m };
}

function main(argv) {
  const [command, ...rest] = argv;
  const o = opts(rest);
  o.header = o.header ? resolve(o.header) : DEFAULT_HEADER;
  o.checker = o.checker ? resolve(o.checker) : join(TREE, 'build', 'host', 'update-check');
  switch (command) {
    case 'bundle': {
      const r = bundle(o);
      process.stdout.write(`RELEASE_SET ${r.m.version}+${r.m.build} ${r.out}\n`);
      break;
    }
    case 'verify': {
      const r = verifySet(o);
      process.stdout.write(`RELEASE_SET verified ${r.m.version}+${r.m.build} key=${keyId(r.pub)}\n`);
      break;
    }
    case 'promote': {
      const r = promote(o);
      process.stdout.write(`PROMOTED ${r.m.version}+${r.m.build} to=${r.to} archive=${r.archiveAction} manifest=${r.manifestAction}\n`);
      break;
    }
    default: throw new TrustError('bundle | verify | promote');
  }
  return 0;
}

if (process.argv[1] && import.meta.url === pathToFileURL(resolve(process.argv[1])).href) {
  try {
    process.exitCode = main(process.argv.slice(2));
  } catch (e) {
    if (!(e instanceof TrustError)) throw e;
    process.stderr.write(`promote-release: ${e.message}\n`);
    process.exitCode = e.message.startsWith('no release key') ? 3 : 1;
  }
}
