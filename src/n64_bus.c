/* SPDX-License-Identifier: MIT */
/*
 * The Nintendo 64's memory map and the devices a game's sound code talks to: the interrupt
 * controller (MI), the video timer (VI, which paces the game though nothing is drawn), the audio
 * output (AI, where the music comes out), the cartridge and controller ports (PI, SI) and the
 * sound processor's registers (SP). Written for RetroTunes from the console's register map; see
 * n64.h.
 */
#include "n64.h"

#include <stdlib.h>
#include <string.h>
#ifdef USF_TRACE
#include <stdio.h>
#endif

/* --- interrupts and events ------------------------------------------------------------------- */

void n64_update_irq(void) {
    if (N64.mi[2] & N64.mi[3] & 0x3F) N64.cp0[C0_CAUSE] |= 0x400u;
    else N64.cp0[C0_CAUSE] &= ~0x400u;
    N64.irq_check = 1;
}

static void raise_irq(uint32_t bit) {
    N64.mi[2] |= bit;
    n64_update_irq();
}

static void clear_irq(uint32_t bit) {
    N64.mi[2] &= ~bit;
    n64_update_irq();
}

void n64_schedule(void) {
    uint64_t next = N64.ev_vi;
    if (N64.enable_compare && N64.ev_compare < next) next = N64.ev_compare;
    if (N64.ev_ai < next) next = N64.ev_ai;
    if (N64.ev_stop < next) next = N64.ev_stop;
    N64.next_event = next;
}

static uint64_t vi_interval(void) {
    uint32_t lines = N64.vi[6] & 0x3FF; /* VI_V_SYNC: half lines a field, less one */
    return lines ? (uint64_t)(lines + 1) * 1500 : 500000;
}

void n64_events(void) {
    if (N64.now >= N64.ev_vi) {
        N64.vi_last = N64.ev_vi;
        N64.ev_vi += vi_interval();
        if (N64.ev_vi <= N64.now) N64.ev_vi = N64.now + vi_interval();
        raise_irq(N64_INT_VI);
    }
    if (N64.now >= N64.ev_compare) {
        N64.ev_compare += 0x100000000ull;
        if (N64.enable_compare) {
            N64.cp0[C0_CAUSE] |= 0x8000u;
            N64.irq_check = 1;
        }
    }
    if (N64.now >= N64.ev_ai) {
        if (N64.ai_queued) {
            N64.ai_queued = 0;
            N64.ai_end0 = N64.ai_end1;
            N64.ev_ai = N64.ai_end0;
        } else {
            N64.ai_busy = 0;
            N64.ev_ai = N64_NEVER;
        }
        raise_irq(N64_INT_AI);
    }
    if (N64.now >= N64.ev_stop) N64.stop = 1;
    n64_schedule();
}

/* --- the audio output ------------------------------------------------------------------------- */

static uint32_t ai_frequency(void) {
    uint32_t rate = N64.video_clock / ((N64.ai[4] & 0x3FFF) + 1);
    return rate < 4000 ? 4000 : rate;
}

/* The game hands over a buffer of samples: it is played at once, and takes its time on the console's clock. */
static void ai_play(uint32_t length) {
    length &= 0x3FFF8u;
    N64.ai[1] = length;
    if (!length) return;
    uint32_t frames = length / 4, address = N64.ai[0] & 0x00FFFFF8u;
    if (address + length > N64.rdram_size) return;
    N64.sample_rate = ai_frequency();
    if (N64.out_frames + frames > N64.out_capacity) {
        size_t capacity = (N64.out_frames + frames) * 2;
        int16_t *grown = realloc(N64.out, capacity * 2 * sizeof(int16_t));
        if (!grown) return; /* out of memory: the buffer is not heard */
        N64.out = grown;
        N64.out_capacity = capacity;
    }
    const uint32_t *words = N64.rdram + (address >> 2);
    int16_t *out = N64.out + N64.out_frames * 2;
    for (uint32_t i = 0; i < frames; i++) {
        out[2 * i] = (int16_t)(words[i] >> 16);
        out[2 * i + 1] = (int16_t)words[i];
    }
    N64.out_frames += frames;
    if (N64.out_wanted && N64.out_frames >= N64.out_wanted) N64.stop = 1;
    N64.ev_stop = N64.now + N64_GIVE_UP;

    uint64_t duration = (uint64_t)frames * N64_COUNT_HZ / N64.sample_rate;
    if (!N64.ai_busy) {
        N64.ai_busy = 1;
        N64.ai_end0 = N64.now + duration;
        N64.ev_ai = N64.ai_end0;
    } else if (!N64.ai_queued) {
        N64.ai_queued = 1;
        N64.ai_end1 = N64.ai_end0 + duration;
    }
    n64_schedule();
    /* A third buffer while two wait: the console would drop it. A player plays it (above) and
       leaves the console's clock as it is, or a game that hands over more than is played (Super
       Mario 64's rip: 560 frames every field, whatever is left) would push the interface's
       interrupts ever further off. */
}

