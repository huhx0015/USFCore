/* SPDX-License-Identifier: MIT */
/*
 * The Nintendo 64's main processor, a VR4300 (MIPS III), as an interpreter: every instruction a
 * game's sound code may run, with the system coprocessor (interrupts, exceptions, the address
 * translation table, the Count and Compare timer) and the floating-point one. Written for
 * RetroTunes from the instruction set; see n64.h.
 */
#include "n64.h"

#include <math.h>
#include <string.h>
#ifdef USF_TRACE
#include <stdio.h>
#endif

n64_state N64;

#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#define SX32(x) ((uint64_t)(int64_t)(int32_t)(x))
#define FAULT 0xFFFFFFFFu

/* --- exceptions and address translation ------------------------------------------------------ */

void n64_exception(unsigned code, unsigned coprocessor) {
    uint32_t status = N64.cp0[C0_STATUS];
    uint32_t vector = 0x80000180u;
    if (!(status & 2)) {
        N64.cp0[C0_EPC] = N64.cur_delay ? N64.cur_pc - 4 : N64.cur_pc;
        N64.cp0[C0_CAUSE] = (N64.cp0[C0_CAUSE] & 0x7FFFFFFFu) | (N64.cur_delay ? 0x80000000u : 0);
        if (N64.tlb_refill) vector = 0x80000000u;
    }
    N64.tlb_refill = 0;
    N64.cp0[C0_CAUSE] = (N64.cp0[C0_CAUSE] & ~0x3000007Cu) | (code << 2) | (coprocessor << 28);
    N64.cp0[C0_STATUS] = status | 2;
    N64.pc = vector;
    N64.npc = vector + 4;
    N64.next_delay = 0;
    N64.exceptions++;
}

static void tlb_fault(uint32_t address, int write, int refill) {
    /*
     * A store to where the table maps nothing does not happen, and that is all: no exception. A
     * console takes one; the players these rips were made with and for do not, and a rip may
     * count on it without knowing. Turok's keeps the game's main thread, which a little way in
     * stores through a pointer that is nothing; the exception's handler is not in the rip, the
     * processor ran off through what is no program, and the sound stopped for good.
     */
    if (write) return;
    N64.cp0[C0_BADVADDR] = address;
    N64.cp0[C0_CONTEXT] = (N64.cp0[C0_CONTEXT] & 0xFF800000u) | ((address >> 9) & 0x007FFFF0u);
    N64.cp0[C0_ENTRYHI] = (address & 0xFFFFE000u) | (N64.cp0[C0_ENTRYHI] & 0xFF);
    N64.tlb_refill = refill;
    n64_exception(write ? 3 : 2, 0);
    N64.fault = !write; /* a store just does not happen; a load's result must not be kept */
}

uint32_t n64_tlb_translate(uint32_t address, int write) {
    uint32_t asid = N64.cp0[C0_ENTRYHI] & 0xFF;
    for (int i = 0; i < 32; i++) {
        const n64_tlb_entry *e = &N64.tlb[i];
        if (!e->defined) continue;
        uint32_t mask = e->mask | 0x1FFF;
        if ((address & ~mask) != (e->hi & ~mask)) continue;
        if (!(e->lo0 & e->lo1 & 1) && (e->hi & 0xFF) != asid) continue;
        uint32_t lo = (address & ((mask + 1) >> 1)) ? e->lo1 : e->lo0;
        if (!(lo & 2)) {
            tlb_fault(address, write, 0);
            return FAULT;
        }
        uint32_t page = mask >> 1;
        return ((((lo >> 6) & 0xFFFFFF) << 12) & ~page & 0x1FFFFFFFu) | (address & page);
    }
    tlb_fault(address, write, 1);
    return FAULT;
}

/*
 * A translation found is kept by its 4 KB page (the table's smallest), so that a game whose code
 * runs behind the table (Gauntlet Legends' does, at 0xE0000000) is not looked up entry by entry
 * at every instruction and access: that game played at 0.8 times real time on a desktop without
 * this. All are forgotten whenever the table changes, or the address space's number.
 */
static void tlb_forget(void) { memset(N64.tlb_page, 0, sizeof N64.tlb_page); }

/* KSEG0 and KSEG1 are the physical memory as it is; anything else goes through the table. */
static inline uint32_t vtop(uint32_t address, int write) {
    if (likely(address - 0x80000000u < 0x40000000u)) return address & 0x1FFFFFFFu;
    const uint32_t page = address >> 12, slot = page & 255;
    if (likely(N64.tlb_page[slot] == page + 1)) return N64.tlb_base[slot] | (address & 0xFFF);
    const uint32_t p = n64_tlb_translate(address, write);
    if (p != FAULT) {
        N64.tlb_page[slot] = page + 1;
        N64.tlb_base[slot] = p & ~0xFFFu;
    }
    return p;
}

