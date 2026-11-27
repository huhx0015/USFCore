/* SPDX-License-Identifier: MIT */
/*
 * The library's face (usf_core.h): USF files put together into a console, the consoles kept apart,
 * and the states a console can be put back to.
 *
 * A USF file is a PSF container (version 0x21) whose reserved area holds, each after the mark
 * "SR64", the cartridge's data and a save state of the console taken while the game plays its
 * music, both as chunks (length, where, bytes) so that only what the music needs is there. A song
 * of a set is a few bytes laid over its library's. The save state is laid out as Project64's
 * are: the registers of the processor and of every device, the address translation table, and
 * the memory. Read here from the format's description; see n64.h.
 */
#include "usf_core.h"

#include "n64.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR64 0x34365253u
#define STATE_ID 0x23D8A6C8u
#define STATE_HEADER 0x75Cu /* where the memory begins in a save state */
#define MAX_ROM (64u << 20)
#define MAX_RDRAM (8u << 20)

typedef struct {
    uint8_t *bytes;
    size_t size, capacity;
} buffer;

struct usf_core {
    /*
     * The console and the sound processor's registers while another console is switched in; the
     * one in use lives in the processors' own place (N64, and the RSP interpreter's variables).
     */
    n64_state machine;
    uint8_t rsp[N64_RSP_STATE_SIZE];
    int dead;                    /* the game has stopped playing: nothing more will come */
    uint32_t *beginning_memory;  /* the memory as the song began, which states are kept against */
    usf_core_state *beginning;
    char *tags[USF_CORE_MAX_FILES]; /* the song's, then its libraries', the nearest first */
    char tag_value[256];
    uint32_t files;
};

struct usf_core_state {
    size_t size;      /* of all of it */
    n64_state machine; /* its pointers are another moment's and are not used */
    uint8_t rsp[N64_RSP_STATE_SIZE];
    int dead;
    size_t pending;   /* stereo frames played and not handed over, which come first in `words` */
    size_t changed;   /* the words after them: the memory, as runs of what differs from the beginning */
    uint32_t words[];
};

/* The console the processors' own state is, or none. */
static usf_core *current;

static void enter(usf_core *console) {
    if (current == console) return;
    if (current) {
        current->machine = N64;
        usf_rsp_save(current->rsp);
    }
    N64 = console->machine;
    usf_rsp_load(console->rsp);
    usf_rsp_attach();
    current = console;
}

static uint32_t u32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t u64(const uint8_t *p) { return u32(p) | (uint64_t)u32(p + 4) << 32; }

static void say(char *error, size_t error_size, const char *message) {
    if (error && error_size) snprintf(error, error_size, "%s", message);
}

static int put(buffer *to, uint32_t at, const uint8_t *bytes, uint32_t length, uint32_t limit) {
    if ((uint64_t)at + length > limit) return 0;
    if (at + length > to->capacity) {
        size_t capacity = to->capacity ? to->capacity : 1u << 20;
        while (capacity < at + length) capacity *= 2;
        uint8_t *grown = realloc(to->bytes, capacity);
        if (!grown) return 0;
        memset(grown + to->capacity, 0, capacity - to->capacity);
        to->bytes = grown;
        to->capacity = capacity;
    }
    if (length) memcpy(to->bytes + at, bytes, length);
    if (at + length > to->size) to->size = at + length;
    return 1;
}

/* One section's chunks, after its mark. Returns where it ends, or NULL if it runs past the area. */
static const uint8_t *chunks(const uint8_t *at, const uint8_t *end, buffer *to, uint32_t limit) {
    for (;;) {
        if (end - at < 4) return NULL;
        uint32_t length = u32(at);
        at += 4;
        if (!length) return at;
        if (end - at < 4 || (size_t)(end - at - 4) < length) return NULL;
        if (!put(to, u32(at), at + 4, length, limit)) return NULL;
        at += 4 + length;
    }
}