/*
 * What is left of the buffer being played, as the game reads it back: always nothing. Super
 * Mario 64 sizes each field's buffer by this number, 528 to 560 frames. Answered with nothing it
 * makes 560 every field, which is the tempo of the published recording of the rip, to a tenth of
 * a second over three minutes; told what a console would say (what is left of the one buffer
 * playing), it made some fields shorter and was a third of a second ahead of the recording after
 * two minutes. The rip itself says the same: it holds only the memory that was used when it was
 * made, and the three instructions the game runs when much is left are not in it.
 *
 * Two other answers were tried and fit that recording as well: what is left of the buffer handed
 * over last, counted from its handing over, and everything handed over and not yet played.
 * Neither changed anything else that was looked at (the Turok games, which stop early, do not
 * read this number), so the answer the whole of Zophar's section was checked with stays.
 */
static uint32_t ai_remaining(void) {
    return 0;
}

/* --- the sound processor's registers ------------------------------------------------------------ */

static void sp_dma(uint32_t length_register, int to_rdram) {
    uint32_t length = (length_register & 0xFFF) + 1, count = ((length_register >> 12) & 0xFF) + 1, skip = length_register >> 20;
    uint32_t mem = N64.sp[0] & 0x1FFF, dram = N64.sp[1] & 0x00FFFFFFu;
    uint8_t *sp = (uint8_t *)N64.spmem, *ram = (uint8_t *)N64.rdram;
    for (uint32_t line = 0; line < count; line++) {
        for (uint32_t i = 0; i < length; i++) {
            uint32_t m = (mem & 0x1000) | ((mem + i) & 0xFFF), d = dram + i;
            if (d >= N64.rdram_size) continue;
            if (to_rdram) ram[d ^ 3] = sp[m ^ 3];
            else sp[m ^ 3] = ram[d ^ 3];
        }
        mem = (mem & 0x1000) | ((mem + length) & 0xFFF);
        dram += length + skip;
    }
}

/* The sound processor is let go: a graphics task is answered as done, anything else is run. */
static void sp_start(void) {
#ifdef USF_TRACE
    fprintf(stderr, "%10.5f task type %u, MI_INTR %02X, mask %02X\n", (double)N64.now / N64_COUNT_HZ, N64.spmem[0xFC0 >> 2], N64.mi[2], N64.mi[3]);
#endif
    if (N64.spmem[0xFC0 >> 2] == 1) {
        N64.gfx_tasks++;
        N64.sp[4] |= 0x203u; /* halted, broke, and the signal the system reads as "task done" */
        N64.mi[2] |= N64_INT_DP;
        if (N64.sp[4] & 0x40) N64.mi[2] |= N64_INT_SP;
    } else {
        usf_rsp_run();
    }
    n64_update_irq();
}

static void sp_status_write(uint32_t v) {
    uint32_t s = N64.sp[4];
    if (v & 0x1) s &= ~0x1u;
    if (v & 0x2) s |= 0x1;
    if (v & 0x4) s &= ~0x2u;
    if (v & 0x8) N64.mi[2] &= ~N64_INT_SP;
    if (v & 0x10) N64.mi[2] |= N64_INT_SP;
    if (v & 0x20) s &= ~0x20u;
    if (v & 0x40) s |= 0x20;
    if (v & 0x80) s &= ~0x40u;
    if (v & 0x100) s |= 0x40;
    for (unsigned i = 0; i < 8; i++) {
        if (v & (0x200u << (2 * i))) s &= ~(0x80u << i);
        if (v & (0x400u << (2 * i))) s |= 0x80u << i;
    }
    N64.sp[4] = s;
    n64_update_irq();
    if (!(s & 1)) sp_start();
}

/* --- the cartridge and the controller ports ------------------------------------------------------ */

static void pi_dma_to_rdram(uint32_t length_register) {
    uint32_t length = (length_register & 0x00FFFFFFu) + 1;
    uint32_t dram = N64.pi[0] & 0x00FFFFFFu, cart = (N64.pi[1] & 0x1FFFFFFFu) - 0x10000000u;
    uint8_t *ram = (uint8_t *)N64.rdram;
    const uint8_t *rom = (const uint8_t *)N64.rom;
    for (uint32_t i = 0; i < length; i++) {
        uint32_t d = dram + i, c = cart + i;
        if (d >= N64.rdram_size) break;
        ram[d ^ 3] = c < N64.rom_size ? rom[c ^ 3] : 0;
    }
    N64.pi[0] += length;
    N64.pi[1] += length;
    raise_irq(N64_INT_PI);
}