static inline uint32_t rd32(uint32_t address) {
    uint32_t p = vtop(address, 0);
    return likely(p < N64.rdram_size) ? N64.rdram[p >> 2] : n64_bus_read32(p);
}

static inline void wr32(uint32_t address, uint32_t value) {
    uint32_t p = vtop(address, 1);
    if (likely(p < N64.rdram_size)) N64.rdram[p >> 2] = value;
    else n64_bus_write32(p, value);
}

static inline uint32_t rd8(uint32_t address) {
    uint32_t p = vtop(address, 0);
    if (likely(p < N64.rdram_size)) return ((uint8_t *)N64.rdram)[p ^ 3];
    return (n64_bus_read32(p & ~3u) >> ((3 - (p & 3)) * 8)) & 0xFF;
}

static inline uint32_t rd16(uint32_t address) {
    uint32_t p = vtop(address, 0);
    if (likely(p < N64.rdram_size)) return *(uint16_t *)((uint8_t *)N64.rdram + ((p & ~1u) ^ 2));
    return (n64_bus_read32(p & ~3u) >> ((2 - (p & 2)) * 8)) & 0xFFFF;
}

static inline void wr8(uint32_t address, uint32_t value) {
    uint32_t p = vtop(address, 1);
    if (likely(p < N64.rdram_size)) {
        ((uint8_t *)N64.rdram)[p ^ 3] = (uint8_t)value;
    } else if (p != FAULT) {
        unsigned shift = (3 - (p & 3)) * 8;
        n64_bus_write32(p & ~3u, (n64_bus_read32(p & ~3u) & ~(0xFFu << shift)) | ((value & 0xFF) << shift));
    }
}

static inline void wr16(uint32_t address, uint32_t value) {
    uint32_t p = vtop(address, 1);
    if (likely(p < N64.rdram_size)) {
        *(uint16_t *)((uint8_t *)N64.rdram + ((p & ~1u) ^ 2)) = (uint16_t)value;
    } else if (p != FAULT) {
        unsigned shift = (2 - (p & 2)) * 8;
        n64_bus_write32(p & ~3u, (n64_bus_read32(p & ~3u) & ~(0xFFFFu << shift)) | ((value & 0xFFFF) << shift));
    }
}

static inline uint64_t rd64(uint32_t address) {
    uint64_t high = rd32(address);
    return (high << 32) | rd32(address + 4);
}

static inline void wr64(uint32_t address, uint64_t value) {
    wr32(address, (uint32_t)(value >> 32));
    wr32(address + 4, (uint32_t)value);
}

/* --- the system coprocessor -------------------------------------------------------------------- */

uint32_t n64_count(void) { return (uint32_t)N64.now + N64.count_offset; }

void n64_set_compare(uint32_t value) {
    N64.cp0[C0_COMPARE] = value;
    uint32_t until = value - n64_count();
    N64.ev_compare = N64.now + (until ? until : 0x100000000ull);
    n64_schedule();
}

static uint32_t random_index(void) {
    uint32_t wired = N64.cp0[C0_WIRED] & 31;
    return wired + (uint32_t)(N64.now >> 1) % (32 - wired);
}

static uint32_t mfc0(unsigned reg) {
    if (reg == C0_COUNT) return n64_count();
    if (reg == C0_RANDOM) return random_index();
    return N64.cp0[reg];
}

static void mtc0(unsigned reg, uint32_t value) {
    switch (reg) {
    case C0_INDEX: N64.cp0[reg] = value & 0x8000003Fu; break;
    case C0_RANDOM: case C0_BADVADDR: case C0_PRID: break;
    case C0_ENTRYLO0: case C0_ENTRYLO1: N64.cp0[reg] = value & 0x3FFFFFFFu; break;
    case C0_CONTEXT: N64.cp0[reg] = (N64.cp0[reg] & 0x007FFFF0u) | (value & 0xFF800000u); break;
    case C0_PAGEMASK: N64.cp0[reg] = value & 0x01FFE000u; break;
    case C0_WIRED: N64.cp0[reg] = value & 0x3F; break;
    case C0_COUNT:
        N64.count_offset = value - (uint32_t)N64.now;
        n64_set_compare(N64.cp0[C0_COMPARE]);
        break;
    case C0_COMPARE:
        N64.cp0[C0_CAUSE] &= ~0x8000u;
        n64_set_compare(value);
        N64.irq_check = 1;
        break;
    case C0_STATUS: N64.cp0[reg] = value; N64.irq_check = 1; break;
    case C0_ENTRYHI:
        if ((N64.cp0[reg] ^ value) & 0xFF) tlb_forget();
        N64.cp0[reg] = value;
        break;
    case C0_CAUSE: N64.cp0[reg] = (N64.cp0[reg] & ~0x300u) | (value & 0x300); N64.irq_check = 1; break;
    default: N64.cp0[reg] = value;
    }
}

