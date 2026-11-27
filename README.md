# USF Core

A Nintendo 64 music player core in portable C: it plays USF files (`.usf`, `.miniusf` with
their `.usflib`) by running the game's own sound program on an emulated console and handing
back the samples it makes.

It is the library [RetroTunes](https://www.yoonhuh.com/blog/apps/retrotunes/) uses for
Nintendo 64 playback on Android, on iPhone and iPad, and in web browsers. It was written for
RetroTunes and has nothing of the app in it, so it is published here on its own.

- About 1,800 lines of C in four files, plus the console's sound processor (below).
- One header, twelve functions: open a song, render it, keep and restore states.
- No dependencies but the C library. Nothing is drawn, no file is read, no thread is started.
- The same samples wherever they have been compared: 64-bit ARM and WebAssembly, with or
  without vector instructions. It builds for x86-64 too.
- No boot ROM, BIOS or other console file is needed: a USF file is the console as it stood
  while the game played its music.

The [technical specification](SPECIFICATION.md) says how it works in full: the file format as
it is read, the machine that is emulated, what a USF player must do that a console does not,
states, timing, the build, and how it was checked.

## What a USF file is

A USF file is the PSF family's member `0x21`: a save state of a Nintendo 64 taken while a game
plays its music, and as much of the cartridge as that music needs. Nearly every game's set is
a library (`.usflib`) with a file of a few bytes per song (`.miniusf`), which names the library
in its tags (`_lib`) and is laid over it; a `.usf` is whole in itself. Playing one is running
the console: its main processor, the devices a sound driver talks to, and its sound processor,
instruction for instruction.

No music is included here but a small test tune made for this purpose (`examples/`).

## Using it

```c
#include "usf_core.h"

/* The song first, then the library its _lib tag names, then the one that names, and so on. */
usf_core_file files[] = { { song, song_size }, { library, library_size } };
char error[200];
usf_core *console = usf_core_open(files, 2, error, sizeof error);
if (!console) { /* error says why */ }

uint32_t rate = usf_core_sample_rate(console);          /* the game's own: 22,047, 32,006 Hz... */
int16_t samples[2 * 1024];
size_t frames = usf_core_render(console, samples, 1024); /* stereo frames at that rate */

usf_core_close(console);
```

- The rate is the game's, not yours: resample what you are given. A game may change it as it
  plays.
- `usf_core_library_of` reads the name of the library a file asks for, so that you can find it.
- `usf_core_tag` reads a song's tags (`title`, `game`, `artist`, `length`, `fade`, `volume`).
  The core does not apply them: when a song ends, how it fades and how loud it is are the
  player's to decide.
- `usf_core_save` and `usf_core_load` keep and restore the console as it is, which is how a
  player goes back in a song without playing it again from its beginning. A state holds only
  the memory that has changed since the song began: 60 to 250 KB, not the console's 4 or 8 MB.
- Any number of consoles may be open, but only one call into the library at a time, whatever
  consoles the calls are for. Put a lock around it if you use it from more than one thread.

## Building it

The sound processor comes as a git submodule; fetch it first:

```
git submodule update --init
```

Then, on its own, with CMake:

```
cmake -S . -B build && cmake --build build
./build/usf_trial examples/retrotunes-test-1.miniusf 10 scale.wav
```

`usf_trial` plays a song as fast as it can for the seconds asked for, writes what it played as
a WAV file and says what the console did meanwhile. With `--states` it also keeps the console's
state every ten seconds and plays on from each to see that the samples are the same; with
`--beside` it plays the song on two more consoles in turn.

To build the core into something else, include `usf_core.cmake`, which lists the sources
(`USF_CORE_SOURCES`) and the include folders, or compile the seven files of the sound
processor and the four of `src/` yourself: `tools/build-wasm.sh` (Emscripten, to run under
Node) and `tools/build-android.sh` (the Android NDK, to run from a phone's shell) show every
flag it takes.

An emulator that is not optimized does not keep up with the console: build with `-O3`.
A little-endian host is assumed.

## What is in it

| | |
|---|---|
| `include/usf_core.h` | The whole of what a user of the library sees. |
| `src/n64_cpu.c` | The main processor, a VR4300 (MIPS III), as an interpreter. |
| `src/n64_bus.c` | The memory map and the devices a sound driver talks to. |
| `src/usf_core.c` | USF files put together into a console; consoles kept apart; states. |
| `src/rsp_host.c` | What stands between the console and its sound processor. |
| `third_party/rsp-cxd4` | The sound processor: cxd4's RSP interpreter, a git submodule, built as published. |
| `tools/` | The harness (`usf_trial.c`) and two scripts that build it. |
| `examples/` | A test tune: a library of 536 bytes and four songs laid over it. |

## How well it plays

Checked against Zophar's Domain's Nintendo 64 section, 148 sets, each of which is published
with a recording of every song:

- 143 of the 148 sets play as their recordings do (the same notes at the same time, the same
  tempo and pitch, compared by machine). Body Harvest, Mace: The Dark Age and Nintama Rantarou
  64 play something else than their recordings, and Rush 2: Extreme Racing USA runs its sound
  tasks and plays silence. Why is not found yet.
- Every song of the sets that play was then played through the library, 6,446 of them: all
  open, 22 never make a sound (untitled files of rips nobody tagged), and none of the others
  falls silent part way.
- Speed, as times real time, plain C with no vector code: about 13 for the usual song on a
  desktop (as WebAssembly under Node), and 1.9 to 8.9 on a fast core of a phone of 2016 (a
  Pixel, 64-bit ARM). The slowest are the rips whose game never idles.

It is an interpreter throughout. There is no recompiler and no high-level stand-in for the
audio microcode: every sound task is run instruction for instruction, which is what makes it
play whatever microcode a game brings, and what it costs.

## Where it came from

The main processor, the console's devices and the reading of USF files were written from the
VR4300's instruction set, the console's register map and the descriptions of the PSF and USF
formats. No emulator's source was copied or adapted.

The console's sound processor is not this project's: it is
[cxd4's RSP interpreter](https://github.com/mupen64plus/mupen64plus-rsp-cxd4) (Iconoclast's),
dedicated to the public domain under CC0, used as published and never changed.

## License

The library's own code is under the [MIT License](LICENSE): use it in your own projects, free
or commercial, changed or not, as long as the copyright notice and the license text go with
it.

What it is built with has terms of its own, given in full in
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md):

- The RSP interpreter is dedicated to the public domain (CC0 1.0 Universal).
- Three files beside it in its repository (`osal_dynamiclib*`) are under the GNU General Public
  License. They are not compiled, linked or needed, and nothing built from this project
  contains them.
- An optional translation header for ARM's NEON (`sse2neon`), used only by a build that asks
  for it, is under the MIT license.

Nintendo 64 is a trademark of Nintendo. This project is not associated with or endorsed by
Nintendo, and contains no code or data of Nintendo's.
