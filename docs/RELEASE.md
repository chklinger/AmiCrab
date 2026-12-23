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
- 0.9.x is the public beta series. 1.0.0 follows once the beta has been
  confirmed on users' machines without open blocking issues.

## Checklist

1. **Version and changelog.** Set the version and date in `oc_version.h`;
   add the entry to `CHANGELOG.md` and the short "Changes in" notes to
   `packaging/workbench/README.txt` and the readmes in `docs/dist/`.
2. **Host tests.** `make test test-sanitize` (includes `version-check`,
   `catalog-check` and the icon check: `AmiCrab.info` must match
   `assets/icon/AmiCrab.info.sha256`).
3. **Cross-build.** `make amiga amiga-test`; run the unit-test runners from
   `build/amiga/` on an Amiga (each exits with RC 0).
   `node scripts/gen-amake.mjs --check` must pass.
4. **Package.** Make the Installer icon on an Amiga with
   `build/amiga/MakeInstallerIcon RAM:Install`, then
   `INSTALL_INFO=<that Install.info> scripts/stage-workbench-package.sh`.
   The staged drawer `build/package/AmiCrab-<v>-Workbench/` contains a
   `SHA256SUMS` of all its files.
5. **Acceptance of the package.** Install it with the Commodore Installer
   into a drawer whose name contains a space and with `Install-AmiCrab`;
   start AmiCrab from its icon; open the guide from **Project → About
   AmiCrab … → Open guide …** in English and German; update an existing
   installation; run `Uninstall-AmiCrab`.
6. **No personal data.** Search the staged package and the strings of all
   binaries for addresses, host names, user names, tokens and device ids.
   The package must never contain `OpenClaw.identity`, `*.credentials`,
   `credentials.occr`, `gateway-token` or `OpenClaw.token`.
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
11. **Publish.** Publish the two archives and `SHA256SUMS` together; the
    public repository content is the source drawer without its
    `SHA256SUMS`. Older versions stay available.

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

## Rollback

A user can return to the previous version by installing its package again;
identity, pairing and settings are kept. `app.update` keeps the previous
programs as `<name>.bak` and restores them automatically when the new node
does not reach the Gateway within the confirmation window.