static void tlb_write(unsigned index) {
    n64_tlb_entry *e = &N64.tlb[index & 31];
    e->mask = N64.cp0[C0_PAGEMASK] & 0x01FFE000u;
    e->hi = N64.cp0[C0_ENTRYHI] & ~e->mask;
    e->lo0 = N64.cp0[C0_ENTRYLO0];
    e->lo1 = N64.cp0[C0_ENTRYLO1];
    e->defined = 1;
    tlb_forget();
}

static void cop0(uint32_t op) {
    unsigned rt = (op >> 16) & 31, rd = (op >> 11) & 31;
    switch ((op >> 21) & 31) {
    case 0: case 1: N64.gpr[rt] = SX32(mfc0(rd)); break; /* MFC0, DMFC0 */
    case 4: case 5: mtc0(rd, (uint32_t)N64.gpr[rt]); break; /* MTC0, DMTC0 */
    default:
        switch (op & 63) {
        case 1: { /* TLBR */
            const n64_tlb_entry *e = &N64.tlb[N64.cp0[C0_INDEX] & 31];
            N64.cp0[C0_PAGEMASK] = e->mask;
            if ((N64.cp0[C0_ENTRYHI] ^ e->hi) & 0xFF) tlb_forget();
            N64.cp0[C0_ENTRYHI] = e->hi;
            N64.cp0[C0_ENTRYLO0] = e->lo0;
            N64.cp0[C0_ENTRYLO1] = e->lo1;
            break;
        }
        case 2: tlb_write(N64.cp0[C0_INDEX]); break; /* TLBWI */
        case 6: tlb_write(random_index()); break; /* TLBWR */
        case 8: { /* TLBP */
            uint32_t hi = N64.cp0[C0_ENTRYHI];
            N64.cp0[C0_INDEX] = 0x80000000u;
            for (int i = 0; i < 32; i++) {
                const n64_tlb_entry *e = &N64.tlb[i];
                uint32_t mask = e->mask | 0x1FFF;
                if (e->defined && (hi & ~mask) == (e->hi & ~mask) && ((e->lo0 & e->lo1 & 1) || (e->hi & 0xFF) == (hi & 0xFF))) {
                    N64.cp0[C0_INDEX] = (uint32_t)i;
                    break;
                }
            }
            break;
        }
        case 24: /* ERET */
            if (N64.cp0[C0_STATUS] & 4) {
                N64.pc = N64.cp0[C0_ERROREPC];
                N64.cp0[C0_STATUS] &= ~4u;
            } else {
                N64.pc = N64.cp0[C0_EPC];
                N64.cp0[C0_STATUS] &= ~2u;
            }
            N64.npc = N64.pc + 4;
            N64.next_delay = 0;
            N64.ll = 0;
            N64.irq_check = 1;
            break;
        default: break;
        }
    }
}

/* --- the floating-point coprocessor ------------------------------------------------------------ */

/* With Status.FR clear a double is a pair of registers, the even one its low half. */
#define FR64 (N64.cp0[C0_STATUS] & 0x04000000u)

static inline uint32_t fget32(unsigned i) { return (uint32_t)N64.fpr[i]; }
static inline void fset32(unsigned i, uint32_t v) { N64.fpr[i] = (N64.fpr[i] & 0xFFFFFFFF00000000ull) | v; }

static inline uint64_t fget64(unsigned i) {
    if (FR64) return N64.fpr[i];
    i &= ~1u;
    return (uint32_t)N64.fpr[i] | ((uint64_t)(uint32_t)N64.fpr[i + 1] << 32);
}

static inline void fset64(unsigned i, uint64_t v) {
    if (FR64) {
        N64.fpr[i] = v;
    } else {
        i &= ~1u;
        fset32(i, (uint32_t)v);
        fset32(i + 1, (uint32_t)(v >> 32));
    }
}

