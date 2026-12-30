# Release process

This is the checklist for every version. A step that fails stops the
release; nothing is published under a version whose checks did not all pass.

## Version rules

- The current version is maintained in exactly one place:
  `include/openclaw/oc_version.h` (`OC_APP_VERSION`, `OC_APP_DATE`). The
  programs take it for `$VER:`, the window title and the About page, the
  node for `device.info`, `MakeInstallerIcon` for the Installer icon, and
  the package stager fills it into every package text that carries
  `@VERSION@`/`@DATE@` (Installer script, Shell installer, `README.txt`,
  both guides, `AmiCrab-Install.guide`, Aminet readmes). The package and
  archive names are derived from it as well.
- Documentation names a version only where it explains something lasting:
  changelog entries, minimum requirements, update hints such as "up to
  0.9.21 the drawer was `SYS:Tools/OpenClaw`". A version bump therefore
  touches only `oc_version.h` and the new changelog entry.
  `make version-check` rejects a literal current version elsewhere.
- Any change that is installed on someone's Amiga gets a new version. Bytes
  of a version that was already handed out are never replaced.
- Version scheme (decided on 27.12.2026): Major.Minor.Build. Major marks
  large steps of development, Minor the release cycle, Build the state of
  development. Users never see a fourth component (the internal test
  build `+n` of the online update is not part of a version). A public
  release keeps the build number it was tested as, and every release
  raises at least Minor over the previous public release or starts a new
  Major. After 1.0.x has been released, the next development cycle starts
  at 1.1.0.
- The last public release is 0.9.25. Only to place their changes, the
  builds 0.9.26 to 0.9.40 count as 1.0.1 to 1.0.15; their existing
  packages, archives and tags are not renamed. Development continues with
  the next 1.0 build after them. The online update compares versions
  numerically, so every 0.9.x sees a 1.0 build as newer; nothing in the
  updater or its key changes for this.
- Release notes: professional English notes are kept once, in
  `CHANGELOG.md`, grouped by Major.Minor (`## 1.0 ...`) and listed by
  build (`### <Major.Minor.Build> - ...`); `make version-check` requires the current
  Major.Minor and build first. The online update, GitHub and Aminet take
  the same text for the whole cycle up to and including the target build;
  `README.txt` carries the full history. Notes are never shortened
  silently to fit the older manifest limit: check compatibility with the
  installed updaters before a release.
- NAS and GitHub publish the same package, signed once. Nothing is
  compiled or signed again to publish it.

## Checklist

1. **Version and changelog.** Set the version and date in `oc_version.h`;
   add the entry to `CHANGELOG.md` and the short "Changes in" notes to
   `packaging/workbench/README.txt` and the readmes in `docs/dist/`.