/* No controller is plugged in, nor a memory chip in the cartridge: every channel answers "nothing here". */
static void pif_answer(void) {
    for (unsigned i = 0; i < 63;) {
        uint8_t send = N64.pif[i];
        if (send == 0xFE) break;
        if (send == 0xFF || send == 0x00 || send == 0xFD) {
            i++;
            continue;
        }
        unsigned receive = N64.pif[i + 1] & 0x3F;
        N64.pif[i + 1] |= 0x80;
        i += 2 + (send & 0x3F) + receive;
    }
    N64.pif[63] = 0;
}

static void si_dma(int to_rdram) {
    uint32_t dram = N64.si[0] & 0x00FFFFFCu;
    if (dram + 64 <= N64.rdram_size) {
        uint8_t *ram = (uint8_t *)N64.rdram;
        if (to_rdram) {
            pif_answer();
            for (unsigned i = 0; i < 64; i++) ram[(dram + i) ^ 3] = N64.pif[i];
        } else {
            for (unsigned i = 0; i < 64; i++) N64.pif[i] = ram[(dram + i) ^ 3];
        }
    }
    N64.si[3] |= 0x1000u;
    raise_irq(N64_INT_SI);
}

/* --- reads and writes -------------------------------------------------------------------------------- */

#ifdef USF_TRACE
/*
 * For looking into a rip that goes wrong: built with -DUSF_TRACE=<seconds>, every read and write
 * of a device's register from that second of the console's time on is written to stderr, with
 * the instruction that made it. Never defined in a build that ships.
 */
static uint32_t read32_untraced(uint32_t p);
static void write32_untraced(uint32_t p, uint32_t v);
static int traced(uint32_t p) {
    return N64.now >= (uint64_t)(USF_TRACE) * N64_COUNT_HZ && p >= 0x04040000u && p < 0x04900000u;
}
uint32_t n64_bus_read32(uint32_t p) {
    uint32_t v = read32_untraced(p);
    if (traced(p)) fprintf(stderr, "%10.5f R %08X = %08X  pc %08X\n", (double)N64.now / N64_COUNT_HZ, p, v, N64.cur_pc);
    return v;
}
void n64_bus_write32(uint32_t p, uint32_t v) {
    if (traced(p)) fprintf(stderr, "%10.5f W %08X < %08X  pc %08X\n", (double)N64.now / N64_COUNT_HZ, p, v, N64.cur_pc);
    write32_untraced(p, v);
}
#define n64_bus_read32 read32_untraced
#define n64_bus_write32 write32_untraced
#endif

uint32_t n64_bus_read32(uint32_t p) {
    unsigned i;
    switch (p >> 20) {
    case 0x03F: i = (p >> 2) & 0xFF; return i < 10 ? N64.rdram_reg[i] : 0;
    case 0x040:
        if (p < 0x04002000u) return N64.spmem[(p & 0x1FFC) >> 2];
        if (p >= 0x04080000u) return (p & 0x1C) == 0 ? N64.sp[8] : N64.sp[9];
        i = (p & 0x1F) >> 2;
        if (i == 7) { /* the semaphore: free when read, taken from then on */
            uint32_t was = N64.sp[7];
            N64.sp[7] = 1;
            return was;
        }
        return N64.sp[i];
    case 0x041: return N64.dpc[(p & 0x1F) >> 2];
    case 0x043: return N64.mi[(p & 0xF) >> 2];
    case 0x044:
        i = (p & 0x3F) >> 2;
        if (i == 4) { /* VI_CURRENT: the line the beam is on, by the time since the last field began */
            uint32_t lines = (N64.vi[6] & 0x3FF) + 1;
            return ((uint32_t)((N64.now - N64.vi_last) / 1500) % lines) & ~1u;
        }
        return i < 14 ? N64.vi[i] : 0;
    case 0x045:
        i = (p & 0x1F) >> 2;
        if (i == 1) return ai_remaining();
        if (i == 3) return (N64.ai_busy ? 0x40000000u : 0) | (N64.ai_queued && N64.enable_fifo_full ? 0x80000001u : 0);
        return i < 6 ? N64.ai[i] : 0;
    case 0x046: i = (p & 0x3F) >> 2; return i == 4 ? 0 : i < 13 ? N64.pi[i] : 0;
    case 0x047: i = (p & 0x1F) >> 2; return N64.ri[i];
    case 0x048: i = (p & 0x1F) >> 2; return i == 6 ? N64.si[3] : i < 3 ? N64.si[i] : 0;
    default:
        if (p >= 0x10000000u && p < 0x1FC00000u) {
            uint32_t c = p - 0x10000000u;
            return c < N64.rom_size ? N64.rom[c >> 2] : 0;
        }
        if (p >= 0x1FC007C0u && p < 0x1FC00800u) {
            const uint8_t *b = N64.pif + ((p - 0x1FC007C0u) & 0x3C);
            return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
        }
        return 0;
    }
}

