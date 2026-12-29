#!/usr/bin/env node
// AmiCrab release signing with the one Ed25519 release key in the login
// Keychain of the build machine. Node.js only, no packages, no network.
//
// The private key lives only in the Keychain and is used only by the small
// native helper tools/release-signer/main.swift (CryptoKit + Security). This
// script never sees it: it passes the public key and the bytes to sign, and
// receives the public key and the signature (docs/RELEASE.md).
//
//   node scripts/release-sign.mjs install-signer [--to PATH]
//       Builds the helper once (swiftc) and installs it at PATH (default:
//       ~/Library/Application Support/AmiCrab/amicrab-release-signer). The
//       Keychain lets only that exact program read the key without asking,
//       so it is installed once and not rebuilt for every use: an existing
//       helper with other bytes is refused, never replaced.
//   node scripts/release-sign.mjs init
//       Once: the helper creates the key in the Keychain and its public half
//       is entered into include/openclaw/oc_update_keys.h. Refused: a header
//       that trusts another key, a header that trusts a key while the
//       Keychain holds none (a key is never made again silently). Running it
//       again with the same key changes nothing.
//   node scripts/release-sign.mjs check
//       The Keychain key is the key the tree trusts (exit 0).
//   node scripts/release-sign.mjs release --archive AmiCrab-<v>-Workbench.lha
//       --stage build/package/AmiCrab-<v>-Workbench [--notes FILE] [--out DIR]
//       The one command for a release: builds the manifest for the version
//       and date of oc_version.h (build 0, tag v<v>), has the helper sign
//       it, checks the signature, and writes the release set
//       (promote-release.mjs bundle: all of its checks, Node's and AmiCrab's
//       own C verification) to DIR (default build/release/AmiCrab-<v>).
//       Then: node scripts/promote-release.mjs promote --set DIR --to DEST.
//
// Options for every command: --signer PATH (the helper), --header FILE
// (oc_update_keys.h), --checker PROGRAM (build/host/update-check),
// --timeout SECONDS (each helper run, 1..40, default 40); tests only:
// --test-keychain PATH (a disposable keychain file, see the helper).
//
// Exit codes: 0 ok, 1 refused/error, 3 no key (tree or Keychain), 4 the
// Keychain key is not the trusted key, 5 the Keychain refused without a
// dialog (locked, or not the installed helper).
import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import {
  chmodSync, copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, renameSync, rmSync, statSync, writeFileSync,
} from 'node:fs';
import { homedir } from 'node:os';
import { basename, dirname, join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { bundle, treeVersion } from './promote-release.mjs';
import { DEFAULT_HEADER, keyId, readHeader, requireKey, TREE, TrustError, trustKey } from './release-key.mjs';
import { buildBody, ManifestError, signedManifest, signedMessage, verifyManifestData } from './update-manifest.mjs';

export const DEFAULT_SIGNER = join(homedir(), 'Library', 'Application Support', 'AmiCrab', 'amicrab-release-signer');
const SIGNER_SOURCE = join(TREE, 'tools', 'release-signer', 'main.swift');
const SIGNER_TIMEOUT_MS = 40000; // the helper's own watchdog ends it after 30 s
const sha256 = (d) => createHash('sha256').update(d).digest('hex');

export class SignError extends TrustError {
  constructor(message, code = 1) { super(message); this.code = code; }
}

function signerPath(o) {
  const p = resolve(o.signer || DEFAULT_SIGNER);
  let st;
  try { st = statSync(p); } catch {
    throw new SignError(`no signing helper at ${p}: run node scripts/release-sign.mjs install-signer`, 3);
  }
  if (!st.isFile()) throw new SignError(`${p} is not a file`);
  if (st.mode & 0o022) throw new SignError(`${p} is writable by others; it is not used`);
  if (typeof process.getuid === 'function' && st.uid !== process.getuid() && st.uid !== 0)
    throw new SignError(`${p} belongs to another user; it is not used`);
  return p;
}

// One bounded run of the helper. Never interactive: stdin is the message
// or nothing, a fixed small environment, a hard timeout.
function runSigner(o, args, input) {
  const exe = signerPath(o);
  const full = o['test-keychain'] ? ['--test-keychain', resolve(o['test-keychain']), ...args] : args;
  const env = { PATH: '/usr/bin:/bin', HOME: homedir(), LANG: 'C' };
  if (o['test-keychain'] && process.env.TMPDIR) env.TMPDIR = process.env.TMPDIR;
  const seconds = o.timeout === undefined ? SIGNER_TIMEOUT_MS / 1000 : Number(o.timeout);
  if (!Number.isInteger(seconds) || seconds < 1 || seconds > SIGNER_TIMEOUT_MS / 1000) throw new SignError('--timeout 1..40 (seconds)');
  const r = spawnSync(exe, full, {
    input: input || Buffer.alloc(0), env, timeout: seconds * 1000, killSignal: 'SIGKILL',
    maxBuffer: 64 * 1024, stdio: ['pipe', 'pipe', 'pipe'],
  });
  if (r.error && r.error.code === 'ETIMEDOUT') throw new SignError('the signing helper did not answer in time; nothing was signed', 5);
  if (r.error) throw new SignError(`signing helper: ${r.error.message}`);
  const err = String(r.stderr || '').trim().split('\n')[0];
  if (r.signal) throw new SignError(`the signing helper ended by ${r.signal}; nothing was signed`, 5);
  if (r.status !== 0) {
    const code = [3, 4, 5].includes(r.status) ? r.status : 1;
    const e = new SignError(err || `signing helper exit ${r.status}`, code);
    e.helperStatus = r.status;
    throw e;
  }
  return String(r.stdout);
}

function parsePub(out) {
  const m = /^pub ([0-9a-f]{64})\n$/.exec(out);
  if (!m) throw new SignError('unexpected answer from the signing helper');
  return Buffer.from(m[1], 'hex');
}

// The Keychain's public key, or null when the Keychain holds none.
export function keychainPub(o) {
  try {
    return parsePub(runSigner(o, ['public']));
  } catch (e) {
    if (e instanceof SignError && e.helperStatus === 3) return null;
    throw e;
  }
}

function signMessage(o, pub, message) {
  const out = runSigner(o, ['sign', '--pub', pub.toString('hex')], message);
  const m = /^sig ([0-9a-f]{128})\n$/.exec(out);
  if (!m) throw new SignError('unexpected answer from the signing helper');
  return m[1];
}

export function installSigner(o) {
  const to = resolve(o.to || DEFAULT_SIGNER);
  const work = mkdtempSync(join(TREE, 'build', '.release-signer-'));
  try {
    const built = join(work, 'amicrab-release-signer');
    const r = spawnSync('/usr/bin/swiftc', ['-O', '-suppress-warnings', '-o', built, SIGNER_SOURCE],
      { stdio: ['ignore', 'pipe', 'pipe'], timeout: 600000, killSignal: 'SIGKILL' });
    if (r.status !== 0) throw new SignError(`swiftc failed: ${String(r.stderr || r.error || '').trim().split('\n')[0]}`);
    if (existsSync(to)) {
      if (sha256(readFileSync(to)) === sha256(readFileSync(built))) return { to, action: 'unchanged' };
      throw new SignError(`${to} exists with other bytes; it is never replaced (the Keychain trusts the installed ` +
        'helper; a new one would have to be granted access to the key by hand in Keychain Access)');
    }
    mkdirSync(dirname(to), { recursive: true, mode: 0o700 });
    const tmp = join(dirname(to), `.${basename(to)}.tmp-${process.pid}`);
    copyFileSync(built, tmp);
    chmodSync(tmp, 0o755);
    renameSync(tmp, to);
    return { to, action: 'installed' };
  } finally {
    rmSync(work, { recursive: true, force: true });
  }
}

export function init(o) {
  const header = o.header || DEFAULT_HEADER;
  const h = readHeader(header);
  let pub = keychainPub(o);
  let created = false;
  if (h.present) {
    if (!pub) throw new SignError(`the tree trusts release key ${keyId(h.pub)} but the Keychain holds no key; ` +
      'a new key is never made silently (every installed AmiCrab trusts the old one)', 3);
    if (!pub.equals(h.pub)) throw new SignError(`the Keychain key ${keyId(pub)} is not the key the tree trusts (${keyId(h.pub)})`, 4);
    return { id: keyId(pub), pub, created, changed: false };
  }
  if (!pub) {
    pub = parsePub(runSigner(o, ['init']));
    created = true;
  }
  const again = keychainPub(o);
  if (!again || !again.equals(pub)) throw new SignError('the Keychain key does not read back');
  const r = trustKey(pub, header);
  return { id: r.id, pub, created, changed: r.changed };
}

export function check(o) {
  const trusted = requireKey(o.header || DEFAULT_HEADER);
  const pub = keychainPub(o);
  if (!pub) throw new SignError('the Keychain holds no release signing key', 3);
  if (!pub.equals(trusted)) throw new SignError(`the Keychain key ${keyId(pub)} is not the key the tree trusts (${keyId(trusted)})`, 4);
  return { id: keyId(pub) };
}

function ensureChecker(o) {
  if (o.checker) return resolve(o.checker);
  const r = spawnSync('make', ['-s', 'build/host/update-check'], { cwd: TREE, stdio: ['ignore', 'pipe', 'pipe'], timeout: 600000 });
  if (r.status !== 0) throw new SignError(`make build/host/update-check failed: ${String(r.stderr || '').trim().split('\n')[0]}`);
  return join(TREE, 'build', 'host', 'update-check');
}

export function release(o) {
  for (const n of ['archive', 'stage']) if (!o[n]) throw new SignError(`--${n} missing`);
  const header = o.header || DEFAULT_HEADER;
  const pub = requireKey(header);
  const { version, date } = treeVersion();
  const name = `AmiCrab-${version}-Workbench`;
  if (basename(o.archive) !== `${name}.lha`) throw new SignError(`--archive must be ${name}.lha (oc_version.h)`);
  if (basename(resolve(o.stage)) !== name) throw new SignError(`--stage must be the drawer ${name}`);
  const out = resolve(o.out || join(TREE, 'build', 'release', `AmiCrab-${version}`));
  if (existsSync(out)) throw new SignError(`${out} exists; a release set is made once and never replaced`);
  const checker = ensureChecker(o);
  const kc = keychainPub(o);
  if (!kc) throw new SignError('the Keychain holds no release signing key (node scripts/release-sign.mjs init)', 3);
  if (!kc.equals(pub)) throw new SignError(`the Keychain key ${keyId(kc)} is not the key the tree trusts (${keyId(pub)}); nothing was signed`, 4);
  const body = buildBody({ channel: 'release', pub, version, build: '0', date, tag: `v${version}`,
    archive: o.archive, stage: o.stage, notes: o.notes });
  const manifest = signedManifest(body, signMessage(o, pub, signedMessage(body)));
  verifyManifestData(manifest, pub, 'release');
  mkdirSync(dirname(out), { recursive: true });
  const work = mkdtempSync(join(dirname(out), `.${basename(out)}.manifest-`));
  try {
    const file = join(work, 'AmiCrab-Update.txt');
    writeFileSync(file, manifest, { flag: 'wx' });
    const r = bundle({ archive: o.archive, manifest: file, stage: o.stage, out, header, checker });
    return { out: r.out, version, id: keyId(pub) };
  } finally {
    rmSync(work, { recursive: true, force: true });
  }
}

function opts(list) {
  const out = {};
  for (let i = 0; i < list.length; i++) {
    if (!list[i].startsWith('--')) throw new SignError(`unexpected ${list[i]}`);
    const name = list[i].slice(2);
    if (i + 1 >= list.length || list[i + 1].startsWith('--')) throw new SignError(`--${name} needs a value`);
    out[name] = list[++i];
  }
  return out;
}

function main(argv) {
  const [command, ...rest] = argv;
  const o = opts(rest);
  if (o.header) o.header = resolve(o.header);
  switch (command) {
    case 'install-signer': {
      const r = installSigner(o);
      process.stdout.write(`RELEASE_SIGNER ${r.action} ${r.to}\n`);
      break;
    }
    case 'init': {
      const r = init(o);
      process.stdout.write(`RELEASE_KEY ${r.created ? 'created' : 'present'} id=${r.id} pub=${r.pub.toString('hex')}\n`);
      process.stdout.write(r.changed
        ? `imported into ${o.header || DEFAULT_HEADER}\nnext: commit it on its own, then rebuild (make amiga)\n`
        : 'header unchanged\n');
      break;
    }
    case 'check': {
      const r = check(o);
      process.stdout.write(`RELEASE_SIGNER ok id=${r.id}\n`);
      break;
    }
    case 'release': {
      const r = release(o);
      process.stdout.write(`RELEASE_SET ${r.version}+0 key=${r.id} ${r.out}\n` +
        `next: node scripts/promote-release.mjs promote --set ${r.out} --to <destination>\n`);
      break;
    }
    default: throw new SignError('install-signer | init | check | release');
  }
  return 0;
}

if (process.argv[1] && import.meta.url === pathToFileURL(resolve(process.argv[1])).href) {
  try {
    process.exitCode = main(process.argv.slice(2));
  } catch (e) {
    if (!(e instanceof TrustError) && !(e instanceof ManifestError)) throw e;
    process.stderr.write(`release-sign: ${e.message}\n`);
    process.exitCode = e.code || (e.message.startsWith('no release key') ? 3 : 1);
  }
}
