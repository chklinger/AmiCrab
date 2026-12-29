#!/usr/bin/env node
// The one release trust key of AmiCrab: the PUBLIC half that the programs
// embed (include/openclaw/oc_update_keys.h). Node.js only, no packages. It
// never creates, reads or asks for a private key; that lives only in the
// Keychain of the build machine (scripts/release-sign.mjs, docs/RELEASE.md).
//
//   node scripts/release-key.mjs check [--require] [--header FILE]
//       Prints "RELEASE_KEY present id=<id> pub=<hex>" or
//       "RELEASE_KEY absent". --require: exit 3 when absent (signing and
//       promotion fail closed with it).
//   node scripts/release-key.mjs binary --file PROGRAM [--header FILE]
//       Exit 0 when PROGRAM embeds the trusted release key and carries no
//       test-build mark (the AmiCrab of a production package).
//
// trustKey() enters a public key into the header; only
// `scripts/release-sign.mjs init` calls it, with the public key the
// Keychain signer reports. It refuses an all-zero key, a disposable test
// key found under build/ and a header that already trusts a different key
// (a key is never replaced silently); the same key again changes nothing.
import { createHash } from 'node:crypto';
import { readdirSync, readFileSync, renameSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

export const TREE = resolve(dirname(fileURLToPath(import.meta.url)), '..');
export const DEFAULT_HEADER = join(TREE, 'include', 'openclaw', 'oc_update_keys.h');
export const TEST_MARK = 'AmiCrab-Update-Test-Build';
const BLOCK_START = '#ifndef OC_UPDATE_TEST_BUILD\n';

export class TrustError extends Error {}

const sha256 = (data) => createHash('sha256').update(data).digest('hex');
export const keyId = (pub) => sha256(pub).slice(0, 16);

// Reads the release block of the header: { present, pub (Buffer|null), text }.
export function readHeader(file = DEFAULT_HEADER) {
  let text;
  try { text = readFileSync(file, 'latin1'); } catch { throw new TrustError(`cannot read ${file}`); }
  const start = text.indexOf(BLOCK_START);
  if (start < 0) throw new TrustError(`${file}: no release key block`);
  const end = text.indexOf('#endif\n', start);
  const block = text.slice(start + BLOCK_START.length, end);
  const present = /^#define OC_UPDATE_RELEASE_KEY_PRESENT ([01])$/m.exec(block);
  const bytes = /^#define OC_UPDATE_RELEASE_KEY_BYTES \\\n([\s\S]*)$/m.exec(block);
  if (!present || !bytes) throw new TrustError(`${file}: release key block malformed`);
  const values = bytes[1].replace(/\\\n/g, ' ').split(',').map((v) => v.trim()).filter((v) => v !== '');
  if (values.length !== 32 || !values.every((v) => /^0x[0-9a-f]{2}$/.test(v)))
    throw new TrustError(`${file}: OC_UPDATE_RELEASE_KEY_BYTES must be 32 values 0x..`);
  const pub = Buffer.from(values.map((v) => parseInt(v, 16)));
  const zero = pub.every((b) => b === 0);
  if (present[1] === '1' && zero) throw new TrustError(`${file}: key present but all zero`);
  if (present[1] === '0' && !zero) throw new TrustError(`${file}: key bytes set but not marked present`);
  return { present: present[1] === '1', pub: present[1] === '1' ? pub : null, text, start, end };
}

function renderBlock(pub) {
  const bytes = [...pub].map((b) => `0x${b.toString(16).padStart(2, '0')}`);
  return `/* The release key, id ${keyId(pub)} (scripts/release-sign.mjs init; private half in the Keychain). */
#define OC_UPDATE_RELEASE_KEY_PRESENT 1
#define OC_UPDATE_RELEASE_KEY_BYTES \\
    ${bytes.slice(0, 16).join(', ')}, \\
    ${bytes.slice(16).join(', ')}
`;
}

// Bounded search for disposable test public keys under build/.
function testKeysUnder(dir, depth = 0, found = []) {
  if (depth > 4 || found.length > 64) return found;
  let entries;
  try { entries = readdirSync(dir, { withFileTypes: true }); } catch { return found; }
  for (const e of entries) {
    const p = join(dir, e.name);
    if (e.isDirectory() && !e.isSymbolicLink()) testKeysUnder(p, depth + 1, found);
    else if (e.isFile() && e.name === 'update-test.pub') found.push(p);
  }
  return found;
}

// Enters pub (32 bytes) into the header; { changed, id }. Throws TrustError.
export function trustKey(pub, header = DEFAULT_HEADER, tree = TREE) {
  if (!Buffer.isBuffer(pub) || pub.length !== 32) throw new TrustError('a public key is 32 bytes');
  if (pub.every((b) => b === 0)) throw new TrustError('all-zero key');
  for (const testPub of testKeysUnder(join(tree, 'build'))) {
    let t = '';
    try { t = readFileSync(testPub, 'latin1').trim(); } catch { /* unreadable: not a match */ }
    if (t === pub.toString('hex')) throw new TrustError(`this is a disposable test key (${testPub})`);
  }
  const current = readHeader(header);
  if (current.present) {
    if (current.pub.equals(pub)) return { changed: false, id: keyId(pub) };
    throw new TrustError(`${header} already trusts release key ${keyId(current.pub)}; a release key is never replaced by this tool`);
  }
  const text = current.text.slice(0, current.start + BLOCK_START.length) + renderBlock(pub) + current.text.slice(current.end);
  const tmp = `${header}.import-${process.pid}`;
  writeFileSync(tmp, text, { encoding: 'latin1', flag: 'wx' });
  renameSync(tmp, header);
  const back = readHeader(header);
  if (!back.present || !back.pub.equals(pub)) throw new TrustError('header read-back differs');
  return { changed: true, id: keyId(pub) };
}

// The trusted key or a TrustError (fail closed).
export function requireKey(header = DEFAULT_HEADER) {
  const h = readHeader(header);
  if (!h.present)
    throw new TrustError('no release key in ' + header + ': run the one-time ' +
      'node scripts/release-sign.mjs init (docs/RELEASE.md)');
  return h.pub;
}

export function checkBinary(file, pub) {
  const data = readFileSync(file);
  if (data.includes(Buffer.from(TEST_MARK, 'latin1'))) throw new TrustError(`${file} is an internal update test build`);
  if (!data.includes(pub)) throw new TrustError(`${file} does not embed release key ${keyId(pub)} (built before release-sign.mjs init?)`);
}

function args(list) {
  const out = {};
  for (let i = 0; i < list.length; i++) {
    if (!list[i].startsWith('--')) throw new TrustError(`unexpected ${list[i]}`);
    const name = list[i].slice(2);
    if (i + 1 >= list.length || list[i + 1].startsWith('--')) out[name] = true;
    else out[name] = list[++i];
  }
  return out;
}

function main(argv) {
  const [command, ...rest] = argv;
  const opts = args(rest);
  const header = opts.header && opts.header !== true ? resolve(opts.header) : DEFAULT_HEADER;
  switch (command) {
    case 'check': {
      const h = readHeader(header);
      if (!h.present) {
        process.stdout.write('RELEASE_KEY absent\n');
        return opts.require ? 3 : 0;
      }
      process.stdout.write(`RELEASE_KEY present id=${keyId(h.pub)} pub=${h.pub.toString('hex')}\n`);
      return 0;
    }
    case 'binary': {
      if (!opts.file || opts.file === true) throw new TrustError('--file PROGRAM');
      checkBinary(opts.file, requireKey(header));
      process.stdout.write(`RELEASE_BINARY ok ${opts.file}\n`);
      return 0;
    }
    default:
      throw new TrustError('check | binary');
  }
}

if (process.argv[1] && import.meta.url === pathToFileURL(resolve(process.argv[1])).href) {
  try {
    process.exitCode = main(process.argv.slice(2));
  } catch (e) {
    if (!(e instanceof TrustError)) throw e;
    process.stderr.write(`release-key: ${e.message}\n`);
    process.exitCode = e.message.startsWith('no release key') ? 3 : 1;
  }
}
