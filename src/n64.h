/* SPDX-License-Identifier: MIT */
/*
 * A Nintendo 64, as much of it as playing a USF file takes: the main processor (n64_cpu.c), the
 * console's memory and devices (n64_bus.c), and the sound processor, which is cxd4's RSP
 * interpreter (CC0, built as published) driven by rsp_host.c. Nothing is drawn: a graphics task
 * is answered as done.
 *
 * Written from the processor's instruction set and the console's register map, and from the USF
 * format's description; no emulator's source was copied or adapted.
 *
 * The console in use is one variable, N64, and the sound processor keeps its registers in
 * variables of its own: usf_core.c switches consoles in and out of them.
 */
#ifndef USF_CORE_N64_H
#define USF_CORE_N64_H

#include <stddef.h>
#include <stdint.h>

/* The Count register runs at half the processor's clock, and an instruction is taken to cost two of its ticks. */
#define N64_COUNT_HZ 46875000u
#define N64_COUNT_PER_OP 2u
#define N64_NEVER UINT64_MAX
/* A game that has played nothing for this long (ten seconds of the console's time) plays no more. */
#define N64_GIVE_UP ((uint64_t)N64_COUNT_HZ * 10)

/* The video clock, which the audio interface divides its rate from: NTSC consoles', and PAL ones'. */
#define N64_NTSC_CLOCK 48681812u
#define N64_PAL_CLOCK 49656530u

/* MI_INTR's bits. */
#define N64_INT_SP 0x01u
#define N64_INT_SI 0x02u
#define N64_INT_AI 0x04u
#define N64_INT_VI 0x08u
#define N64_INT_PI 0x10u
#define N64_INT_DP 0x20u

enum {
    C0_INDEX, C0_RANDOM, C0_ENTRYLO0, C0_ENTRYLO1, C0_CONTEXT, C0_PAGEMASK, C0_WIRED, C0_R7,
    C0_BADVADDR, C0_COUNT, C0_ENTRYHI, C0_COMPARE, C0_STATUS, C0_CAUSE, C0_EPC, C0_PRID,
    C0_CONFIG, C0_LLADDR, C0_WATCHLO, C0_WATCHHI, C0_XCONTEXT, C0_ERROREPC = 30
};

typedef struct {
    uint32_t defined, mask, hi, lo0, lo1;
} n64_tlb_entry;

typedef struct {
    /* The main processor. */
    uint64_t gpr[32], hi, lo, fpr[32];
    uint32_t fcr31, pc, npc, cp0[32];
    uint32_t cur_pc;     /* the instruction being executed, for an exception's EPC */
    int cur_delay;       /* whether it stands in a branch's delay slot */
    int next_delay;      /* whether the next one does */
    int fault;           /* a load's address could not be translated: its result is not to be kept */
    int tlb_refill;
    int irq_check;       /* something an interrupt depends on changed */
    int ll;
    n64_tlb_entry tlb[32];
    /* Translations found, a 4 KB page each: the page's number and one (0 for none), and where it is. */
    uint32_t tlb_page[256], tlb_base[256];

    /* Memory: 32-bit words in the host's order, so a byte at address a is at a ^ 3. */
    uint32_t *rdram, rdram_size;
    uint32_t *rom, rom_size;
    uint32_t spmem[0x2000 / 4]; /* the sound processor's DMEM, then its IMEM */
    uint32_t rdram_reg[10], sp[10], dpc[10], mi[4], vi[14], ai[6], pi[13], ri[8], si[4];
    uint8_t pif[64];

    /* Time, in Count ticks since the song began, and what is due when. */
    uint64_t now, next_event, ev_vi, ev_compare, ev_ai, ev_stop;
    uint32_t count_offset; /* Count is now + count_offset */
    uint64_t vi_last;
    int ai_busy, ai_queued;
    uint64_t ai_end0, ai_end1;
    int enable_compare, enable_fifo_full;
    int stop;

    /* What the console has played and nobody has taken yet: stereo frames at sample_rate. */
    int16_t *out;
    size_t out_frames, out_capacity, out_wanted;
    uint32_t sample_rate;
    uint32_t video_clock; /* what the audio's rate is divided from: America's and Japan's consoles', or Europe's */

    /* Counted for whoever asks how hard the console works. */
    uint64_t instructions, rsp_audio_tasks, rsp_other_tasks, gfx_tasks, idle_skips, exceptions;
} n64_state;

extern n64_state N64;

void n64_run(void);
void n64_exception(unsigned code, unsigned coprocessor);
uint32_t n64_tlb_translate(uint32_t address, int write);
void n64_update_irq(void);
void n64_events(void);
void n64_schedule(void);
uint32_t n64_count(void);
void n64_set_compare(uint32_t value);

uint32_t n64_bus_read32(uint32_t physical);
void n64_bus_write32(uint32_t physical, uint32_t value);

/* rsp_host.c: the sound processor. */
#define N64_RSP_STATE_SIZE 2048 /* room for its registers, which rsp_host.c checks */
void usf_rsp_attach(void);            /* hands it the console's memory and registers as N64 has them */
void usf_rsp_run(void);               /* runs the task the game has set up until it halts */
void usf_rsp_reset(void);             /* its own registers, emptied */
void usf_rsp_save(uint8_t *state);    /* its own registers, into N64_RSP_STATE_SIZE bytes */
void usf_rsp_load(const uint8_t *state);

#endif