/* Where a file's tags begin (after "[TAG]") and how long they are; 0 if it has none or is no PSF file. */
static size_t tags_of(const uint8_t *file, size_t size, const uint8_t **text) {
    if (size < 16 || memcmp(file, "PSF", 3) != 0) return 0;
    uint64_t at = (uint64_t)16 + u32(file + 4) + u32(file + 8);
    if (at + 5 > size || memcmp(file + at, "[TAG]", 5) != 0) return 0;
    *text = file + at + 5;
    return size - (size_t)at - 5;
}

static int same_letter(char a, char b) {
    if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
    return a == b;
}

/*
 * A tag's value among lines of `name=value`, without the spaces round it, into `value` (always
 * terminated). Names are compared without regard to case. 0 if the tag is not there or is empty.
 */
static int tag_in(const char *text, size_t size, const char *name, char *value, size_t value_size) {
    size_t length = strlen(name), at = 0;
    while (at < size) {
        size_t end = at;
        while (end < size && text[end] != '\n') end++;
        size_t from = at;
        while (from < end && (text[from] == ' ' || text[from] == '\t')) from++;
        size_t matched = 0;
        while (matched < length && from + matched < end && same_letter(text[from + matched], name[matched])) matched++;
        if (matched == length) {
            size_t equals = from + length;
            while (equals < end && (text[equals] == ' ' || text[equals] == '\t')) equals++;
            if (equals < end && text[equals] == '=') {
                size_t start = equals + 1, stop = end;
                while (start < stop && (text[start] == ' ' || text[start] == '\t')) start++;
                while (stop > start && (text[stop - 1] == ' ' || text[stop - 1] == '\t' || text[stop - 1] == '\r')) stop--;
                size_t n = stop - start;
                if (n >= value_size) n = value_size - 1;
                memcpy(value, text + start, n);
                value[n] = 0;
                return n > 0;
            }
        }
        at = end + 1;
    }
    if (value_size) value[0] = 0;
    return 0;
}

int usf_core_library_of(const uint8_t *file, size_t size, char *name, size_t name_size) {
    const uint8_t *text;
    size_t length = tags_of(file, size, &text);
    if (name_size) name[0] = 0;
    return length && tag_in((const char *)text, length, "_lib", name, name_size);
}

const char *usf_core_tag(usf_core *console, const char *name) {
    for (int i = 0; i < USF_CORE_MAX_FILES; i++) {
        if (console->tags[i] && tag_in(console->tags[i], strlen(console->tags[i]), name, console->tag_value, sizeof console->tag_value)) {
            return console->tag_value;
        }
    }
    return NULL;
}

/* Lays one file's cartridge data and save state over what is there, and keeps its tags. */
static const char *lay(const uint8_t *file, size_t size, buffer *rom, buffer *state, char **tag_text) {
    if (size < 16 || memcmp(file, "PSF", 3) != 0 || file[3] != 0x21) return "Not a Nintendo 64 music file";
    uint32_t reserved = u32(file + 4), program = u32(file + 8);
    if ((uint64_t)16 + reserved + program > size) return "A USF file is cut short";
    const uint8_t *at = file + 16, *end = at + reserved;
    /* The cartridge's section, or four bytes of nothing where a song has none; then the save state's. */
    if (end - at >= 4) {
        if (u32(at) == SR64) at = chunks(at + 4, end, rom, MAX_ROM);
        else at += 4;
        if (!at) return "A USF file's cartridge data is damaged";
    }
    if (end - at >= 4 && u32(at) == SR64 && !chunks(at + 4, end, state, STATE_HEADER + MAX_RDRAM + 0x2000)) {
        return "A USF file's save state is damaged";
    }
    const uint8_t *text;
    size_t length = tags_of(file, size, &text);
    if (length) {
        *tag_text = malloc(length + 1);
        if (!*tag_text) return "Out of memory";
        memcpy(*tag_text, text, length);
        (*tag_text)[length] = 0;
    }
    return NULL;
}

/* Runs the console until it has played `frames` frames, or has stopped playing for good. */
static void run_until(usf_core *console, size_t frames) {
    while (N64.out_frames < frames && !console->dead) {
        N64.out_wanted = frames;
        N64.stop = 0;
        n64_schedule();
        n64_run();
        /* Ten seconds of the console's time since its last sample, and nothing: it plays no more. */
        if (N64.out_frames < frames && N64.now >= N64.ev_stop) console->dead = 1;
    }
    N64.out_wanted = 0;
}

