#!/usr/bin/env node
// Derives the native AmigaOS build (Makefile.amake for Alexis Wilke's amake
// V1.0, its steps amake/*.amk and vlink input lists amake/*.lnk) from the GNU
// Makefile.
//
//   node scripts/gen-amake.mjs            rewrite Makefile.amake + amake/*
//   node scripts/gen-amake.mjs --check    fail if they differ from the Makefile
//   node scripts/gen-amake.mjs --build [--vendor DIR]
//                                         cross-build AmiCrab, OpenClawNode and
//                                         OpenClawStart with the Makefile and
//                                         with the amake rules (host vbcc), and
//                                         require byte-identical executables
//
// The Makefile stays the single source of truth: sources, their order, the
// compiler flags, the include order, client-id defines and link libraries are
// read from the dry-run recipes of its build/amiga/* targets. The generated
// files need nothing from the host on the Amiga.
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

const ROOT = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const OUT_FILE = 'Makefile.amake';
const LIST_DIR = 'amake';
const BUILD = 'build/native';
const SHARED = `${BUILD}/obj`;

// Programs built natively: Makefile target -> short tag used for drawers/targets.
const PROGRAMS = [
    { target: 'build/amiga/AmiCrab', name: 'AmiCrab', tag: 'app' },
    { target: 'build/amiga/OpenClawNode', name: 'OpenClawNode', tag: 'node' },
    { target: 'build/amiga/OpenClawStart', name: 'OpenClawStart', tag: 'start' },
];

// Makefile path variables replaced by sentinels, then by amake macros whose
// defaults name the AmigaOS locations. The order of -I options is kept as is.
const PATH_MACROS = [
    { makeVar: 'AMISSL_INC', sentinel: '@SSLINC@', macro: 'SSLINC', def: '/OpenClawSDK/AmiSSL', what: 'AmiSSL SDK include drawer' },
    { makeVar: 'VBCC_TARGET_INC', sentinel: '@VINC@', macro: 'VINC', def: 'vincludeos3:', what: 'vbcc m68k-amigaos target includes' },
    { makeVar: 'NDK_NET_INC', sentinel: '@NETINC@', macro: 'NETINC', def: '/OpenClawSDK/Net', what: 'SANA-II/Roadshow netinclude' },
    { makeVar: 'NDK_INC', sentinel: '@NDKINC@', macro: 'NDKINC', def: '/OpenClawSDK/NDK', what: 'NDK 3.2 Include_H' },
];
const VBCC_SENTINEL = '@VBCC@';

// vc's own aos68k link step (vbcc 0.9h patch 2 config "aos68k", -ldnodb because
// no -g is used), spelled out so that the object list can go through vlink's
// -F file instead of an AmigaDOS command line of more than 1000 characters.
const LINK_HEAD = '-bamigahunk -x -Bstatic -Cvbcc -nostdlib -mrel';
const LINK_TAIL = '-s -Rshort';

// AmigaDOS limits that the generated file must respect.
const MAX_NAME = 30; // FFS file name length
const MAX_CMD = 255; // conservative Shell command line length