static inline float getf(unsigned i) { uint32_t b = fget32(i); float f; memcpy(&f, &b, 4); return f; }
static inline void setf(unsigned i, float f) { uint32_t b; memcpy(&b, &f, 4); fset32(i, b); }
static inline double getd(unsigned i) { uint64_t b = fget64(i); double d; memcpy(&d, &b, 8); return d; }
static inline void setd(unsigned i, double d) { uint64_t b; memcpy(&b, &d, 8); fset64(i, b); }

static double rounded(double x) {
    switch (N64.fcr31 & 3) {
    case 0: return nearbyint(x);
    case 1: return trunc(x);
    case 2: return ceil(x);
    default: return floor(x);
    }
}

static uint32_t to_word(double x) {
    return (x >= -2147483648.0 && x < 2147483648.0) ? (uint32_t)(int32_t)x : 0x7FFFFFFFu;
}

static uint64_t to_long(double x) {
    return (x >= -9223372036854775808.0 && x < 9223372036854775808.0) ? (uint64_t)(int64_t)x : 0x7FFFFFFFFFFFFFFFull;
}

static void compare(unsigned fn, double a, double b) {
    int unordered = isnan(a) || isnan(b);
    int holds = ((fn & 4) && !unordered && a < b) || ((fn & 2) && !unordered && a == b) || ((fn & 1) && unordered);
    N64.fcr31 = (N64.fcr31 & ~0x00800000u) | (holds ? 0x00800000u : 0);
}

/* The arithmetic of one format: S (single) or D (double). */
#define FLOAT_OPS(NAME, TYPE, GET, SET, SQRT, FABS)                                      \
    static void NAME(unsigned fn, unsigned fs, unsigned ft, unsigned fd) {                \
        TYPE a = GET(fs);                                                                 \
        switch (fn) {                                                                     \
        case 0: SET(fd, a + GET(ft)); break;                                              \
        case 1: SET(fd, a - GET(ft)); break;                                              \
        case 2: SET(fd, a * GET(ft)); break;                                              \
        case 3: SET(fd, a / GET(ft)); break;                                              \
        case 4: SET(fd, SQRT(a)); break;                                                  \
        case 5: SET(fd, FABS(a)); break;                                                  \
        case 6: SET(fd, a); break;                                                        \
        case 7: SET(fd, -a); break;                                                       \
        case 8: fset64(fd, to_long(nearbyint((double)a))); break;                         \
        case 9: fset64(fd, to_long(trunc((double)a))); break;                             \
        case 10: fset64(fd, to_long(ceil((double)a))); break;                             \
        case 11: fset64(fd, to_long(floor((double)a))); break;                            \
        case 12: fset32(fd, to_word(nearbyint((double)a))); break;                        \
        case 13: fset32(fd, to_word(trunc((double)a))); break;                            \
        case 14: fset32(fd, to_word(ceil((double)a))); break;                             \
        case 15: fset32(fd, to_word(floor((double)a))); break;                            \
        case 32: setf(fd, (float)a); break;                                               \
        case 33: setd(fd, (double)a); break;                                              \
        case 36: fset32(fd, to_word(rounded((double)a))); break;                          \
        case 37: fset64(fd, to_long(rounded((double)a))); break;                          \
        default: if (fn >= 48) compare(fn, (double)a, (double)GET(ft));                   \
        }                                                                                 \
    }

FLOAT_OPS(float_single, float, getf, setf, sqrtf, fabsf)
FLOAT_OPS(float_double, double, getd, setd, sqrt, fabs)

/* Returns 0 if the coprocessor is switched off, which is an exception the system answers by switching it on. */
static inline int cop1_usable(void) {
    if (likely(N64.cp0[C0_STATUS] & 0x20000000u)) return 1;
    n64_exception(11, 1);
    return 0;
}

/* --- the interpreter ---------------------------------------------------------------------------- */

/* A branch to itself over an empty delay slot waits for an interrupt: time passes to the next event at once. */
static inline void wait_if_idle(uint32_t pc, uint32_t target) {
    if (unlikely(target == pc) && rd32(pc + 4) == 0 && N64.next_event > N64.now) {
        N64.now = N64.next_event;
        N64.idle_skips++;
    }
}

/* Two 64-bit numbers' product, 128 bits of it, by halves: not every compiler's target has a type that wide. */
static inline uint64_t multiply_64(uint64_t a, uint64_t b, uint64_t *high) {
    const uint64_t a0 = (uint32_t)a, a1 = a >> 32, b0 = (uint32_t)b, b1 = b >> 32;
    const uint64_t low = a0 * b0, mid1 = a1 * b0, mid2 = a0 * b1;
    const uint64_t carry = (low >> 32) + (uint32_t)mid1 + (uint32_t)mid2;
    *high = a1 * b1 + (mid1 >> 32) + (mid2 >> 32) + (carry >> 32);
    return (carry << 32) | (uint32_t)low;
}