2. **Host tests.** `make test test-sanitize` (includes `version-check`,
   `catalog-check`, `test-release` and the icon check: `AmiCrab.info` must
   match `assets/icon/AmiCrab.info.sha256`). `node scripts/release-sign.mjs
   check` must print `RELEASE_SIGNER ok id=<id>`: the Keychain holds the
   key the tree trusts (see [Online update](#online-update)); otherwise
   the version can be tested but never signed or promoted.
3. **Cross-build.** `make amiga amiga-test`; run the unit-test runners from
   `build/amiga/` on an Amiga (each exits with RC 0).
   `node scripts/gen-amake.mjs --check` must pass.
4. **Package.** Make the Installer icon on an Amiga with
   `build/amiga/MakeInstallerIcon RAM:Install`, then
   `INSTALL_INFO=<that Install.info> scripts/stage-workbench-package.sh`.
   The staged drawer `build/package/AmiCrab-<v>-Workbench/` contains a
   `SHA256SUMS` of all its files; the last line names
   `release_key=present` (the stager checked that `AmiCrab` embeds the
   imported key and that no program is a QA test build). This drawer is
   the one production package; it is not staged again for any source.
5. **Acceptance of the package.** Install it with the Commodore Installer
   into a drawer whose name contains a space and with `Install-AmiCrab`;
   start AmiCrab from its icon; open the guide from **Project → About
   AmiCrab … → Open guide …** in English and German; update an existing
   installation; run `Uninstall-AmiCrab`. **Mandatory:** the clean new
   installation (chat and node each paired for the first time, both
   connections and their reconnection after a restart) and the update
   with existing pairings, as in TESTING.md, *Mandatory before every
   release*. Without both results there is no release.
6. **No personal data.** Search the staged package and the strings of all
   binaries for addresses, host names, user names, tokens and device ids.
   The package must never contain `OpenClaw.identity`, `*.credentials`,
   `credentials.occr`, `gateway-token`, `OpenClaw.token` or any `*.bind`.
7. **Commit and tag.** Commit with a message that names the version, then
   create the annotated tag `amiga-v<version>`.
8. **Source release.** `scripts/make-source-package.sh` (requires a clean
   tree) stages `build/package/AmiCrab-<v>-src/`: the committed tree as
   `git archive` exports it plus `SHA256SUMS`. Build and test from a copy
   of that drawer (`make test`, `make amiga`) and compare the three
   programs with the package byte for byte.
9. **Archives.** Pack each drawer with LhA on AmigaOS, so that each archive
   holds exactly one top-level drawer named like the archive:
   `AmiCrab-<v>-Workbench.lha`, `AmiCrab-<v>-src.lha`. Test and extract both
   natively and compare the extraction with the drawers. Write
   `SHA256SUMS` over the two archives.
10. **Hardware acceptance.** Install the package on at least one physical
    Amiga, by hand with the Installer or with
    `scripts/remote-update.mjs --node <id> --package <drawer>` for machines
    whose node supports it, and check that the installed files match the
    package. A person checks pairing, chat, session list, settings and
    reconnect.
11. **Sign, promote and publish.** Make the signed release set once with
    `node scripts/release-sign.mjs release` and promote it unchanged to
    every source ([Online update](#online-update)). Publish
    the two archives and `SHA256SUMS` together; the public repository
    content is the source drawer without its `SHA256SUMS`. Older versions
    stay available.

## Release artefacts

| File | Content |
|---|---|
| `AmiCrab-<v>-Workbench.lha` | drawer `AmiCrab-<v>-Workbench/`: `Install`, `Install.info`, `Install-AmiCrab`, `AmiCrab`, `AmiCrab.info`, `OpenClawNode`, `OpenClawStart`, `README.txt`, `AmiCrab.guide`, `Help/deutsch/AmiCrab.guide`, `Catalogs/deutsch/OpenClaw.catalog`, `Credits.txt`, `AmiCrab-Install.guide`, `LICENSE`, `THIRD-PARTY-NOTICES.txt`, `SHA256SUMS` |
| `AmiCrab-<v>-src.lha` | drawer `AmiCrab-<v>-src/`: the source tree at the release commit and its `SHA256SUMS` |
| `SHA256SUMS` | checksums of both archives |

The Aminet-style readmes for an archive upload are kept in `docs/dist/`
(`Workbench.readme`, `Source.readme`; `Version:` is filled in like the
package texts). File names in the tree stay at or below 37 characters
(`make version-check`): the native 68k LhA stores longer names under a
wrong path.

## Online update

There is one production package and one release trust key. The package
(step 4) and its LhA archive (step 9) are made once; the manifest
`AmiCrab-Update.txt` names no host, URL or drawer, so the same signed
archive and the same manifest serve every source AmiCrab knows (GitHub, a
web server in the LAN, a drawer such as a NAS share). Nothing is signed,
staged or packed per source.

### The release key (once)

The release key is one permanent Ed25519 key pair. Its private half lives
only in the login Keychain of the build machine (the Mac mini), as one
generic password item (service `amicrab-release-signing`, account
`ed25519-release`, default access: only the signing helper reads it
without asking). It is used only by the small native helper
`tools/release-signer/main.swift` (CryptoKit, Security); no script, file,
argument, environment variable, log or output ever holds it. The helper
switches user interaction off and ends itself after 30 seconds, so it
never waits for a dialog: a locked Keychain or an access that would need
confirmation fails (exit 5) and nothing is signed.

1. **Install the helper** once:

       node scripts/release-sign.mjs install-signer

   It builds the helper with `swiftc` and installs it as
   `~/Library/Application Support/AmiCrab/amicrab-release-signer`. The
   Keychain trusts exactly that program, so it is not rebuilt for each use:
   running `install-signer` again with the same bytes changes nothing,
   other bytes are refused and the installed helper stays. (A new helper
   would have to be granted access to the item by hand in Keychain
   Access.)
2. **Make the key and trust it:**

       node scripts/release-sign.mjs init

   The helper creates the key in the Keychain and reports its public half,
   which is entered into the release block of
   `include/openclaw/oc_update_keys.h` (`OC_UPDATE_RELEASE_KEY_PRESENT 1`,
   `OC_UPDATE_RELEASE_KEY_BYTES`). It prints `RELEASE_KEY created
   id=<id> pub=<hex>`. A key is never made again or overwritten: `init` is
   refused when the tree already trusts a key that the Keychain does not
   hold, or another key; with the same key it changes nothing; a key that
   is already in the Keychain is entered as it is. Disposable test keys
   from `build/` and the all-zero key are refused.
3. `node scripts/release-sign.mjs check` prints `RELEASE_SIGNER ok
   id=<id>` and `node scripts/release-key.mjs check --require` the same
   id. Commit `oc_update_keys.h` on its own. From the next version on
   AmiCrab trusts updates signed with this key; a version whose programs
   were already handed out is never rebuilt with it (the key is a change
   installed on Amigas, so it gets a new version).

Until the key is set up every release build refuses every manifest, and
`release-sign.mjs release` and `promote-release.mjs` fail closed (exit 3).
Replacing the trusted key is not done by these tools: it would cut off
every installed AmiCrab from online updates and needs its own decision.

### Test keys and QA builds

Disposable test keys (`keygen` without `--channel`) live only under
`build/` and are never used for a release. The internal QA test builds
(`-DOC_UPDATE_TEST_BUILD`, outside the release source) compile
only such a key and the channel `test`, carry `AmiCrab-Update-Test-Build`,
and stay available for hardware proofs. They are never shipped: the
package stager refuses the mark, `update-manifest.mjs header` refuses a
release key, and promotion refuses the mark, the channel `test`, a build
other than 0 and an `AmiCrab` that does not embed the imported release
key.

### Every release

Once the archives of step 9 are final, one command on the build machine
signs and freezes the release set:

    node scripts/release-sign.mjs release --archive AmiCrab-<v>-Workbench.lha \
        --stage build/package/AmiCrab-<v>-Workbench --notes <notes.txt>

It takes version and date from `oc_version.h` (build 0, tag `v<v>`),
builds the manifest from the archive and the staged drawer, has the helper
sign it (refused when the Keychain key is not the one the tree trusts, or
missing), checks the signature and writes the release set
`build/release/AmiCrab-<v>` (`--out` for another place) exactly as
`promote-release.mjs bundle` does. Then promote it:

    node scripts/promote-release.mjs promote --set build/release/AmiCrab-<v> --to <destination>

`bundle` checks the manifest against the imported key twice (Node's
Ed25519 and AmiCrab's own C code, `build/host/update-check`), its version,
date, build 0, tag `v<v>`, archive and drawer names against `oc_version.h`,
the archive's size, SHA-256 and LhA table, and the staged package against
its `SHA256SUMS` and the manifest's file list; then it writes the release
set: the archive and `AmiCrab-Update.txt` byte for byte, `SHA256SUMS` over
both and `PROMOTION.txt` (version, key id, checksums). A set is made once
and never overwritten.

`promote` verifies the set again and copies the archive, then the
manifest, into `<destination>`, an existing local directory. It never
uploads anything. One set, the same bytes, for each source:

- **NAS drawer / LAN web server:** the mounted drawer or the server's
  document directory that AmiCrab's `DRAWER=` or `URL=` names; the
  updater reads `AmiCrab-Update.txt` and the archive from there. Older
  archives stay; the manifest of an older version is replaced.
- **GitHub:** an empty upload directory such as
  `build/release/github-v<v>/`; its two files are attached unchanged, by a
  person, as assets of the release `v<v>` of `chklinger/AmiCrab` (the
  updater reads `releases/latest/download/AmiCrab-Update.txt`, then
  `releases/download/<tag>/<archive>`). A release is "latest" only when its
  manifest verifies.

`promote` refuses other bytes under the archive's name (a version's bytes
are never replaced), a manifest at the destination that names the same or
a newer version (no reuse, no downgrade) and one that does not verify with
the release key (it is left for a person to inspect). A refusal changes
nothing at the destination. `node scripts/promote-release.mjs verify --set
<set>` checks a set at any time. Notes: at most 24 lines of 95 bytes,
ISO-8859-1.

## Rollback

The online update keeps the previous files as `<name>.bak`, undoes itself
when the new AmiCrab does not open its window within 90 seconds, and
`OpenClawStart UPDATEROLLBACK UPDATEDIR=<drawer>` undoes a recorded update
by hand.

A user can return to the previous version by installing its package again;
identity, pairing and settings are kept. `app.update` keeps the previous
programs as `<name>.bak` and restores them automatically when the new node
does not reach the Gateway within the confirmation window.