function sh(cmd, args, opts = {}) {
    return execFileSync(cmd, args, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'], ...opts });
}

function fail(msg) {
    console.error(`gen-amake: ${msg}`);
    process.exit(1);
}

function trackedFiles() {
    // An unpacked source release (AmiCrab-<version>-src) carries SHA256SUMS
    // and may sit inside an unrelated Git checkout or none at all: use its
    // own file list, never an outer index or local build output.
    if (fs.existsSync(path.join(ROOT, 'SHA256SUMS'))) {
        const manifest = fs.readFileSync(path.join(ROOT, 'SHA256SUMS'), 'utf8');
        const base = fs.realpathSync(ROOT);
        return manifest.trimEnd().split(/\r?\n/).map((line) => {
            const file = /^[0-9a-f]{64}  (.+)$/.exec(line)?.[1];
            if (!file || path.isAbsolute(file) || file.split('/').includes('..') ||
                fs.realpathSync(path.join(base, file)) !== path.join(base, file)) {
                fail('invalid source manifest path');
            }
            return file;
        });
    }
    return sh('git', ['ls-files', '-z'], { cwd: ROOT }).split('\0').filter(Boolean);
}

function sentinelArgs() {
    return [`VBCC_ROOT=${VBCC_SENTINEL}`, ...PATH_MACROS.map((m) => `${m.makeVar}=${m.sentinel}`)];
}

// Values of Makefile variables (no prerequisites involved, so missing vendor
// files do not matter here).
function makeVars(names) {
    const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'gen-amake-vars-'));
    const mk = path.join(tmp, 'print.mk');
    fs.writeFileSync(mk, "print-%:\n\t@printf '%s=%s\\n' '$*' '$($*)'\n");
    try {
        const out = sh('make', ['-s', '-f', 'Makefile', '-f', mk, ...sentinelArgs(), ...names.map((n) => `print-${n}`)], { cwd: ROOT });
        const vars = {};
        for (const line of out.split('\n')) {
            const eq = line.indexOf('=');
            if (eq > 0) vars[line.slice(0, eq)] = line.slice(eq + 1).trim().split(/\s+/).filter(Boolean);
        }
        return vars;
    } finally {
        fs.rmSync(tmp, { recursive: true, force: true });
    }
}

// The exact recipes make would run, from a scratch copy of the tracked tree.
// Prerequisites that are absent in this tree (vendor/monocypher on main) get
// empty placeholders in the scratch copy only.
function dryRunRecipes() {
    const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'gen-amake-dry-'));
    try {
        for (const f of trackedFiles()) {
            const dst = path.join(tmp, f);
            fs.mkdirSync(path.dirname(dst), { recursive: true });
            fs.copyFileSync(path.join(ROOT, f), dst);
        }
        for (let i = 0; i < 200; i++) {
            try {
                return sh('make', ['-n', '-B', ...sentinelArgs(), ...PROGRAMS.map((p) => p.target)], { cwd: tmp });
            } catch (e) {
                const m = /No rule to make target [`'"]([^'"`]+)['"]/.exec(String(e.stderr));
                if (!m || m[1].startsWith('/')) fail(`make -n failed:\n${e.stderr}`);
                fs.mkdirSync(path.join(tmp, path.dirname(m[1])), { recursive: true });
                fs.writeFileSync(path.join(tmp, m[1]), '');
            }
        }
        fail('too many missing prerequisites');
    } finally {
        fs.rmSync(tmp, { recursive: true, force: true });
    }
}

function parseVcLine(line) {
    const tok = line.trim().split(/\s+/);
    const vc = tok.indexOf(`${VBCC_SENTINEL}/bin/vc`);
    if (vc < 0) return null;
    const r = { flags: [], inputs: [], libs: [], out: null, compileOnly: false };
    const args = tok.slice(vc + 1);
    for (let i = 0; i < args.length; i++) {
        const a = args[i];
        if (a === '-o') r.out = args[++i];
        else if (a === '-c') r.compileOnly = true;
        else if (/^-l/.test(a)) r.libs.push(a);
        else if (/\.[co]$/.test(a) && !a.startsWith('-')) r.inputs.push(a);
        else r.flags.push(a);
    }
    if (!r.out) fail(`no -o in recipe: ${line}`);
    return r;
}