usf_core *usf_core_open(const usf_core_file *files, int count, char *error, size_t error_size) {
    say(error, error_size, "");
    if (count < 1 || count > USF_CORE_MAX_FILES) {
        say(error, error_size, "A song is one file and at most seven libraries");
        return NULL;
    }
    usf_core *console = calloc(1, sizeof *console);
    if (!console) {
        say(error, error_size, "Out of memory");
        return NULL;
    }
    console->files = (uint32_t)count;
    buffer rom = {0}, state = {0};
    const char *problem = NULL;
    /* The deepest library first, the song last, each laid over what is there. */
    for (int i = count - 1; i >= 0 && !problem; i--) {
        problem = lay(files[i].bytes, files[i].size, &rom, &state, &console->tags[i]);
    }

    /* The save state, whole: what no chunk filled is zero. */
    uint8_t zero = 0;
    uint32_t memory = 0;
    if (!problem && (state.size < STATE_HEADER || u32(state.bytes) != STATE_ID)) problem = "A USF song with no save state in it";
    if (!problem) {
        memory = u32(state.bytes + 4);
        if (memory != (4u << 20) && memory != (8u << 20)) problem = "A USF save state's memory is no console's";
    }
    if (!problem && !put(&state, STATE_HEADER + memory + 0x2000, &zero, 0, STATE_HEADER + MAX_RDRAM + 0x2000)) problem = "Out of memory";
    /* The cartridge, as whole words. */
    if (!problem && !put(&rom, (uint32_t)((rom.size + 3) & ~(size_t)3), &zero, 0, MAX_ROM + 8)) problem = "Out of memory";

    n64_state *m = &console->machine;
    if (!problem) {
        m->rdram = malloc(memory);
        console->beginning_memory = malloc(memory);
        if (!m->rdram || !console->beginning_memory) problem = "Out of memory";
    }
    if (problem) {
        say(error, error_size, problem);
        free(rom.bytes);
        free(state.bytes);
        usf_core_close(console);
        return NULL;
    }

    const uint8_t *s = state.bytes;
    m->pc = u32(s + 0x4C);
    m->npc = m->pc + 4;
    for (int i = 0; i < 32; i++) {
        m->gpr[i] = u64(s + 0x50 + 8 * i);
        m->fpr[i] = u64(s + 0x150 + 8 * i);
        m->cp0[i] = u32(s + 0x250 + 4 * i);
        const uint8_t *entry = s + 0x49C + 20 * i;
        m->tlb[i] = (n64_tlb_entry){u32(entry), u32(entry + 4), u32(entry + 8), u32(entry + 12), u32(entry + 16)};
    }
    m->fcr31 = u32(s + 0x2D0 + 4 * 31);
    m->hi = u64(s + 0x350);
    m->lo = u64(s + 0x358);
#define REGISTERS(to, at) for (size_t i = 0; i < sizeof(to) / 4; i++) (to)[i] = u32(s + (at) + 4 * i)
    REGISTERS(m->rdram_reg, 0x360);
    REGISTERS(m->sp, 0x388);
    REGISTERS(m->dpc, 0x3B0);
    REGISTERS(m->mi, 0x3D8);
    REGISTERS(m->vi, 0x3E8);
    REGISTERS(m->ai, 0x420);
    REGISTERS(m->pi, 0x438);
    REGISTERS(m->ri, 0x46C);
    REGISTERS(m->si, 0x48C);
#undef REGISTERS
    memcpy(m->pif, s + 0x71C, 64);
    m->rdram_size = memory;
    memcpy(m->rdram, s + STATE_HEADER, memory);
    memcpy(m->spmem, s + STATE_HEADER + memory, 0x2000);
    m->rom = (uint32_t *)rom.bytes; /* the console's from here on */
    m->rom_size = (uint32_t)rom.size;


    /*
     * A cartridge sold in Europe or Australia runs on a console whose clock is 2% faster, and so
     * is its music: by the country in the cartridge's header, which the save state carries
     * (its words in the host's order, so the byte at 0x3E is found at 0x3D). Played at the
     * American clock, Centre Court Tennis and Earthworm Jim 3D were 1.7% behind their published
     * recordings.
     */
    uint8_t country = s[0x08 + (0x3E ^ 3)];
    m->video_clock = country && strchr("DFHILPSUWXY", country) ? N64_PAL_CLOCK : N64_NTSC_CLOCK;
    m->sample_rate = m->video_clock / ((m->ai[4] & 0x3FFF) + 1);
    uint32_t until_field = u32(s + 0x48);
    free(state.bytes);

    m->enable_compare = usf_core_tag(console, "_enablecompare") != NULL;
    m->enable_fifo_full = usf_core_tag(console, "_enableFIFOfull") != NULL;

    /* Time begins now: the Count register where the state left it, the next field as far off as it says. */
    m->now = 0;
    m->count_offset = m->cp0[C0_COUNT];
    m->ev_vi = until_field ? until_field : 500000;
    m->vi_last = 0;
    m->ev_ai = N64_NEVER;
    m->ev_stop = N64_GIVE_UP;

    /*
     * A state saved while the console was playing a buffer, or had a second one waiting: the
     * interface is busy for as long as the state's length says, and its interrupt comes when
     * that is over. A game that waits for room before it goes on (San Francisco Rush 2049, saved
     * with the interface full) plays nothing without it.
     */
    if (m->ai[3] & 0x40000000u) {
        uint32_t frames = (m->ai[1] & 0x3FFF8u) / 4;
        uint64_t duration = (uint64_t)(frames ? frames : 1) * N64_COUNT_HZ / m->sample_rate;
        m->ai_busy = 1;
        m->ai_end0 = duration;
        m->ev_ai = m->ai_end0;
        if (m->ai[3] & 0x80000000u) {
            m->ai_queued = 1;
            m->ai_end1 = m->ai_end0 + duration;
        }
    }

    /* From here the console is the one in use, its sound processor's registers empty. */
    if (current) {
        current->machine = N64;
        usf_rsp_save(current->rsp);
    }
    usf_rsp_reset();
    N64 = console->machine;
    usf_rsp_attach();
    current = console;
    n64_set_compare(N64.cp0[C0_COMPARE]);
    n64_update_irq();

    /*
     * The rate is the game's to set, and a rip that starts its program from the first instruction
     * (Body Harvest's, a player of the game's sequences that hcs built) has not set it yet: the
     * console is run up to its first samples, which wait for the first call of usf_core_render,
     * or for ten seconds of its time.
     */
    run_until(console, 1);

    /* The song begins here, and everything kept of it later is kept against this. */
    memcpy(console->beginning_memory, N64.rdram, N64.rdram_size);
    console->beginning = usf_core_save(console);
    if (!console->beginning) {
        say(error, error_size, "Out of memory");
        usf_core_close(console);
        return NULL;
    }
    return console;
}