#define RS N64.gpr[(op >> 21) & 31]
#define RT N64.gpr[(op >> 16) & 31]
#define RD N64.gpr[(op >> 11) & 31]
#define SA ((op >> 6) & 31)
#define SIMM ((int32_t)(int16_t)op)
#define EA ((uint32_t)RS + (uint32_t)SIMM)
#define TARGET (pc + 4 + ((uint32_t)SIMM << 2))
#define BRANCH(cond) do { if (cond) { N64.npc = TARGET; wait_if_idle(pc, TARGET); } N64.next_delay = 1; } while (0)
#define BRANCH_LIKELY(cond) do { if (cond) { N64.npc = TARGET; N64.next_delay = 1; } else { N64.pc = pc + 8; N64.npc = pc + 12; } } while (0)
#define LOADED() if (unlikely(N64.fault)) { N64.fault = 0; break; }

void n64_run(void) {
    while (!N64.stop) {
        if (unlikely(N64.irq_check)) {
            N64.irq_check = 0;
            uint32_t status = N64.cp0[C0_STATUS];
            if ((status & 7) == 1 && (N64.cp0[C0_CAUSE] & status & 0xFF00)) {
                N64.cur_pc = N64.pc;
                N64.cur_delay = N64.next_delay;
                n64_exception(0, 0);
            }
        }
        const uint32_t pc = N64.pc;
        N64.cur_pc = pc;
        N64.cur_delay = N64.next_delay;
        N64.next_delay = 0;
        const uint32_t op = rd32(pc);
#ifdef USF_TRACE
        {
            /* The last instructions before the processor first runs where no program is. */
            static uint32_t ring[256][2], at, told;
            ring[at & 255][0] = pc;
            ring[at++ & 255][1] = op;
            if (!told && (pc >> 20) == 0xA43) {
                told = 1;
                for (uint32_t i = at - 200; i != at; i++) fprintf(stderr, "    %08X: %08X\n", ring[i & 255][0], ring[i & 255][1]);
                fprintf(stderr, "    ra %08X sp %08X epc %08X status %08X cause %08X badvaddr %08X\n", (uint32_t)N64.gpr[31], (uint32_t)N64.gpr[29],
                        N64.cp0[C0_EPC], N64.cp0[12], N64.cp0[13], N64.cp0[8]);
            }
        }
#endif
        if (unlikely(N64.fault)) {
            /* No instruction there: the exception is taken. Time passes all the same, so that a
               rip whose handler is not there either runs out its ten seconds and does not hang. */
            N64.fault = 0;
            N64.now += N64_COUNT_PER_OP;
            if (unlikely(N64.now >= N64.next_event)) n64_events();
            continue;
        }
        N64.pc = N64.npc;
        N64.npc += 4;
        N64.gpr[0] = 0;

        switch (op >> 26) {
        case 0: /* SPECIAL */
            switch (op & 63) {
            case 0: RD = SX32((uint32_t)RT << SA); break;
            case 2: RD = SX32((uint32_t)RT >> SA); break;
            case 3: RD = SX32((int64_t)RT >> SA); break;
            case 4: RD = SX32((uint32_t)RT << (RS & 31)); break;
            case 6: RD = SX32((uint32_t)RT >> (RS & 31)); break;
            case 7: RD = SX32((int64_t)RT >> (RS & 31)); break;
            case 8: N64.npc = (uint32_t)RS; N64.next_delay = 1; break; /* JR */
            case 9: { uint32_t to = (uint32_t)RS; RD = SX32(pc + 8); N64.npc = to; N64.next_delay = 1; break; } /* JALR */
            case 12: n64_exception(8, 0); break; /* SYSCALL */
            case 13:
                /*
                 * BREAK. In a USF file it is no exception: a rip puts it where the game's sound
                 * thread waited for the next frame (Super Mario 64's has it in place of the
                 * thread's osRecvMesg, and the thread's own loop goes on right after it), and
                 * it means "let time pass until the next field of the picture begins, then carry
                 * on": the loop is run once a field, as the game ran it. What else comes due on
                 * the way (the audio interface running dry) happens at its time, but wakes
                 * nothing: woken by it too, the loop would hand over buffers the sound processor
                 * has not filled yet, the game starting that work only as a field begins.
                 */
                while (!N64.stop) {
                    const int field = N64.next_event >= N64.ev_vi;
                    if (N64.next_event > N64.now) N64.now = N64.next_event;
                    n64_events();
                    if (field) break;
                }
                N64.idle_skips++;
                continue; /* the time has been counted, and the events seen to */
            case 15: break; /* SYNC */
            case 16: RD = N64.hi; break;
            case 17: N64.hi = RS; break;
            case 18: RD = N64.lo; break;
            case 19: N64.lo = RS; break;
            case 20: RD = RT << (RS & 63); break;
            case 22: RD = RT >> (RS & 63); break;
            case 23: RD = (uint64_t)((int64_t)RT >> (RS & 63)); break;
            case 24: { int64_t p = (int64_t)(int32_t)RS * (int64_t)(int32_t)RT; N64.lo = SX32(p); N64.hi = SX32(p >> 32); break; }
            case 25: { uint64_t p = (uint64_t)(uint32_t)RS * (uint64_t)(uint32_t)RT; N64.lo = SX32(p); N64.hi = SX32(p >> 32); break; }
            case 26: { /* DIV */
                int32_t a = (int32_t)RS, b = (int32_t)RT;
                if (b == 0) { N64.lo = SX32(a < 0 ? 1 : -1); N64.hi = SX32(a); }
                else if (a == INT32_MIN && b == -1) { N64.lo = SX32(a); N64.hi = 0; }
                else { N64.lo = SX32(a / b); N64.hi = SX32(a % b); }
                break;
            }
            case 27: { /* DIVU */
                uint32_t a = (uint32_t)RS, b = (uint32_t)RT;
                if (b == 0) { N64.lo = SX32(-1); N64.hi = SX32(a); }
                else { N64.lo = SX32(a / b); N64.hi = SX32(a % b); }
                break;
            }
            case 28: { /* DMULT: the unsigned product, less each factor's 2^64 where the other is negative */
                const uint64_t a = RS, b = RT;
                uint64_t high;
                N64.lo = multiply_64(a, b, &high);
                if ((int64_t)a < 0) high -= b;
                if ((int64_t)b < 0) high -= a;
                N64.hi = high;
                break;
            }
            case 29: N64.lo = multiply_64(RS, RT, &N64.hi); break; /* DMULTU */
            case 30: { /* DDIV */
                int64_t a = (int64_t)RS, b = (int64_t)RT;
                if (b == 0) { N64.lo = a < 0 ? 1 : (uint64_t)-1; N64.hi = (uint64_t)a; }
                else if (a == INT64_MIN && b == -1) { N64.lo = (uint64_t)a; N64.hi = 0; }
                else { N64.lo = (uint64_t)(a / b); N64.hi = (uint64_t)(a % b); }
                break;
            }
            case 31: { /* DDIVU */
                uint64_t a = RS, b = RT;
                if (b == 0) { N64.lo = (uint64_t)-1; N64.hi = a; }
                else { N64.lo = a / b; N64.hi = a % b; }
                break;
            }
            case 32: case 33: RD = SX32((uint32_t)RS + (uint32_t)RT); break;
            case 34: case 35: RD = SX32((uint32_t)RS - (uint32_t)RT); break;
            case 36: RD = RS & RT; break;
            case 37: RD = RS | RT; break;
            case 38: RD = RS ^ RT; break;
            case 39: RD = ~(RS | RT); break;
            case 42: RD = (int64_t)RS < (int64_t)RT; break;
            case 43: RD = RS < RT; break;
            case 44: case 45: RD = RS + RT; break;
            case 46: case 47: RD = RS - RT; break;
            case 48: if ((int64_t)RS >= (int64_t)RT) n64_exception(13, 0); break;
            case 49: if (RS >= RT) n64_exception(13, 0); break;
            case 50: if ((int64_t)RS < (int64_t)RT) n64_exception(13, 0); break;
            case 51: if (RS < RT) n64_exception(13, 0); break;
            case 52: if (RS == RT) n64_exception(13, 0); break;
            case 54: if (RS != RT) n64_exception(13, 0); break;
            case 56: RD = RT << SA; break;
            case 58: RD = RT >> SA; break;
            case 59: RD = (uint64_t)((int64_t)RT >> SA); break;
            case 60: RD = RT << (SA + 32); break;
            case 62: RD = RT >> (SA + 32); break;
            case 63: RD = (uint64_t)((int64_t)RT >> (SA + 32)); break;
            default: break;
            }
            break;
        case 1: /* REGIMM */
            switch ((op >> 16) & 31) {
            case 0: BRANCH((int64_t)RS < 0); break;
            case 1: BRANCH((int64_t)RS >= 0); break;
            case 2: BRANCH_LIKELY((int64_t)RS < 0); break;
            case 3: BRANCH_LIKELY((int64_t)RS >= 0); break;
            case 16: { int taken = (int64_t)RS < 0; N64.gpr[31] = SX32(pc + 8); BRANCH(taken); break; }
            case 17: { int taken = (int64_t)RS >= 0; N64.gpr[31] = SX32(pc + 8); BRANCH(taken); break; }
            case 18: { int taken = (int64_t)RS < 0; N64.gpr[31] = SX32(pc + 8); BRANCH_LIKELY(taken); break; }
            case 19: { int taken = (int64_t)RS >= 0; N64.gpr[31] = SX32(pc + 8); BRANCH_LIKELY(taken); break; }
            default: break;
            }
            break;
        case 2: { /* J */
            uint32_t to = ((pc + 4) & 0xF0000000u) | ((op & 0x03FFFFFFu) << 2);
            N64.npc = to;
            N64.next_delay = 1;
            wait_if_idle(pc, to);
            break;
        }
        case 3: N64.gpr[31] = SX32(pc + 8); N64.npc = ((pc + 4) & 0xF0000000u) | ((op & 0x03FFFFFFu) << 2); N64.next_delay = 1; break; /* JAL */
        case 4: BRANCH(RS == RT); break;
        case 5: BRANCH(RS != RT); break;
        case 6: BRANCH((int64_t)RS <= 0); break;
        case 7: BRANCH((int64_t)RS > 0); break;
        case 8: case 9: RT = SX32((uint32_t)RS + (uint32_t)SIMM); break;
        case 10: RT = (int64_t)RS < (int64_t)SIMM; break;
        case 11: RT = RS < (uint64_t)(int64_t)SIMM; break;
        case 12: RT = RS & (op & 0xFFFF); break;
        case 13: RT = RS | (op & 0xFFFF); break;
        case 14: RT = RS ^ (op & 0xFFFF); break;
        case 15: RT = SX32(op << 16); break;
        case 16: cop0(op); break;
        case 17: { /* COP1 */
            if (!cop1_usable()) break;
            unsigned fmt = (op >> 21) & 31, ft = (op >> 16) & 31, fs = (op >> 11) & 31, fd = (op >> 6) & 31;
            switch (fmt) {
            case 0: N64.gpr[ft] = SX32(fget32(fs)); break; /* MFC1 */
            case 1: N64.gpr[ft] = fget64(fs); break; /* DMFC1 */
            case 2: N64.gpr[ft] = SX32(fs == 31 ? N64.fcr31 : fs == 0 ? 0x00000A00u : 0); break; /* CFC1 */
            case 4: fset32(fs, (uint32_t)N64.gpr[ft]); break; /* MTC1 */
            case 5: fset64(fs, N64.gpr[ft]); break; /* DMTC1 */
            case 6: if (fs == 31) N64.fcr31 = (uint32_t)N64.gpr[ft]; break; /* CTC1 */
            case 8: { /* BC1F, BC1T and their likely forms */
                int holds = ((N64.fcr31 >> 23) & 1) == (ft & 1);
                if (ft & 2) BRANCH_LIKELY(holds);
                else BRANCH(holds);
                break;
            }
            case 16: float_single(op & 63, fs, ft, fd); break;
            case 17: float_double(op & 63, fs, ft, fd); break;
            case 20: /* from a word */
                if ((op & 63) == 32) setf(fd, (float)(int32_t)fget32(fs));
                else if ((op & 63) == 33) setd(fd, (double)(int32_t)fget32(fs));
                break;
            case 21: /* from a long */
                if ((op & 63) == 32) setf(fd, (float)(int64_t)fget64(fs));
                else if ((op & 63) == 33) setd(fd, (double)(int64_t)fget64(fs));
                break;
            default: break;
            }
            break;
        }
        case 20: BRANCH_LIKELY(RS == RT); break;
        case 21: BRANCH_LIKELY(RS != RT); break;
        case 22: BRANCH_LIKELY((int64_t)RS <= 0); break;
        case 23: BRANCH_LIKELY((int64_t)RS > 0); break;
        case 24: case 25: RT = RS + (uint64_t)(int64_t)SIMM; break;
        case 26: { /* LDL */
            uint32_t a = EA; unsigned shift = (a & 7) * 8;
            uint64_t m = rd64(a & ~7u);
            LOADED();
            RT = (RT & ~(~0ull << shift)) | (m << shift);
            break;
        }
        case 27: { /* LDR */
            uint32_t a = EA; unsigned shift = (7 - (a & 7)) * 8;
            uint64_t m = rd64(a & ~7u);
            LOADED();
            RT = (RT & ~(~0ull >> shift)) | (m >> shift);
            break;
        }
        case 32: { uint32_t v = rd8(EA); LOADED(); RT = (uint64_t)(int64_t)(int8_t)v; break; }
        case 33: { uint32_t v = rd16(EA); LOADED(); RT = (uint64_t)(int64_t)(int16_t)v; break; }
        case 34: { /* LWL */
            uint32_t a = EA; unsigned shift = (a & 3) * 8;
            uint32_t m = rd32(a & ~3u);
            LOADED();
            RT = SX32(((uint32_t)RT & ~(0xFFFFFFFFu << shift)) | (m << shift));
            break;
        }
        case 35: { uint32_t v = rd32(EA); LOADED(); RT = SX32(v); break; }
        case 36: { uint32_t v = rd8(EA); LOADED(); RT = v; break; }
        case 37: { uint32_t v = rd16(EA); LOADED(); RT = v; break; }
        case 38: { /* LWR */
            uint32_t a = EA; unsigned shift = (3 - (a & 3)) * 8;
            uint32_t m = rd32(a & ~3u);
            LOADED();
            RT = SX32(((uint32_t)RT & ~(0xFFFFFFFFu >> shift)) | (m >> shift));
            break;
        }
        case 39: { uint32_t v = rd32(EA); LOADED(); RT = v; break; }
        case 40: wr8(EA, (uint32_t)RT); break;
        case 41: wr16(EA, (uint32_t)RT); break;
        case 42: { /* SWL */
            uint32_t a = EA; unsigned shift = (a & 3) * 8;
            uint32_t m = rd32(a & ~3u);
            LOADED();
            wr32(a & ~3u, (m & ~(0xFFFFFFFFu >> shift)) | ((uint32_t)RT >> shift));
            break;
        }
        case 43: wr32(EA, (uint32_t)RT); break;
        case 44: { /* SDL */
            uint32_t a = EA; unsigned shift = (a & 7) * 8;
            uint64_t m = rd64(a & ~7u);
            LOADED();
            wr64(a & ~7u, (m & ~(~0ull >> shift)) | (RT >> shift));
            break;
        }
        case 45: { /* SDR */
            uint32_t a = EA; unsigned shift = (7 - (a & 7)) * 8;
            uint64_t m = rd64(a & ~7u);
            LOADED();
            wr64(a & ~7u, (m & ~(~0ull << shift)) | (RT << shift));
            break;
        }
        case 46: { /* SWR */
            uint32_t a = EA; unsigned shift = (3 - (a & 3)) * 8;
            uint32_t m = rd32(a & ~3u);
            LOADED();
            wr32(a & ~3u, (m & ~(0xFFFFFFFFu << shift)) | ((uint32_t)RT << shift));
            break;
        }
        case 47: break; /* CACHE */
        case 48: { uint32_t v = rd32(EA); LOADED(); RT = SX32(v); N64.ll = 1; break; } /* LL */
        case 49: { if (!cop1_usable()) break; uint32_t v = rd32(EA); LOADED(); fset32((op >> 16) & 31, v); break; } /* LWC1 */
        case 52: { uint64_t v = rd64(EA); LOADED(); RT = v; N64.ll = 1; break; } /* LLD */
        case 53: { if (!cop1_usable()) break; uint64_t v = rd64(EA); LOADED(); fset64((op >> 16) & 31, v); break; } /* LDC1 */
        case 55: { uint64_t v = rd64(EA); LOADED(); RT = v; break; } /* LD */
        case 56: if (N64.ll) wr32(EA, (uint32_t)RT); RT = (uint64_t)N64.ll; N64.ll = 0; break; /* SC */
        case 57: if (cop1_usable()) wr32(EA, fget32((op >> 16) & 31)); break; /* SWC1 */
        case 60: if (N64.ll) wr64(EA, RT); RT = (uint64_t)N64.ll; N64.ll = 0; break; /* SCD */
        case 61: if (cop1_usable()) wr64(EA, fget64((op >> 16) & 31)); break; /* SDC1 */
        case 63: wr64(EA, RT); break; /* SD */
        default: break;
        }

        N64.instructions++;
        N64.now += N64_COUNT_PER_OP;
        if (unlikely(N64.now >= N64.next_event)) n64_events();
    }
}
