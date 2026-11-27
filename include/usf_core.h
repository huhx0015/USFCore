/* SPDX-License-Identifier: MIT */
/*
 * A Nintendo 64, as much of it as playing a USF file takes: the music a game's own sound program
 * makes, run on an emulated console.
 *
 * A USF file (the PSF family's member 0x21) is a save state of the console taken while a game
 * plays its music, with as much of the cartridge as the music needs. A song of a set is a few
 * bytes (a `.miniusf`) laid over a library (a `.usflib`), which its `_lib` tag names; a library
 * may name another. This library puts them together, runs the console and hands back what it
 * plays, at the rate the game plays it. Nothing is drawn.
 *
 * Not thread-safe as a whole: the emulated processors keep their working state in one place, and
 * a console is switched in when it is used. Any number of consoles may be open and used in turn,
 * but never two calls at once, whatever consoles they are for.
 */
#ifndef USF_CORE_H
#define USF_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A song and the libraries under it: a song may name a library, which may name another. */
#define USF_CORE_MAX_FILES 8

typedef struct {
    const uint8_t *bytes;
    size_t size;
} usf_core_file;

/* One console, playing one song. */
typedef struct usf_core usf_core;

/* The console as it was at some moment of a song. */
typedef struct usf_core_state usf_core_state;

/*
 * Opens a song: `files[0]` is the song, `files[1]` the library its `_lib` tag names, `files[2]`
 * the library that one names, and so on; a song whole in itself is alone. They are laid one over
 * another from the last to the first. The bytes are not kept: they may be freed on return.
 *
 * The console is run up to the first samples it plays (a rip may begin before the game has set
 * its sample rate), which wait for the first usf_core_render.
 *
 * Returns NULL where the files are no USF song; why is then in `error` (always terminated).
 */
usf_core *usf_core_open(const usf_core_file *files, int count, char *error, size_t error_size);

void usf_core_close(usf_core *console);

/* The library a file names (its `_lib` tag) into `name` (always terminated); 0 if it names none. */
int usf_core_library_of(const uint8_t *file, size_t size, char *name, size_t name_size);

/*
 * The rate the console plays at, which the game sets: 22,047, 32,006, 44,099 Hz or thereabouts.
 * A game may change it as it plays; it is the rate of what the next usf_core_render gives.
 */
uint32_t usf_core_sample_rate(usf_core *console);

/*
 * Renders up to `frames` stereo frames (two samples each) at the console's rate and says how
 * many. Fewer than asked for where the rate changes before the next one, or where the game has
 * stopped playing (ten seconds of the console's time without a sample): nothing, then, for good.
 */
size_t usf_core_render(usf_core *console, int16_t *out, size_t frames);

/*
 * A tag's value in the song's own tags, then its libraries', or NULL: `title`, `length`,
 * `volume`. The answer lasts until the next call for the same console.
 */
const char *usf_core_tag(usf_core *console, const char *name);

/*
 * The console as it is now, to come back to later: what it has played and not handed over yet
 * included. Only what has changed since the song began is kept, so a state is far smaller than
 * the console's memory (4 or 8 MB); usf_core_state_size says how large. NULL if out of memory.
 */
usf_core_state *usf_core_save(usf_core *console);

/* Puts the console back as it was when `state`, which must be this console's, was kept. */
void usf_core_load(usf_core *console, const usf_core_state *state);

size_t usf_core_state_size(const usf_core_state *state);

void usf_core_state_free(usf_core_state *state);

/* The song from its beginning again: the console as usf_core_open left it. */
void usf_core_restart(usf_core *console);

/* What the console has done since the song was opened, for whoever wants to know how hard it works. */
typedef struct {
    uint64_t instructions;     /* of the main processor */
    uint64_t audio_tasks;      /* of the sound processor, each run instruction for instruction */
    uint64_t other_tasks;
    uint64_t graphics_tasks;   /* answered as done, nothing drawn */
    uint64_t waits;            /* times the processor had nothing to do and time was let pass */
    uint64_t exceptions;
    uint64_t ticks;            /* of the console's clock, 46,875,000 a second */
    uint32_t files;
    int compare_enabled;       /* the rip's `_enablecompare` */
    int fifo_full_enabled;     /* the rip's `_enableFIFOfull` */
} usf_core_report;

void usf_core_get_report(usf_core *console, usf_core_report *report);

#ifdef __cplusplus
}
#endif

#endif
