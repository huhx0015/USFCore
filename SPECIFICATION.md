# usf-core: technical specification

What the library is, what it emulates and how, what it does that a console does not, and how it
was checked. It describes the source as it is; where the two disagree, the source is right and
this document is to be corrected.

Contents:

1. [Scope](#1-scope)
2. [The interface](#2-the-interface)
3. [The file format as it is read](#3-the-file-format-as-it-is-read)
4. [The machine](#4-the-machine)
5. [The main processor](#5-the-main-processor)
6. [Memory and devices](#6-memory-and-devices)
7. [The sound processor](#7-the-sound-processor)
8. [Time](#8-time)
9. [What a USF player does that a console does not](#9-what-a-usf-player-does-that-a-console-does-not)
10. [Output and the end of a song](#10-output-and-the-end-of-a-song)
11. [States](#11-states)
12. [Several consoles, one at a time](#12-several-consoles-one-at-a-time)
13. [The same samples everywhere](#13-the-same-samples-everywhere)
14. [Building](#14-building)
15. [How it was checked](#15-how-it-was-checked)
16. [Speed and size](#16-speed-and-size)
17. [What it does not do](#17-what-it-does-not-do)
18. [Where the code came from](#18-where-the-code-came-from)

## 1. Scope

The library plays Nintendo 64 music in the USF format. A USF file holds no recorded sound: it
holds the console as it stood while a game played its music, and the game's own sound program
goes on making that music when the console is run. So the library is a Nintendo 64, as much of
one as a game's sound code touches:

- the main processor, a VR4300, with its system and floating-point coprocessors;
- the console's memory and the devices a sound driver talks to;
- the sound processor (the RSP), which mixes the samples.

Nothing is drawn, no controller is plugged in, and nothing is saved. What comes out is 16-bit
stereo sound at the rate the game plays it.

What a song is called, how long it lasts, how it fades and how loud it is are not the library's
business. It hands a player the song's tags and leaves those decisions to it, as it leaves
bringing the game's sample rate to the player's.

## 2. The interface

Everything a user of the library sees is `include/usf_core.h`.

| Function | What it does |
|---|---|
| `usf_core_open(files, count, error, error_size)` | Puts a song and its libraries together into a console and runs it up to its first samples. `files[0]` is the song, `files[1]` the library its `_lib` tag names, `files[2]` the one that library names, and so on, eight at most. The bytes are not kept. `NULL` and a message in `error` if they are no USF song. |
| `usf_core_close(console)` | Lets the console go. |
| `usf_core_library_of(file, size, name, name_size)` | The library a file names in its `_lib` tag; 0 if it names none. For finding the files to open. |
| `usf_core_sample_rate(console)` | The rate of what the next `usf_core_render` gives, in Hz. The game sets it and may change it. |
| `usf_core_render(console, out, frames)` | Up to `frames` stereo frames into `out`; says how many. Fewer than asked for where the rate is about to change, or where the game has stopped playing: nothing, then, for good. |
| `usf_core_tag(console, name)` | A tag's value in the song's tags, then its libraries', or `NULL`. Names are compared whatever their case. |
| `usf_core_save(console)` | The console as it is now, what it has played and not handed over included. `NULL` if out of memory. |
| `usf_core_load(console, state)` | Puts the console back as it was when `state`, which must be this console's, was kept. |
| `usf_core_state_size(state)` | How many bytes a state takes. |
| `usf_core_state_free(state)` | Lets a state go. |
| `usf_core_restart(console)` | The song from its beginning again, as `usf_core_open` left it. |
| `usf_core_get_report(console, report)` | What the console has done since the song was opened: instructions run, sound tasks, waits, exceptions, the console's clock. |

The library allocates with `malloc` and reads no file, starts no thread and keeps no global
resource but the processors' own state (section 12).

## 3. The file format as it is read

### The container

A USF file is a PSF file whose version byte is `0x21`:

| Offset | Size | |
|---|---|---|
| 0 | 3 | `PSF` |
| 3 | 1 | `0x21` |
| 4 | 4 | the length of the reserved area, *R* |
| 8 | 4 | the length of the program area, *P* (nothing of a USF file is in it) |
| 12 | 4 | a checksum of the program area, not looked at |
| 16 | *R* | the reserved area: everything a USF file is |
| 16 + *R* | *P* | the program area |
| 16 + *R* + *P* | | `[TAG]` and the tags, if there are any |

Numbers are little-endian.

### The reserved area

Two sections, each begun by the mark `SR64` (`0x34365253`):

1. the cartridge's data, or four bytes of nothing where a file has none (a song laid over a
   library usually has none);
2. a save state of the console.

A section is a run of chunks: a length, the place the bytes belong, and the bytes. A length of
zero ends the section. So only what the music needs is in a file: a cartridge of 32 MB comes
as the megabyte or two its sound program reads, and what no chunk fills is zero.

The cartridge may be 64 MB at most. The save state is its header, the console's memory and the
sound processor's two memories.

### A song and its libraries

`usf_core_open` lays the files one over another from the last to the first: the deepest
library, then the one that names it, and the song last. Each file's chunks overwrite what is
there. A library may name a library of its own, eight files in all at most.

Finding the files is the caller's. The library named is a file name beside the song; sets
exist that name theirs in other letters than the file has, and one that leaves the name's
ending out.

### The save state

Laid out as Project64's save states are. Offsets in bytes; numbers little-endian, and the
memory as 32-bit words in that order:

| Offset | |
|---|---|
| `0x000` | the mark `0x23D8A6C8` |
| `0x004` | the size of the console's memory: 4 MB or 8 MB, nothing else |
| `0x008` | the cartridge's header, 64 bytes, kept as words like the memory; the country of its release is its byte `0x3E`, which is therefore found at `0x3D` |
| `0x048` | how long until the next field of the picture, in ticks of the Count register |
| `0x04C` | the program counter |
| `0x050` | the 32 general registers, 64 bits each |
| `0x150` | the 32 floating-point registers, 64 bits each |
| `0x250` | the 32 registers of the system coprocessor |
| `0x2D0` | the 32 floating-point control registers; the last is the one in use |
| `0x350`, `0x358` | HI and LO |
| `0x360` | the memory's own registers (10) |
| `0x388` | the sound processor's registers (10) |
| `0x3B0` | the display processor's registers (10) |
| `0x3D8` | the interrupt controller's registers (4) |
| `0x3E8` | the video interface's registers (14) |
| `0x420` | the audio interface's registers (6) |
| `0x438` | the cartridge port's registers (13) |
| `0x46C` | the memory interface's registers (8) |
| `0x48C` | the controller port's registers (4) |
| `0x49C` | the address translation table: 32 entries of five words (in use, page mask, EntryHi, EntryLo0, EntryLo1) |
| `0x71C` | the controller port's memory, 64 bytes |
| `0x75C` | the console's memory |
| after the memory | the sound processor's data memory and instruction memory, 4 KB each |

### Tags

Lines of `name=value` after `[TAG]`. The library reads three for itself:

- `_lib`: the library a file is laid over;
- `_enablecompare`: let the Compare interrupt through (section 9);
- `_enableFIFOfull`: let the audio interface say it is full (section 9).

The two switches are looked for in the song and in every library under it. All other tags are
the player's, through `usf_core_tag`.

## 4. The machine

One structure, `n64_state` (`src/n64.h`), is the console: the main processor's registers, the
translation table, pointers to the memory and the cartridge, every device's registers, the
clock and what is due when, and the samples played and not yet taken. The console in use is
one variable of that type, `N64`, which the processor and the devices work on directly.

| Part | File | What it is |
|---|---|---|
| Main processor | `src/n64_cpu.c` | A VR4300 as an interpreter |
| Memory and devices | `src/n64_bus.c` | The memory map, interrupts, events and the devices' registers |
| Sound processor | `third_party/rsp-cxd4`, `src/rsp_host.c` | cxd4's RSP interpreter and what hosts it |
| Files, consoles, states | `src/usf_core.c` | The interface of section 2 |

## 5. The main processor

A VR4300 (MIPS III), interpreted an instruction at a time. Registers are 64 bits wide;
addresses are 32.

### Instructions

Every instruction of the user set that a game's code runs:

- arithmetic and logic on 32 and 64 bits, with the shifts of both widths;
- multiplication and division on 32 and 64 bits (`MULT`, `MULTU`, `DIV`, `DIVU`, `DMULT`,
  `DMULTU`, `DDIV`, `DDIVU`), with the results a processor gives for a division by zero and
  for the one division that overflows;
- loads and stores of 8, 16, 32 and 64 bits, the unaligned ones (`LWL`, `LWR`, `LDL`, `LDR`,
  `SWL`, `SWR`, `SDL`, `SDR`), and `LL`, `LLD`, `SC`, `SCD`;
- branches and jumps with their delay slots, the "likely" branches, which skip the delay slot
  when not taken, and the linking ones;
- `SYSCALL` and the traps that compare two registers (`TGE`, `TGEU`, `TLT`, `TLTU`, `TEQ`,
  `TNE`), which raise their exceptions; `BREAK`, which does not (section 9);
- `SYNC` and `CACHE`, which do nothing.

Overflow exceptions are not raised: `ADD` is `ADDU`.

### The system coprocessor

- Exceptions go to `0x80000180`, or to `0x80000000` for a translation that no entry of the
  table answers. EPC and the branch-delay bit are set unless an exception is being handled
  already.
- Interrupts are looked for whenever something they depend on changes: Status, Cause, a
  device's interrupt, the interrupt mask.
- Count is the console's clock plus an offset (section 8). Compare is an event on that clock.
- The translation table has 32 entries, with page masks, the address space's number and
  global entries; `TLBR`, `TLBWI`, `TLBWR` and `TLBP` work on it. Random runs with the clock.
- `ERET` returns from an exception or an error.

### Addresses

`0x80000000` to `0xBFFFFFFF` (KSEG0 and KSEG1) are the physical memory as it is. Everything
else goes through the translation table. A translation found is kept by its 4 KB page in a
table of 256, so that a game whose code runs behind the table is not looked up entry by entry
at every instruction; the kept translations are forgotten whenever the table changes or the
address space's number does.

A load from where the table maps nothing takes the exception a console takes, and its result
is not kept. A store there does not (section 9).

### Floating point

Single and double precision: the four operations, square root, absolute value, negation, the
conversions between the formats and to and from 32- and 64-bit integers with each rounding,
and every comparison. With Status.FR clear a double is a pair of registers. The host's own
arithmetic is used; floating-point exceptions are not raised. A program that uses the
coprocessor while it is switched off takes the exception the system answers by switching it on.

### Waiting

A branch to itself over an empty delay slot is a program waiting for an interrupt: time passes
to the next event at once. Many rips' idle loops are of this shape, and it is most of what
makes them cheap to run. Rips whose game waits in another way are run instruction for
instruction through the wait (section 16).

## 6. Memory and devices

The console's memory, the cartridge and the sound processor's memories are arrays of 32-bit
words in the host's order, so the byte at address *a* is at *a* XOR 3: a little-endian host is
assumed.

| Physical address | |
|---|---|
| `0x00000000` | the memory, 4 or 8 MB |
| `0x03F00000` | the memory's own registers |
| `0x04000000` | the sound processor's data memory and, 4 KB on, its instruction memory |
| `0x04040000` | the sound processor's registers; its program counter at `0x04080000` |
| `0x04100000` | the display processor's registers |
| `0x04300000` | MI, the interrupt controller |
| `0x04400000` | VI, the video interface |
| `0x04500000` | AI, the audio interface |
| `0x04600000` | PI, the cartridge port |
| `0x04700000` | RI, the memory interface |
| `0x04800000` | SI, the controller port |
| `0x10000000` | the cartridge |
| `0x1FC007C0` | the controller port's memory, 64 bytes |

- **MI** keeps which devices ask for an interrupt and which are let through; the processor's
  interrupt line follows the two.
- **VI** draws nothing but keeps time: an interrupt every field, a field being as long as the
  game set it (the number of half lines, 1,500 ticks each). The line the beam is on, when read,
  follows from the time since the field began.
- **AI** is where the music comes out. Writing a length hands over a buffer in the console's
  memory: it is copied out at once as stereo frames and takes its time on the console's clock.
  One buffer plays and one may wait behind it; the interrupt comes when a buffer ends. The
  sample rate is the video clock divided by the rate register plus one.
- **PI** copies from the cartridge into memory and raises its interrupt. Nothing is written to
  a cartridge.
- **SI** answers every channel with "nothing here": no controller, no memory chip.
- **RI** and the memory's and the display processor's registers keep what is written to them.
- **SP** is the sound processor's side: its status bits, its two copies between memory and its
  own memories, its semaphore, and the start of a task (section 7).

## 7. The sound processor

The RSP is cxd4's interpreter (Iconoclast's), built as published: `su.c` and the five files of
`vu/`. It runs a task's microcode instruction for instruction until the task halts itself.
There is no high-level stand-in for any microcode: its configuration is all zero, so no task
is handed elsewhere.

When the game clears the processor's halt bit:

- a graphics task (type 1) is answered as done: the bits a system reads as "finished" are set
  and the interrupts it waits for are raised. Nothing is drawn;
- any other task is run to its end on the spot. In the console's time a task takes no time.

`src/rsp_host.c` is what that interpreter's own plug-in glue (`module.c`, which is not built)
would be to an emulator. It hands the interpreter the console's memory and registers, and it
does what that glue does around a task:

- **The count of status reads is each task's own.** The interpreter counts how often a task
  reads the processor's status register and halts one that has read it 32,767 times, as
  waiting for the main processor without end. Before every task those counts are set to
  nothing. Left to run on from task to task, and from song to song, they halted a task that
  was doing nothing wrong every 65,536 reads, after which the game waited for a task that
  never ended and played no more: after about nine minutes of music with one microcode, and
  never within a single song.

The interpreter keeps its registers (scalar, vector, the accumulator and the vector flags) in
variables of its own. They are emptied when a song is opened and kept apart for each console
(section 12).

## 8. Time

One clock runs: `now`, in ticks of the Count register, 46,875,000 a second (half the
processor's clock). An instruction costs two ticks. Four things are due at times on that clock:
the next field (VI), Compare, the end of the audio buffer being played, and giving up (section
10). The interpreter looks for what is due only when the clock reaches the earliest of them.

Two video clocks exist, from which the audio interface divides its rate: 48,681,812 Hz in
consoles sold in the Americas and Japan, 49,656,530 Hz in those sold in Europe and Australia.
Which one a song runs on follows from the country in the cartridge's header, which the save
state carries: a cartridge whose country letter is one of `D F H I L P S U W X Y` is PAL.
Played at the other clock, two European games were 1.7% slower than their published recordings.

## 9. What a USF player does that a console does not

A USF file is made to be played by a player, not by a console, and plays right only where the
library does what those players do. Each of these was learnt from a set that went wrong.

- **`BREAK` is no exception.** A rip puts it where the game's sound thread waited for the next
  frame. It means: let time pass until the next field of the picture begins, then carry on.
  What else comes due on the way (the audio interface running dry) happens at its time and
  wakes nothing. Woken by that too, the loop ran twice a field and handed over buffers the
  sound processor had not filled.
- **The audio interface's length reads as nothing left.** Games size each field's buffer by
  it. Answered with nothing, Super Mario 64 makes 560 frames every field, which is the tempo
  of its published recording to a tenth of a second over three minutes; told what was really
  left, it was a third of a second ahead after two.
- **A third buffer is played all the same.** Handed over while one plays and one waits, a
  console would drop it. It is played, and the console's clock is left as it is.
- **`_enablecompare` and `_enableFIFOfull`.** Without the first the Compare interrupt never
  comes; without the second the audio interface never says it is full. A rip that needs either
  says so in its tags.
- **A state may have been saved with the audio interface busy or full.** It starts so, and
  the interrupt comes when the length the state gives has played. A game that waits for room
  plays nothing otherwise.
- **A rip may start its program from the first instruction,** with no sample rate set yet. The
  console is run to its first samples before the rate is said: that is why `usf_core_open`
  runs the console.
- **A store to where the translation table maps nothing does not happen, and that is all.** A
  console takes an exception; the players these rips were made with do not, and a rip seldom
  has the exception's handler. One game's rips keep the game's main thread, which stores
  through a pointer that is nothing; with the exception taken, the processor ran off through
  what is no program and the sound stopped for good half a minute in.
- **A cartridge of Europe's runs on Europe's clock** (section 8).

## 10. Output and the end of a song

What the game hands the audio interface is the output: 16-bit stereo frames at the game's
rate, 22,047 to 44,099 Hz in the sets looked at. Nothing is resampled, filtered or made louder.

`usf_core_render` runs the console until it has the frames asked for. A game that has played
nothing for ten seconds of the console's time since its last sample plays no more: the call
returns what there is, and every call after it returns nothing. A rip whose program has run
off and takes exception after exception also runs out those ten seconds, time passing with
each, and does not hang.

A song that loops never ends. Stopping it after its tagged length, fading it, and ending it
after some seconds of silence are the player's to do.

## 11. States

`usf_core_save` keeps the console as it is: the whole of `n64_state`, the sound processor's
registers, whether the game has stopped playing, the frames played and not yet handed over,
and the memory.

The memory is kept as what differs from the song's beginning: runs of "this many words are the
same, this many then differ, and here they are". A gap of fewer than four equal words between
two runs is kept with them, as it costs less kept than told. Most of a console's 4 or 8 MB is
the game's program and its sound samples, which never change, so a state is 60 to 250 KB in
the sets looked at.

`usf_core_load` puts all of it back. A song played on from a state gives the samples it gave
the first time, to the sample. `usf_core_restart` is the state kept when the song was opened.

A state belongs to the console it was kept from, and lasts as long as that console. It is not
a format: its layout follows the build.

## 12. Several consoles, one at a time

The processors keep their working state in one place: `N64`, and the interpreter's own
variables. A console that is not in use holds a copy of both; `usf_core.c` switches a console
in whenever a call is for another than the one in use.

So any number of consoles may be open and used in turn, and each plays what it would play
alone, whatever was played before or beside it. But the library is not thread-safe as a whole:
never two calls at once, whatever consoles they are for. A player that decodes on several
threads holds one lock through every call.

## 13. The same samples everywhere

A song renders the same samples every time, and the same on every platform tried: a 64-bit ARM
build and a WebAssembly build gave three songs byte for byte alike, and so did a WebAssembly
build with vector instructions against one without.

Nothing in the library reads a clock, a random number or an uninitialized value. The
floating-point coprocessor uses the host's IEEE arithmetic in the default rounding mode.

## 14. Building

Eleven C files: `src/n64_cpu.c`, `src/n64_bus.c`, `src/rsp_host.c`, `src/usf_core.c`, and from
the sound processor's repository `su.c`, `vu/vu.c`, `vu/add.c`, `vu/divide.c`, `vu/logical.c`,
`vu/multiply.c`, `vu/select.c`. Include folders: `include/`, `src/` and the sound processor's.
`usf_core.cmake` lists all of it; `CMakeLists.txt` builds a library and the harness.

- C99 with `__builtin_expect`: Clang and GCC. The sound processor's files warn a good deal
  under a strict compiler and are built with warnings off; this project's own are held to
  `-Wall -Wextra -Werror` where RetroTunes builds them.
- `-O3`. Unoptimized, it does not keep up with the console.
- A little-endian host (section 6).
- The sound processor's files that must **not** be built: `module.c` (its own host, which
  `src/rsp_host.c` replaces) and `osal_dynamiclib.h`, `osal_dynamiclib_unix.c` and
  `osal_dynamiclib_win32.c` (under the GPL, and of no use here).

Switches:

| Definition | |
|---|---|
| `ARCH_MIN_SSE2` | The sound processor's vector code, written for SSE2. On x86-64 with `-msse2`; in WebAssembly with `-msse2 -msimd128`, through Emscripten's headers. The same samples, up to twice as fast. |
| `USE_SSE2NEON`, with `-D__ARM_NEON__=1 -include src/rsp_neon.h` | The same code on ARM, through the translation header the sound processor's repository carries (`sse2neon`, MIT). `src/rsp_neon.h` adds the one function that header lacks. 7 to 17% faster on a phone of 2016. RetroTunes ships plain C on ARM. |
| `USF_TRACE=<seconds>` | For looking into a rip that goes wrong: from that second of the console's time on, every read and write of a device's register goes to `stderr` with the instruction that made it, and the last 200 instructions before the processor first runs in the devices' space. Never in a build that ships. |

## 15. How it was checked

Nobody listened to 148 sets. Three things stand in for that.

**Against published recordings.** Zophar's Domain publishes a recording of every song beside
each set. A tool compared what the library plays with the recording by which notes sound when
(a chromagram, a tenth of a second a frame): how alike the two are at the delay that fits
best, whether that delay is the same at the start as later (the tempo), and whether a shift in
pitch fits better. Of each of the 148 sets, the first song its tags say lasts a minute, 45
seconds of it:

- 143 sets play as their recordings do, none drifting;
- Body Harvest, Mace: The Dark Age and Nintama Rantarou 64 play something other than their
  recordings. All three are rips of one kind (a player program started from the console's
  reset) and each also drifts by 2%;
- Rush 2: Extreme Racing USA runs its sound tasks and plays silence;
- one set has no USF download.

**Every song, one after another.** The first 40 seconds of each of 6,446 songs were played
through the library in a few long-lived processes, a line written for each: whether it opened,
how loud each second was, whether it ended. Every one opened; 22 never made a sound; none of
the others went silent while playing. Playing many songs in one process is what found the
count of status reads (section 7): no song shows it alone.

**A test tune.** `examples/` holds a library of 536 bytes, a save state whose hand-assembled
MIPS program of 58 instructions plays a square wave through the audio interface and waits with
`BREAK`, and four songs that each lay a word over it. Two are a scale and an arpeggio, whose
pitches a test can measure. The third gives the sound processor a task that reads the status
register 400 times before every field's sound and waits for ever if the task is halted short:
the regression test of the count of status reads. The fourth stores a word at address nothing
before every field's sound: the regression test of the store that must not fault.

The harness adds two checks of its own. `usf_trial --states` keeps the console's state every
ten seconds, plays on from each and from the beginning again, and holds every run to the same
samples. `usf_trial --beside` plays a song on two more consoles in turn and holds each to what
the song played alone.

RetroTunes runs 22 tests of its player over the library on Android devices, and the same 22
on the iOS simulator.

## 16. Speed and size

A game's own code is light: about 3 million instructions a second of music where the rip
idles. The cost is the sound processor, run instruction for instruction, about 60 tasks a
second. Some 24 of the 148 rips never idle in a way the interpreter knows for waiting (15 to
34 million instructions a second), and those are the slow ones.

Times real time, one song at a time:

| Where | Usual | Slowest sets |
|---|---|---|
| A desktop, WebAssembly under Node, plain C | about 13 | 4 to 6 |
| The same with vector instructions | up to twice that | |
| A phone of 2016 (Pixel, 64-bit ARM), plain C, a fast core | 4 to 9 | 1.9 to 2.8 |
| The same, a slow core | 3 to 6 | 1.3 to 1.9 |

So every set found keeps up on that phone, the worst with a fast core about half busy; playing
in an app, the heaviest moments of the heaviest songs took nine tenths of a core.

Going forwards in a song is running the console, at those speeds. Going back is a state
(section 11).

Built: 93 KB as WebAssembly with the harness; 63 to 72 KB as a stripped shared library on
Android. A console takes its memory (4 or 8 MB) twice, the second being the beginning that
states are kept against, and the cartridge's data.

## 17. What it does not do

- Draw. A graphics task is answered as done.
- Recompile. Both processors are interpreters.
- Stand in for the audio microcode at a higher level. Every task is run as the game wrote it.
- Know when a song ends, loop, fade or resample (section 1).
- Run on a big-endian host.
- Run two calls at once (section 12).
- Play the four sets of section 15 as their recordings play.
- Find a song's libraries. The caller hands them over.

## 18. Where the code came from

`src/` and `include/` were written for RetroTunes from the VR4300's instruction set, the
console's register map, and the descriptions of the PSF container (Neill Corlett's) and of the
USF format (hcs's). The save state's layout is Project64's, as the format has it; it is a
layout, and no code of Project64's is here. No emulator's source was copied or adapted: not
Project64's, not Mupen64Plus's, not lazyusf's.

The sound processor is another project's, used as published and never changed:
mupen64plus-rsp-cxd4 at commit `2a4a30094fdb9f593157cfec978c6560212752fd`, under CC0.
`THIRD_PARTY_NOTICES.md` gives its terms and those of everything beside it in its repository.
