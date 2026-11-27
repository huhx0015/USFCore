/* SPDX-License-Identifier: MIT */
/*
 * The sound processor: cxd4's RSP interpreter (third_party/rsp-cxd4, CC0, built as published)
 * stands in for the console's, and this file is what its plug-in glue (module.c, which is not
 * built: it reads a configuration file and probes memory with signals) would be to an emulator.
 * It is handed the console's memory and registers and run whenever the game lets the processor
 * go on a task that is not graphics; it runs the task's microcode until that halts itself.
 */
#include "n64.h"

#include <string.h>

#include "module.h"
#include "vu/vu.h"
#include "su.h"

RSP_INFO RSP_INFO_NAME;
/* su.c has the configuration (conf, all zero: no task is handed to a high-level stand-in, every one is run). */
p_func GBI_phase;

static void nothing(void) {}
static void interrupts_changed(void) { n64_update_irq(); }

NOINLINE void message(const char *body) { (void)body; }
NOINLINE void update_conf(const char *source) { (void)source; }
NOINLINE void export_data_cache(void) {}
NOINLINE void export_instruction_cache(void) {}
void export_SP_memory(void) {}

void usf_rsp_attach(void) {
    RSP_INFO *info = &RSP_INFO_NAME;
    memset(info, 0, sizeof *info);
    info->RDRAM = (pu8)N64.rdram;
    info->DMEM = (pu8)N64.spmem;
    info->IMEM = (pu8)N64.spmem + 0x1000;
    info->MI_INTR_REG = (pu32)&N64.mi[2];
    info->SP_MEM_ADDR_REG = (pu32)&N64.sp[0];
    info->SP_DRAM_ADDR_REG = (pu32)&N64.sp[1];
    info->SP_RD_LEN_REG = (pu32)&N64.sp[2];
    info->SP_WR_LEN_REG = (pu32)&N64.sp[3];
    info->SP_STATUS_REG = (pu32)&N64.sp[4];
    info->SP_DMA_FULL_REG = (pu32)&N64.sp[5];
    info->SP_DMA_BUSY_REG = (pu32)&N64.sp[6];
    info->SP_SEMAPHORE_REG = (pu32)&N64.sp[7];
    info->SP_PC_REG = (pu32)&N64.sp[8];
    info->DPC_START_REG = (pu32)&N64.dpc[0];
    info->DPC_END_REG = (pu32)&N64.dpc[1];
    info->DPC_CURRENT_REG = (pu32)&N64.dpc[2];
    info->DPC_STATUS_REG = (pu32)&N64.dpc[3];
    info->DPC_CLOCK_REG = (pu32)&N64.dpc[4];
    info->DPC_BUFBUSY_REG = (pu32)&N64.dpc[5];
    info->DPC_PIPEBUSY_REG = (pu32)&N64.dpc[6];
    info->DPC_TMEM_REG = (pu32)&N64.dpc[7];
    info->CheckInterrupts = interrupts_changed;
    info->ProcessDList = nothing;
    info->ProcessAList = nothing;
    info->ProcessRdpList = nothing;
    info->ShowCFB = nothing;

    DRAM = info->RDRAM;
    DMEM = info->DMEM;
    IMEM = info->IMEM;
    for (int i = 0; i < 8; i++) {
        CR[i] = (pu32)&N64.sp[i];
        CR[8 + i] = (pu32)&N64.dpc[i];
    }
    GBI_phase = nothing;
    su_max_address = N64.rdram_size - 1;
    MF_SP_STATUS_TIMEOUT = 32767;
}

void usf_rsp_run(void) {
    if (N64.spmem[0xFC0 >> 2] == 2) N64.rsp_audio_tasks++;
    else N64.rsp_other_tasks++;
#ifdef WAIT_FOR_CPU_HOST
    /*
     * The interpreter counts how often a task reads the status register, and halts one that has
     * read it 32,767 times as waiting for the main processor without end. Its own host starts
     * every task's count from nothing, and so must this one: left to run on from task to task
     * (and from song to song) the count halted a task that was doing nothing wrong every 65,536
     * reads, after which the game waited for a task that never ended and played no more.
     */
    for (int i = 0; i < NUMBER_OF_SCALAR_REGISTERS; i++) MFC0_count[i] = 0;
#endif
    run_task();
}

/*
 * The interpreter's own registers: the scalar ones, the vector ones with their accumulator, and
 * the vector flags. A task runs from the game's go-ahead to its end inside usf_rsp_run, so
 * between two calls nothing else of the interpreter's is in use (what it keeps while it divides
 * is its own, and lasts two instructions). A microcode cannot count on what an earlier task left
 * in them either, the console running other tasks in between; they are kept apart for each
 * console all the same, so that a song is the same samples whatever was played beside it.
 */
#define REGISTERS(DO)   \
    DO(SR, 32 * sizeof(u32)) \
    DO(VR, sizeof VR)   \
    DO(VACC, sizeof VACC) \
    DO(cf_ne, sizeof cf_ne) \
    DO(cf_co, sizeof cf_co) \
    DO(cf_clip, sizeof cf_clip) \
    DO(cf_comp, sizeof cf_comp) \
    DO(cf_vce, sizeof cf_vce)

#define SIZE(what, size) + (size)
typedef char registers_fit[(0 REGISTERS(SIZE)) <= N64_RSP_STATE_SIZE ? 1 : -1];

void usf_rsp_reset(void) {
#define CLEAR(what, size) memset(what, 0, size);
    REGISTERS(CLEAR)
}

void usf_rsp_save(uint8_t *state) {
#define SAVE(what, size) memcpy(state, what, size); state += (size);
    REGISTERS(SAVE)
}

void usf_rsp_load(const uint8_t *state) {
#define LOAD(what, size) memcpy(what, state, size); state += (size);
    REGISTERS(LOAD)
}