// Project headers a translation unit can reach (a superset: conditionals are
// ignored). System headers are not dependencies.
function makeScanner() {
    const cache = new Map();
    const incDirs = ['include'];
    function resolve(from, name, quoted) {
        const cands = [];
        if (quoted) cands.push(path.posix.join(path.posix.dirname(from), name));
        for (const d of incDirs) cands.push(path.posix.join(d, name));
        return cands.find((c) => fs.existsSync(path.join(ROOT, c))) || null;
    }
    function direct(file) {
        if (cache.has(file)) return cache.get(file);
        const text = fs.readFileSync(path.join(ROOT, file), 'latin1');
        const found = [];
        for (const m of text.matchAll(/^[ \t]*#[ \t]*include[ \t]*([<"])([^>"]+)[>"]/gm)) {
            const quoted = m[1] === '"';
            const hit = resolve(file, m[2], quoted);
            if (hit) found.push(hit);
            else if (quoted) fail(`${file}: cannot resolve #include "${m[2]}"`);
        }
        cache.set(file, found);
        return found;
    }
    return function closure(file) {
        const seen = new Set();
        const stack = [file];
        while (stack.length) {
            for (const h of direct(stack.pop())) if (!seen.has(h)) { seen.add(h); stack.push(h); }
        }
        return [...seen].sort();
    };
}

function toMacros(flag) {
    let f = flag;
    for (const m of PATH_MACROS) f = f.split(m.sentinel).join(`$(${m.macro})`);
    if (f.includes('@') || /^-I\//.test(f)) fail(`unmapped host path in flag ${flag}`);
    return f;
}

function buildModel() {
    const vars = makeVars(['AMIGA_CFLAGS', 'VENDOR_HEADERS']);
    const base = vars.AMIGA_CFLAGS;
    if (!base || !base.length) fail('AMIGA_CFLAGS not found');
    const vendorHeaders = vars.VENDOR_HEADERS || [];
    const recipes = dryRunRecipes().split('\n').map(parseVcLine).filter(Boolean);
    const byOut = new Map(recipes.map((r) => [r.out, r]));
    const scan = makeScanner();
    const objects = new Map(); // path -> { src, flags, deps }
    const programs = [];

    function extraOf(r) {
        for (let i = 0; i < base.length; i++) if (r.flags[i] !== base[i]) fail(`${r.out}: flags do not start with AMIGA_CFLAGS`);
        return r.flags.slice(base.length);
    }
    function addObject(objPath, src, extra, deps) {
        const flags = extra.map(toMacros);
        const prev = objects.get(objPath);
        if (prev && (prev.src !== src || prev.flags.join(' ') !== flags.join(' '))) fail(`object clash at ${objPath}`);
        objects.set(objPath, { src, flags, deps });
        return objPath;
    }

    for (const p of PROGRAMS) {
        const r = byOut.get(p.target);
        if (!r || r.compileOnly) fail(`no link recipe for ${p.target}`);
        const extra = extraOf(r);
        const defines = extra.filter((f) => /^-D/.test(f));
        if (defines.length !== extra.length) fail(`${p.target}: unexpected per-program flags ${extra.join(' ')}`);
        const names = defines.map((d) => d.slice(2).split('=')[0]);
        const objs = [];
        for (const input of r.inputs) {
            if (input.endsWith('.c')) {
                const deps = scan(input);
                const touches = names.some((n) => [input, ...deps].some((f) => fs.readFileSync(path.join(ROOT, f), 'latin1').includes(n)));
                const dir = touches ? `${BUILD}/${p.tag}` : SHARED;
                const obj = `${dir}/${path.posix.basename(input, '.c')}.o`;
                objs.push(addObject(obj, input, touches ? defines : [], [input, ...deps]));
            } else {
                const v = byOut.get(input);
                if (!v || !v.compileOnly || v.inputs.length !== 1) fail(`no compile recipe for ${input}`);
                const src = v.inputs[0];
                const obj = `${SHARED}/${path.posix.basename(input)}`;
                objs.push(addObject(obj, src, extraOf(v), [src, ...vendorHeaders]));
            }
        }
        programs.push({ ...p, defines: defines.map(toMacros), objs, libs: r.libs, out: `${BUILD}/${p.name}`, list: `${LIST_DIR}/${p.name}.lnk` });
    }
    return { base: base.map(toMacros), objects, programs };
}

const MACRO_DEFAULTS = Object.fromEntries([
    ...PATH_MACROS.map((m) => [m.macro, m.def]),
    ['VLIB', 'vlibos3:'],
    ['OCVC', 'vc'],
    ['OCVLINK', 'vlink'],
]);

// amake V1.0 keeps about 100 file names per run in a fixed table and corrupts
// memory beyond it (99 dependencies pass, 100 do not). Each generated file is
// therefore kept well below that; macros do not count. 0.9.38: 80 (was 75),
// still 19 below the failing count: openclaw_app.c alone reached 76 with
// the online update's one header.
const MAX_NAMES = 80;

const HEADER = [
    '# AmiCrab - native build for amake V1.0 (Alexis Wilke, 1994;',
    '# Aminet dev/c/amake_v1.00) and vbcc 0.9h patch 2 on AmigaOS 3.x.',
    '# GENERATED by scripts/gen-amake.mjs from Makefile; do not edit by hand.',
];

function macroBlock(model) {
    const L = [];
    for (const m of PATH_MACROS) L.push(`# ${m.what}`, `${m.macro} = ${m.def}`);
    L.push(
        '# vbcc m68k-amigaos target libraries (startup.o, vc.lib, amiga.lib)',
        `VLIB = ${MACRO_DEFAULTS.VLIB}`,
        `OCVC = ${MACRO_DEFAULTS.OCVC}`,
        `OCVLINK = ${MACRO_DEFAULTS.OCVLINK}`,
        '# Same flags and include order as AMIGA_CFLAGS in the Makefile.',
        `OCFLAGS = ${model.base.join(' ')}`,
    );
    for (const p of model.programs) if (p.defines.length) L.push(`${p.tag.toUpperCase()}DEF = ${p.defines.join(' ')}`);
    return L;
}

function objectRule(model, o) {
    const ob = model.objects.get(o);
    // A program's client-id defines are emitted as its DEF macro.
    const owner = model.programs.find((p) => p.defines.length && ob.flags.join(' ') === p.defines.join(' '));
    const extra = owner ? [`$(${owner.tag.toUpperCase()}DEF)`] : ob.flags;
    return [`${o}: ${ob.deps.join(' ')}`, `\t$(OCVC) $(OCFLAGS)${extra.length ? ' ' + extra.join(' ') : ''} -c ${ob.src} -o $@`, ''];
}

function fragment(model, title, precious, goals, rules) {
    return [
        ...HEADER,
        `# ${title}; run through Makefile.amake, which passes -e.`,
        '',
        ...macroBlock(model),
        '',
        '# amake deletes intermediate files unless they are precious.',
        `.PRECIOUS: ${precious.join(' ')}`,
        '',
        `all: ${goals.join(' ')}`,
        '',
        ...rules,
    ].join('\n');
}

function render(model) {
    const files = {};
    const steps = new Map(); // program tag -> fragment files in build order
    for (const p of model.programs) {
        p.stamps = []; // link-check stamps, in step order
        const parts = [];
        let cur = null;
        for (const o of p.objs) {
            const names = [o, ...model.objects.get(o).deps];
            const add = cur ? names.filter((n) => !cur.names.has(n)).length : Infinity;
            if (!cur || cur.names.size + add > MAX_NAMES) {
                cur = { objs: [], names: new Set(['all', '.PRECIOUS']) };
                parts.push(cur);
            }
            cur.objs.push(o);
            for (const n of names) cur.names.add(n);
        }
        const list = [];
        parts.forEach((part, i) => {
            const f = `${LIST_DIR}/${p.tag}-c${i + 1}.amk`;
            files[f] = fragment(model, `${p.name} objects, part ${i + 1} of ${parts.length}`, part.objs, part.objs,
                part.objs.flatMap((o) => objectRule(model, o)));
            list.push(f);
        });
        // The link rule names every object it depends on. Beyond the budget
        // the earlier objects are checked in steps of their own: each keeps
        // a stamp file, and an object newer than its stamp deletes the
        // executable, so the last step (which names the remaining objects)
        // links again. An unchanged tree runs neither compiler nor linker.
        const LINK_OTHER_NAMES = 4; // the executable, the list, all, .PRECIOUS
        const perStep = MAX_NAMES - LINK_OTHER_NAMES;
        const checked = [];
        let last = p.objs;
        while (last.length > perStep) {
            checked.push(last.slice(0, perStep));
            last = last.slice(perStep);
        }
        checked.forEach((objs, i) => {
            const f = `${LIST_DIR}/${p.tag}-l${i + 1}.amk`;
            const stamp = `${BUILD}/${p.tag}/link${i + 1}.stamp`;
            p.stamps.push(stamp);
            files[f] = fragment(model, `${p.name} link check, part ${i + 1} of ${checked.length}`,
                [...objs, stamp], [stamp], [
                    `${stamp}: ${objs.join(' ')}`,
                    `\t-Delete >NIL: ${p.out} QUIET`,
                    `\tEcho >$@ "relink ${p.name}"`,
                    '',
                ]);
            list.push(f);
        });
        const link = `${LIST_DIR}/${p.tag}-link.amk`;
        files[link] = fragment(model, `${p.name} link step`, [...last, p.out], [p.out], [
            `${p.out}: ${last.join(' ')} ${p.list}`,
            `\t$(OCVLINK) ${LINK_HEAD} $(VLIB)startup.o -F${p.list} ${p.libs.join(' ')} ${LINK_TAIL} -L$(VLIB) -lvc -o $@`,
            '',
        ]);
        list.push(link);
        steps.set(p.tag, list);
        files[p.list] = p.objs.join('\n') + '\n';
    }

    const dirs = new Set();
    const outputs = [...model.objects.keys(), ...model.programs.flatMap((p) => p.stamps)];
    for (const o of outputs) {
        const parts = path.posix.dirname(o).split('/');
        for (let i = 1; i <= parts.length; i++) dirs.add(parts.slice(0, i).join('/'));
    }
    // amake publishes its options with SetEnv MAKEFLAGS and a child amake
    // merges them over its own, so an inherited "-f Makefile.amake" would make
    // the child run this file again, recursively. Clear it for every child.
    const sub = (f) => `\t-UnSetEnv MAKEFLAGS\n\t$(OCAMAKE) -e -f ${f} all`;
    const L = [
        ...HEADER,
        '#',
        '# From the checkout drawer (docs/BUILDING.md, section 5):',
        '#   Stack 200000',
        '#   UnSetEnv MAKEFLAGS',
        '#   amake -f Makefile.amake all',
        '# Targets: all app node start dirs clean',
        `# Results: ${model.programs.map((p) => p.out).join(', ')}`,
        '#',
        '# The SDK drawers default to Files:Develop/OpenClawSDK next to the checkout.',
        '# amake ignores NAME=value arguments; override with local variables, e.g.',
        '#   Set NDKINC Work:NDK3.2/Include_H',
        `# Names: ${PATH_MACROS.map((m) => m.macro).join(' ')} VLIB OCVC OCVLINK (see ${LIST_DIR}/*.amk).`,
        '# The work is split into the files in amake/ because amake V1.0 handles',
        '# only about 100 file names per run. A stale ENV:MAKEFLAGS from an aborted',
        '# run would override -f, hence UnSetEnv. "MakeDir failed returncode 10"',
        '# only means that a build drawer exists already.',
        '',
        'OCAMAKE = amake',
        '',
        `all: dirs`,
        ...model.programs.flatMap((p) => steps.get(p.tag).map(sub)),
        '',
    ];
    for (const p of model.programs) L.push(`${p.tag}: dirs`, ...steps.get(p.tag).map(sub), '');
    L.push('dirs:', ...[...dirs].sort().map((d) => `\t-MakeDir >NIL: ${d}`), '');
    L.push('clean:', `\t-Delete >NIL: ${BUILD} ALL QUIET`, '');
    files[OUT_FILE] = L.join('\n');
    return files;
}

// Expands $(NAME) and $@ the way amake does for the default configuration.
function expand(cmd, target, macros) {
    let s = cmd.replace(/\$@/g, target);
    for (let i = 0; i < 10 && /\$\(/.test(s); i++) s = s.replace(/\$\(([A-Z]+)\)/g, (_, n) => {
        if (!(n in macros)) fail(`unknown macro ${n}`);
        return macros[n];
    });
    return s;
}

function rulesOf(text) {
    const macros = {};
    const rules = [];
    let cur = null;
    for (const line of text.split('\n')) {
        if (line.startsWith('\t')) { if (cur) cur.cmds.push(line.slice(1)); continue; }
        if (!line.trim() || line.startsWith('#')) { cur = null; continue; }
        const m = /^([A-Z]+) = (.*)$/.exec(line);
        if (m) { macros[m[1]] = m[2]; continue; }
        const c = line.indexOf(':');
        cur = { target: line.slice(0, c), deps: line.slice(c + 1).trim().split(/\s+/).filter(Boolean), cmds: [] };
        rules.push(cur);
    }
    return { macros, rules };
}

const amakeFiles = (files) => Object.keys(files).filter((f) => f === OUT_FILE || f.endsWith('.amk'));

// amake/AmigaDOS limits for every generated file in the default configuration.
function lint(files) {
    const problems = [];
    for (const f of amakeFiles(files)) {
        const text = files[f];
        const { macros, rules } = rulesOf(text);
        const names = new Set();
        if (text.startsWith('#!')) problems.push(`${f}: #! would select another make`);
        for (const r of rules) {
            if (r.target.includes(':')) problems.push(`${f}: colon in target ${r.target}`);
            const deps = r.deps.flatMap((d) => expand(d, r.target, macros).split(/\s+/));
            for (const n of [r.target, ...deps]) names.add(n);
            for (const c of r.cmds) {
                if (c.includes('$<')) problems.push(`${f}: ${r.target}: $< is empty in amake explicit rules`);
                const e = expand(c, r.target, macros);
                if (e.length > MAX_CMD) problems.push(`${f}: ${r.target}: command of ${e.length} characters`);
            }
            for (const n of [r.target, ...deps]) for (const part of n.split('/')) if (part.length > MAX_NAME) problems.push(`${f}: name longer than ${MAX_NAME}: ${part}`);
        }
        if (names.size > MAX_NAMES) problems.push(`${f}: ${names.size} file names, amake limit is about 100 (budget ${MAX_NAMES})`);
        for (const n of names) if (n.endsWith('.amk') && !(n in files)) problems.push(`${f}: unknown fragment ${n}`);
        for (const r of rules) for (const c of r.cmds) {
            const m = / -f (\S+) /.exec(c);
            if (m && !(m[1] in files)) problems.push(`${f}: runs missing ${m[1]}`);
        }
    }
    if (problems.length) fail(problems.join('\n'));
}

function writeFiles(files) {
    for (const [f, text] of Object.entries(files)) {
        fs.mkdirSync(path.dirname(path.join(ROOT, f)), { recursive: true });
        fs.writeFileSync(path.join(ROOT, f), text);
    }
}

function check(files) {
    const stale = Object.entries(files).filter(([f, t]) => !fs.existsSync(path.join(ROOT, f)) || fs.readFileSync(path.join(ROOT, f), 'utf8') !== t).map(([f]) => f);
    const known = new Set(Object.keys(files));
    const extra = fs.existsSync(path.join(ROOT, LIST_DIR)) ? fs.readdirSync(path.join(ROOT, LIST_DIR)).map((f) => `${LIST_DIR}/${f}`).filter((f) => !known.has(f)) : [];
    if (stale.length || extra.length) fail(`out of date with Makefile: ${[...stale, ...extra].join(', ')}\nrun: node scripts/gen-amake.mjs`);
}

// Host cross-build of both recipes; the executables must be byte-identical.
function buildParity(files, vendorDir) {
    const vbcc = process.env.VBCC_ROOT || path.join(os.homedir(), 'Developer/toolchains/vbcc-amigaos-0.9hP2');
    const host = {
        NDKINC: process.env.NDK_INC || `${vbcc}/NDK3.2/Include_H`,
        NETINC: process.env.NDK_NET_INC || `${vbcc}/NDK3.2/SANA+RoadshowTCP-IP/netinclude`,
        SSLINC: process.env.AMISSL_INC || `${vbcc}/AmiSSL-5.27/include`,
        VINC: `${vbcc}/targets/m68k-amigaos/include`,
        VLIB: `${vbcc}/targets/m68k-amigaos/lib/`,
        OCVC: `${vbcc}/bin/vc`,
        OCVLINK: `${vbcc}/bin/vlink`,
    };
    const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'gen-amake-build-'));
    const env = { ...process.env, VBCC: vbcc, PATH: `${vbcc}/bin:${process.env.PATH}` };
    const tree = (name) => {
        const d = path.join(tmp, name);
        for (const f of trackedFiles()) {
            const dst = path.join(d, f);
            fs.mkdirSync(path.dirname(dst), { recursive: true });
            fs.copyFileSync(path.join(ROOT, f), dst);
        }
        for (const [f, t] of Object.entries(files)) { fs.mkdirSync(path.dirname(path.join(d, f)), { recursive: true }); fs.writeFileSync(path.join(d, f), t); }
        const vend = path.join(d, 'vendor/monocypher');
        if (!fs.existsSync(vend)) {
            if (!vendorDir) fail('vendor/monocypher is missing; pass --vendor DIR');
            fs.cpSync(path.resolve(vendorDir), vend, { recursive: true });
        }
        return d;
    };
    try {
        const a = tree('make');
        sh('make', ['-s', `VBCC_ROOT=${vbcc}`, `NDK_INC=${host.NDKINC}`, `NDK_NET_INC=${host.NETINC}`, `AMISSL_INC=${host.SSLINC}`, ...PROGRAMS.map((p) => p.target)], { cwd: a, env });
        const b = tree('amake');
        // Union of the fragments' file rules (each fragment has the same macros).
        const byTarget = new Map();
        let macros = {};
        for (const f of amakeFiles(files)) {
            if (f === OUT_FILE) continue;
            const x = rulesOf(files[f]);
            macros = x.macros;
            for (const r of x.rules) if (r.target.startsWith(BUILD)) byTarget.set(r.target, r);
        }
        const all = { ...macros, ...host };
        const done = new Set();
        const run = (t) => {
            if (done.has(t)) return;
            done.add(t);
            const r = byTarget.get(t);
            if (!r) return;
            for (const d of r.deps) for (const x of expand(d, t, all).split(/\s+/)) run(x);
            for (const c of r.cmds) {
                // AmigaDOS housekeeping (drawers, the link-check stamps).
                if (/^-?(MakeDir|Delete|Echo)|OCAMAKE/.test(c)) continue;
                const cmd = expand(c, t, all).split(/\s+/);
                fs.mkdirSync(path.join(b, path.dirname(t)), { recursive: true });
                sh(cmd[0], cmd.slice(1), { cwd: b, env });
            }
        };
        let ok = true;
        // Every step's goal in step order, as Makefile.amake runs them: a
        // link check names objects the link step itself no longer does.
        const goals = amakeFiles(files).filter((f) => f !== OUT_FILE)
            .flatMap((f) => rulesOf(files[f]).rules.filter((r) => r.target === 'all').flatMap((r) => r.deps));
        for (const p of PROGRAMS) {
            for (const g of goals) if (g !== `${BUILD}/${p.name}`) run(g);
            run(`${BUILD}/${p.name}`);
            const h = (f) => createHash('sha256').update(fs.readFileSync(f)).digest('hex');
            const x = h(path.join(a, p.target));
            const y = h(path.join(b, BUILD, p.name));
            console.log(`${p.name}: make ${x} amake ${y} ${x === y ? 'identical' : 'DIFFERENT'}`);
            ok = ok && x === y;
        }
        if (!ok) fail('amake rules do not reproduce the Makefile executables');
    } finally {
        fs.rmSync(tmp, { recursive: true, force: true });
    }
}

const argv = process.argv.slice(2);
const files = render(buildModel());
lint(files);
if (argv.includes('--check')) {
    check(files);
    console.log(`gen-amake: ${OUT_FILE} and ${LIST_DIR}/* match the Makefile`);
} else if (argv.includes('--build')) {
    const vi = argv.indexOf('--vendor');
    buildParity(files, vi >= 0 ? argv[vi + 1] : null);
} else {
    writeFiles(files);
    console.log(`gen-amake: wrote ${Object.keys(files).join(', ')}`);
}