void usf_core_close(usf_core *console) {
    if (!console) return;
    if (current == console) {
        console->machine = N64;
        current = NULL;
    }
    free(console->machine.rdram);
    free(console->machine.rom);
    free(console->machine.out);
    free(console->beginning_memory);
    free(console->beginning);
    for (int i = 0; i < USF_CORE_MAX_FILES; i++) free(console->tags[i]);
    free(console);
}

uint32_t usf_core_sample_rate(usf_core *console) {
    enter(console);
    return N64.sample_rate;
}

size_t usf_core_render(usf_core *console, int16_t *out, size_t frames) {
    enter(console);
    run_until(console, frames);
    size_t got = N64.out_frames < frames ? N64.out_frames : frames;
    if (got) {
        memcpy(out, N64.out, got * 2 * sizeof(int16_t));
        memmove(N64.out, N64.out + got * 2, (N64.out_frames - got) * 2 * sizeof(int16_t));
        N64.out_frames -= got;
    }
    return got;
}

/*
 * The memory as runs of what differs from the beginning: how many words are the same, how many
 * then differ, and those words. Most of a console's memory is the game's program and its sound
 * samples, which never change, so a state comes to a fraction of the 4 or 8 MB. Written to `out`
 * if there is one; says how many words that is.
 */
static size_t difference(const uint32_t *now, const uint32_t *then, size_t words, uint32_t *out) {
    size_t at = 0, written = 0;
    while (at < words) {
        size_t differ = at;
        while (differ < words && now[differ] == then[differ]) differ++;
        /* What differs goes on until four words in a row are the same: a shorter gap costs less kept than told. */
        size_t end = differ;
        while (end < words) {
            if (now[end] != then[end]) {
                end++;
                continue;
            }
            size_t gap = end;
            while (gap < words && gap - end < 4 && now[gap] == then[gap]) gap++;
            if (gap - end >= 4 || gap == words) break;
            end = gap;
        }
        if (out) {
            out[written] = (uint32_t)(differ - at);
            out[written + 1] = (uint32_t)(end - differ);
            memcpy(out + written + 2, now + differ, (end - differ) * sizeof(uint32_t));
        }
        written += 2 + (end - differ);
        at = end;
    }
    return written;
}

