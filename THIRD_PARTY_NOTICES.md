# Third-party notices

What USF Core is built with that is not its own, and on what terms. The library's own code
(`include/`, `src/`, `tools/`, the build files) is under the MIT License: see `LICENSE`.

## The RSP interpreter (the console's sound processor)

- **What:** mupen64plus-rsp-cxd4, an interpreter of the Nintendo 64's Reality Signal
  Processor, by Iconoclast (cxd4).
- **Source:** https://github.com/mupen64plus/mupen64plus-rsp-cxd4, a git submodule at
  `third_party/rsp-cxd4`, at commit `2a4a30094fdb9f593157cfec978c6560212752fd`.
- **License:** CC0 1.0 Universal, a dedication to the public domain. The text is that
  repository's `COPYING`, given here in full as [`licenses/CC0-1.0.txt`](licenses/CC0-1.0.txt).
  Each file that is built carries the notice at its head:

  > To the extent possible under law, the author(s) have dedicated all copyright and related
  > and neighboring rights to this software to the public domain worldwide. This software is
  > distributed without any warranty.

- **Used as published.** None of its files is changed. What a build of USF Core takes from it:

  | Built | `su.c`, `vu/vu.c`, `vu/add.c`, `vu/divide.c`, `vu/logical.c`, `vu/multiply.c`, `vu/select.c` |
  |---|---|
  | Included by them | `su.h`, `module.h`, `vu/*.h` (each with the CC0 notice), `rsp.h`, `my_types.h` |

  - `rsp.h` is the description of the plug-in interface ("Common RSP plugin specifications:
    version #1.2 created by zilmar", revised 2014 by Iconoclast). It carries no license notice
    of its own and comes in that repository under its dedication.
  - `my_types.h` says of itself: "No copyright is intended on this file."

### What is in that repository and is not used

- **`module.c`** (CC0), the interpreter's own plug-in glue. `src/rsp_host.c` stands in for it.
- **`osal_dynamiclib.h`, `osal_dynamiclib_unix.c`, `osal_dynamiclib_win32.c`**, from
  Mupen64Plus-core, Copyright (C) 2009 Richard Goedeken, under the **GNU General Public
  License, version 2 or later**. They are for loading the interpreter as an emulator's
  plug-in. USF Core does not compile, link or include them, and nothing built from this
  project contains any of their code. Do not add them to a build.

## sse2neon (optional, ARM NEON builds only)

- **What:** `sse2neon/SSE2NEON.h`, a translation of SSE intrinsics to ARM NEON, by John W.
  Ratcliff and contributors. It comes inside the RSP interpreter's repository.
- **Source:** https://github.com/jratcliff63367/sse2neon
- **License:** MIT, as the file states it: [`licenses/MIT-sse2neon.txt`](licenses/MIT-sse2neon.txt).
- **Used only by a build that asks for it** (`-DUSE_SSE2NEON`, see the specification's section
  on building). The default build is plain C and takes nothing from it. A binary built with
  it must carry that notice.

## Formats

No code comes with these; they are named because the library reads what they describe.

- **PSF**, the container: specified by Neill Corlett.
- **USF**, the Nintendo 64 member of that family: hcs's.
- The save state inside a USF file is laid out as Project64's save states are. It is a
  layout: no code of Project64's is in this project.

## What is not here

No code was taken or adapted from an emulator or a player: not Project64, not Mupen64Plus
(beyond the RSP interpreter above, which is a project of its own), not lazyusf. The main
processor, the console's devices and the USF loader were written from the processor's
instruction set, the console's register map and the formats' descriptions.

No code, data, boot ROM or BIOS of Nintendo's is included or needed. No game music is
included: the test tune in `examples/` was written for this purpose.

Nintendo 64 is a trademark of Nintendo. This project is not associated with or endorsed by
Nintendo.