void n64_bus_write32(uint32_t p, uint32_t v) {
    unsigned i;
    switch (p >> 20) {
    case 0x03F: i = (p >> 2) & 0xFF; if (i < 10) N64.rdram_reg[i] = v; break;
    case 0x040:
        if (p < 0x04002000u) { N64.spmem[(p & 0x1FFC) >> 2] = v; break; }
        if (p >= 0x04080000u) { if ((p & 0x1C) == 0) N64.sp[8] = v & 0xFFC; break; }
        switch ((p & 0x1F) >> 2) {
        case 0: N64.sp[0] = v & 0x1FFF; break;
        case 1: N64.sp[1] = v & 0x00FFFFFFu; break;
        case 2: N64.sp[2] = v; sp_dma(v, 0); break;
        case 3: N64.sp[3] = v; sp_dma(v, 1); break;
        case 4: sp_status_write(v); break;
        case 7: N64.sp[7] = 0; break;
        default: break;
        }
        break;
    case 0x041:
        i = (p & 0x1F) >> 2;
        if (i == 0) N64.dpc[0] = N64.dpc[2] = v & 0x00FFFFFFu;
        else if (i == 1) N64.dpc[1] = N64.dpc[2] = v & 0x00FFFFFFu; /* a display list sent straight to the RDP: nothing draws it */
        else if (i == 3) {
            if (v & 0x1) N64.dpc[3] &= ~0x1u;
            if (v & 0x2) N64.dpc[3] |= 0x1;
            if (v & 0x4) N64.dpc[3] &= ~0x2u;
            if (v & 0x8) N64.dpc[3] |= 0x2;
            if (v & 0x10) N64.dpc[3] &= ~0x4u;
            if (v & 0x20) N64.dpc[3] |= 0x4;
        }
        break;
    case 0x043:
        i = (p & 0xF) >> 2;
        if (i == 0) {
            N64.mi[0] = (N64.mi[0] & ~0x7Fu) | (v & 0x7F);
            if (v & 0x80) N64.mi[0] &= ~0x80u;
            if (v & 0x100) N64.mi[0] |= 0x80;
            if (v & 0x200) N64.mi[0] &= ~0x100u;
            if (v & 0x400) N64.mi[0] |= 0x100;
            if (v & 0x800) N64.mi[2] &= ~N64_INT_DP;
            if (v & 0x1000) N64.mi[0] &= ~0x200u;
            if (v & 0x2000) N64.mi[0] |= 0x200;
        } else if (i == 3) {
            for (unsigned bit = 0; bit < 6; bit++) {
                if (v & (1u << (2 * bit))) N64.mi[3] &= ~(1u << bit);
                if (v & (2u << (2 * bit))) N64.mi[3] |= 1u << bit;
            }
        }
        n64_update_irq();
        break;
    case 0x044:
        i = (p & 0x3F) >> 2;
        if (i == 4) clear_irq(N64_INT_VI);
        else if (i < 14) N64.vi[i] = v;
        break;
    case 0x045:
        i = (p & 0x1F) >> 2;
        if (i == 1) ai_play(v);
        else if (i == 3) clear_irq(N64_INT_AI);
        else if (i < 6) N64.ai[i] = v;
        break;
    case 0x046:
        i = (p & 0x3F) >> 2;
        if (i == 2) raise_irq(N64_INT_PI); /* to the cartridge: nothing there takes it */
        else if (i == 3) pi_dma_to_rdram(v);
        else if (i == 4) { if (v & 2) clear_irq(N64_INT_PI); }
        else if (i < 13) N64.pi[i] = v;
        break;
    case 0x047: N64.ri[(p & 0x1F) >> 2] = v; break;
    case 0x048:
        i = (p & 0x1F) >> 2;
        if (i == 0) N64.si[0] = v;
        else if (i == 1) si_dma(1);
        else if (i == 4) si_dma(0);
        else if (i == 6) { N64.si[3] &= ~0x1000u; clear_irq(N64_INT_SI); }
        break;
    default:
        if (p >= 0x1FC007C0u && p < 0x1FC00800u) {
            uint8_t *b = N64.pif + ((p - 0x1FC007C0u) & 0x3C);
            b[0] = (uint8_t)(v >> 24); b[1] = (uint8_t)(v >> 16); b[2] = (uint8_t)(v >> 8); b[3] = (uint8_t)v;
        }
        break;
    }
}
