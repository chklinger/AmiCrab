# Third-party notices

Developed by Christian Klinger and Dobby, his OpenClaw Assistant.

The OpenClaw AmigaOS Companion (AmiCrab) is an independent community
client for OpenClaw. It is licensed under the MIT
License (see `LICENSE`), like OpenClaw itself, whose copyright notice is
retained there. This file lists third-party material that
is contained in the source tree or in the distributed Amiga programs, and
operating-system components the programs need at run time but do **not**
contain.

## Contained in the source and in the Amiga programs

### Monocypher 4.0.3

- Location: `vendor/monocypher/` (unmodified upstream files; provenance and
  checksum in `vendor/monocypher/VENDOR.md`).
- Used for: Ed25519 key generation and signatures of the device identity
  (`src/oc_identity.c`).
- Linked into: `AmiCrab` and `OpenClawNode`.
- License: dual BSD-2-Clause OR CC0-1.0. This project uses the
  **BSD-2-Clause** option. Its full text is in
  `vendor/monocypher/LICENCE.md` and is reproduced here as the binary
  redistribution clause requires:

```text
Copyright (c) 2017-2023, Loup Vaillant
Copyright (c) 2017-2019, Michael Savage
Copyright (c) 2017-2023, Fabio Scotoni
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are
met:

1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the
   distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

### vbcc C library (vclib) and startup code

The Amiga programs are compiled with vbcc (m68k-amigaos target) and
statically linked against its C library and startup code. The vbcc manual
("C Library", section "Legal") states that most parts of the library are
public domain and that linking against it usually puts no restrictions on
the created executable unless otherwise mentioned. All three programs
contain startup.o and members of vc.lib. AmiCrab and OpenClawNode also
contain modules from the vbcc target's replacement amiga.lib. AmiCrab
alone contains modules from its reaction.lib, which the manual describes
as a port of Stephan Rupprecht's rewrite with extensions and fixes by
Olaf Barthel. These are not distributed as standalone libraries.

The release link maps show no separate floating-point math library.
The following upstream Sun math-library notice is retained for reference:

```text
Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.

Developed at SunPro, a Sun Microsystems, Inc. business.
Permission to use, copy, modify, and distribute this
software is freely granted, provided that this notice
is preserved.
```

vbcc itself is not part of this project or its packages; it is a build tool.

## Used at build time only (not redistributed)

- **AmigaOS 3.2 NDK** (Hyperion Entertainment): system headers. Obtain it from Hyperion; it is not
  included in this repository.
- **AmiSSL 5.27 SDK**: headers and inline call stubs for `amisslmaster.library`
  and `amissl_v*.library`. Only the headers are used at build time; no AmiSSL
  code is linked into the programs.
- **Roadshow / SANA-II network headers** (from the NDK) for `bsdsocket.library`.

## Required at run time, provided by the user's system (not included)

- AmigaOS 3.x with ReAction classes (`window.class`, `layout.gadget`,
  `listbrowser.gadget`, `texteditor.gadget`, `getcolor.gadget`, ...).
- A `bsdsocket.library` TCP/IP stack (Roadshow 1.15 tested).
- **AmiSSL 5.27** (only for `wss://` profiles). AmiSSL is distributed by its
  authors under its own licenses (AmiSSL and the OpenSSL code it contains);
  install it from the official AmiSSL release.
- The Commodore **Installer** (`SYS:System/Installer` or `C:Installer`) for
  the graphical installation. It is part of AmigaOS and is not included.

## Project assets

The application icon (`AmiCrab.info`) is part of this project. It is
generated from the pixel and metadata sources in `assets/icon/` and is
distributed with the project under the same terms (see `LICENSE`). It
contains no third-party artwork, and no older icon or bitmap is used as a
template. The Installer icon uses the system's default project image.
