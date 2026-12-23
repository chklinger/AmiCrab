# Application icon

`AmiCrab.info`, the Workbench tool icon of the AmiCrab program (since 0.9.22), is
generated on the build host from two text sources. Its art, type
(`WBTOOL`), stack and position are those of the former `OpenClaw.info`
accepted on hardware; only the file ToolTypes now name the program drawer
(`PROGDIR:`) instead of a fixed drawer. `tests/test_app_icon.py` rebuilds the
old icon from the same sources with the old ToolTypes and requires its
original SHA-256, so the picture cannot drift. No bitmap, PNG or older
`.info` file is an input.

| File | Content |
|---|---|
| `icon/amicrab_icon_art.py` | the 48 × 48 pixels of the normal and selected image (one character per pixel), the ColorIcon RGB colours and the planar pen mapping |
| `icon/amicrab_icon_meta.py` | every non-image field: tool type, stack size, ToolTypes, no fixed position |
| `icon/AmiCrab.info.sha256` | the pinned SHA-256 of the generated icon |

The motif is a small beige CRT monitor with a coral lobster pincer on its
screen and a turquoise speech bubble. In the selected state the screen lights
up, the pincer gets white highlights, the bubble shows an ellipsis and the
LED turns on.

## What the icon contains

- A classic planar image (3 bitplanes, normal and selected) for every
  AmigaOS 3.x Workbench. Its colours are the screen's pens 0–7 (grey, black,
  white, blue, dark grey, mid grey, beige, coral in a MagicWB-style palette).
  On a 4-colour screen only the first two planes are visible.
- An OS 3.5+ ColorIcon (`FORM ICON`) with the exact RGB colours, independent
  of the Workbench palette. `icon.library` 44 or newer uses it.
- Tool icon (`WBTOOL`), stack 65536, no fixed position, and the generic
  ToolTypes `PORT`, `SESSION`, `IDENTITY`, `CREDENTIALS` and `TOKENFILE`
  (the three files as `PROGDIR:` names, wherever AmiCrab is installed). It
  never names a Gateway address; that is entered in Settings.

## Building and checking

```sh
make app-icon            # build/generated/AmiCrab.info + amicrab_icon_data.h
make test-app-icon       # host tests (also part of `make test`)
make app-icon-preview    # PNG previews in build/generated/icon-preview/
python3 -I scripts/iconkit.py dump build/generated/AmiCrab.info
```

The build is byte-reproducible. `scripts/iconkit.py check` and
`tests/test_app_icon.py` fail if the result differs from
`icon/AmiCrab.info.sha256`, if the decoded pixels differ from the art, or
if the ToolTypes differ from the metadata source.

`scripts/stage-workbench-package.sh` copies the generated icon into the
Workbench package unchanged (`cmp` against the build).

`build/generated/amicrab_icon_data.h` holds the same planar images as C
data for native tools that write the icon through `icon.library`;
`tests/test_app_icon.py` checks that it matches the `.info` file.

## Changing the icon

1. Edit the pixel rows or colours in `icon/amicrab_icon_art.py`, or the
   metadata in `icon/amicrab_icon_meta.py`.
2. Run `make app-icon-preview` and look at the previews, then check the icon
   on a real Workbench (normal and selected; 4-colour, 8-colour and
   ColorIcon screens).
3. Update the pinned SHA-256 in `icon/AmiCrab.info.sha256` and
   `APPROVED_SHA256` in `tests/test_app_icon.py`.
4. A package with a changed icon is a new release with a new version number
   (`docs/RELEASE.md`, "Version rules").

The Installer icon (`MakeInstallerIcon`) uses the system's default project
image and contains no artwork of its own.