usf_core_state *usf_core_save(usf_core *console) {
    enter(console);
    size_t words = N64.rdram_size / 4;
    size_t pending = N64.out_frames; /* a stereo frame is as large as a word */
    size_t changed = difference(N64.rdram, console->beginning_memory, words, NULL);
    size_t size = sizeof(usf_core_state) + (pending + changed) * sizeof(uint32_t);
    usf_core_state *state = malloc(size);
    if (!state) return NULL;
    state->size = size;
    state->machine = N64;
    usf_rsp_save(state->rsp);
    state->dead = console->dead;
    state->pending = pending;
    state->changed = changed;
    if (pending) memcpy(state->words, N64.out, pending * sizeof(uint32_t));
    difference(N64.rdram, console->beginning_memory, words, state->words + pending);
    return state;
}

void usf_core_load(usf_core *console, const usf_core_state *state) {
    enter(console);
    /* The memory and what was played are the console's own, wherever the state's pointers led. */
    uint32_t *rdram = N64.rdram, *rom = N64.rom;
    int16_t *out = N64.out;
    size_t capacity = N64.out_capacity;
    N64 = state->machine;
    N64.rdram = rdram;
    N64.rom = rom;
    N64.out = out;
    N64.out_capacity = capacity;
    usf_rsp_load(state->rsp);
    usf_rsp_attach();
    console->dead = state->dead;

    if (state->pending > N64.out_capacity) {
        int16_t *grown = realloc(N64.out, state->pending * 2 * sizeof(int16_t));
        if (grown) {
            N64.out = grown;
            N64.out_capacity = state->pending;
        }
    }
    N64.out_frames = state->pending <= N64.out_capacity ? state->pending : 0;
    if (N64.out_frames) memcpy(N64.out, state->words, N64.out_frames * sizeof(uint32_t));

    memcpy(N64.rdram, console->beginning_memory, N64.rdram_size);
    const uint32_t *run = state->words + state->pending, *end = run + state->changed;
    size_t at = 0, words = N64.rdram_size / 4;
    while (run + 2 <= end) {
        size_t skip = run[0], count = run[1];
        if (at + skip + count > words) break;
        memcpy(N64.rdram + at + skip, run + 2, count * sizeof(uint32_t));
        at += skip + count;
        run += 2 + count;
    }
}

size_t usf_core_state_size(const usf_core_state *state) { return state->size; }

void usf_core_state_free(usf_core_state *state) { free(state); }

void usf_core_restart(usf_core *console) { usf_core_load(console, console->beginning); }

void usf_core_get_report(usf_core *console, usf_core_report *report) {
    enter(console);
    report->instructions = N64.instructions;
    report->audio_tasks = N64.rsp_audio_tasks;
    report->other_tasks = N64.rsp_other_tasks;
    report->graphics_tasks = N64.gfx_tasks;
    report->waits = N64.idle_skips;
    report->exceptions = N64.exceptions;
    report->ticks = N64.now;
    report->files = console->files;
    report->compare_enabled = N64.enable_compare;
    report->fifo_full_enabled = N64.enable_fifo_full;
}
