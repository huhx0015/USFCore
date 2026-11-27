/* SPDX-License-Identifier: MIT */
/*
 * Plays a USF song for a while as fast as it can, writes what it played as a WAV file, and says
 * how long that took and what the console did meanwhile.
 *
 *   usf_trial <song.miniusf or .usf> <seconds> [out.wav] [--states] [--beside]
 *
 * The song's libraries (the file its `_lib` tag names, and the one that names) are read from the
 * song's folder. With --states, the console's state is kept every ten seconds and, at the end,
 * the song is played again from each one to see that it gives the same samples. With --beside,
 * two more consoles play the song in turn, to see that consoles do not disturb one another.
 */
#include "usf_core.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint8_t *slurp(const char *path, size_t *size) {
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    fseek(file, 0, SEEK_END);
    *size = (size_t)ftell(file);
    fseek(file, 0, SEEK_SET);
    uint8_t *bytes = malloc(*size ? *size : 1);
    if (fread(bytes, 1, *size, file) != *size) { fclose(file); return NULL; }
    fclose(file);
    return bytes;
}

static double seconds_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void le32(FILE *f, uint32_t v) { fputc(v & 255, f); fputc((v >> 8) & 255, f); fputc((v >> 16) & 255, f); fputc(v >> 24, f); }
static void le16(FILE *f, uint32_t v) { fputc(v & 255, f); fputc((v >> 8) & 255, f); }

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: usf_trial <song> <seconds> [out.wav] [--states]\n");
        return 2;
    }
    int with_states = 0, beside = 0;
    const char *wav_path = NULL;
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--states")) with_states = 1;
        else if (!strcmp(argv[i], "--beside")) beside = 1;
        else wav_path = argv[i];
    }
    /* The song, then the library it names, then the one that names, each beside the song. */
    usf_core_file files[USF_CORE_MAX_FILES];
    int count = 0;
    char path[1024], library[512];
    snprintf(path, sizeof path, "%s", argv[1]);
    size_t folder = 0;
    for (size_t i = 0; argv[1][i]; i++) if (argv[1][i] == '/' || argv[1][i] == '\\') folder = i + 1;
    for (;;) {
        size_t size = 0;
        uint8_t *bytes = slurp(path, &size);
        if (!bytes && count) {
            /* One set's songs name their library without its ending (Turok: Rage Wars'). */
            size_t length = strlen(path);
            snprintf(path + length, sizeof path - length, ".usflib");
            bytes = slurp(path, &size);
        }
        if (!bytes) { fprintf(stderr, "cannot read %s\n", path); return 2; }
        files[count].bytes = bytes;
        files[count].size = size;
        count++;
        if (!usf_core_library_of(bytes, size, library, sizeof library)) break;
        if (count == USF_CORE_MAX_FILES) { fprintf(stderr, "too many libraries, one under another\n"); return 2; }
        snprintf(path, sizeof path, "%.*s%s", (int)folder, argv[1], library);
    }
    int seconds = atoi(argv[2]);

    char error[200];
    usf_core *console = usf_core_open(files, count, error, sizeof error);
    if (!console) { fprintf(stderr, "not opened: %s\n", error); return 1; }
    uint32_t rate = usf_core_sample_rate(console);
    const char *title = usf_core_tag(console, "title");
    usf_core_report report;
    usf_core_get_report(console, &report);
    printf("song: %s, %d file%s, %u Hz, compare %d, fifo full %d\n", title ? title : "?", count, count == 1 ? "" : "s", rate,
           report.compare_enabled, report.fifo_full_enabled);

    int16_t *all = malloc((size_t)rate * (size_t)seconds * 2 * sizeof(int16_t));
    size_t total = 0;
    enum { MAX_STATES = 64 };
    usf_core_state *states[MAX_STATES];
    size_t state_at[MAX_STATES];
    int state_count = 0;
    double started = seconds_now();
    for (int second = 0; second < seconds; second++) {
        if (with_states && second % 10 == 0 && state_count < MAX_STATES) {
            states[state_count] = usf_core_save(console);
            state_at[state_count++] = total;
        }
        size_t got = usf_core_render(console, all + total * 2, rate);
        total += got;
        if (got < rate) { printf("stopped after %.2f s: the game plays no more\n", (double)total / rate); break; }
    }
    double took = seconds_now() - started;
    double played = (double)total / rate;
    usf_core_get_report(console, &report);

    printf("played %.2f s in %.3f s: %.1f times as fast as it plays\n", played, took, took > 0 ? played / took : 0);
    printf("instructions %llu (%.1f million a second of music), idle waits %llu, exceptions %llu\n",
           (unsigned long long)report.instructions, played > 0 ? report.instructions / played / 1e6 : 0,
           (unsigned long long)report.waits, (unsigned long long)report.exceptions);
    printf("sound processor: %llu audio tasks, %llu other; graphics tasks answered: %llu\n",
           (unsigned long long)report.audio_tasks, (unsigned long long)report.other_tasks, (unsigned long long)report.graphics_tasks);
    printf("console time %.2f s\n", (double)report.ticks / 46875000.0);

    /* How loud each five seconds were, so that silence shows without listening. */
    printf("loudness (RMS of full scale) per 5 s:");
    for (size_t at = 0; at < total; at += (size_t)rate * 5) {
        size_t n = total - at < (size_t)rate * 5 ? total - at : (size_t)rate * 5;
        double sum = 0;
        for (size_t i = 0; i < n * 2; i++) sum += (double)all[at * 2 + i] * all[at * 2 + i];
        printf(" %.3f", sqrt(sum / (double)(n * 2)) / 32768.0);
    }
    printf("\n");

    if (wav_path && total) {
        FILE *wav = fopen(wav_path, "wb");
        uint32_t bytes = (uint32_t)(total * 4);
        fwrite("RIFF", 1, 4, wav); le32(wav, 36 + bytes); fwrite("WAVEfmt ", 1, 8, wav);
        le32(wav, 16); le16(wav, 1); le16(wav, 2); le32(wav, rate); le32(wav, rate * 4); le16(wav, 4); le16(wav, 16);
        fwrite("data", 1, 4, wav); le32(wav, bytes);
        fwrite(all, 4, total, wav);
        fclose(wav);
        printf("wrote %s\n", wav_path);
    }

    if (with_states) {
        /* From each state kept, the rest again (five seconds of it): the same samples, or the state is not the console. */
        size_t largest = 0, sum = 0;
        int wrong = 0;
        int16_t *again = malloc((size_t)rate * 5 * 2 * sizeof(int16_t));
        for (int i = state_count - 1; i >= 0; i--) {
            size_t size = usf_core_state_size(states[i]);
            sum += size;
            if (size > largest) largest = size;
            usf_core_load(console, states[i]);
            size_t want = total - state_at[i] < (size_t)rate * 5 ? total - state_at[i] : (size_t)rate * 5;
            size_t got = usf_core_render(console, again, want);
            if (got != want || memcmp(again, all + state_at[i] * 2, want * 4) != 0) {
                printf("from the state at %.0f s the song is NOT what it was\n", (double)state_at[i] / rate);
                wrong++;
            }
        }
        usf_core_restart(console);
        size_t want = total < (size_t)rate * 5 ? total : (size_t)rate * 5;
        size_t got = usf_core_render(console, again, want);
        if (got != want || memcmp(again, all, want * 4) != 0) {
            printf("started again, the song is NOT what it was\n");
            wrong++;
        }
        printf("states: %d kept, %.0f KB each on average, the largest %.0f KB; %s\n", state_count,
               state_count ? (double)sum / state_count / 1024 : 0, (double)largest / 1024,
               wrong ? "SOME GAVE OTHER SAMPLES" : "each gives the same samples again, and so does starting again");
        for (int i = 0; i < state_count; i++) usf_core_state_free(states[i]);
        free(again);
    }
    if (beside) {
        /*
         * Two more consoles on the same song, used in turn a tenth of a second at a time, the
         * second a second behind the first: each must play what the song played alone.
         */
        usf_core *a = usf_core_open(files, count, error, sizeof error);
        usf_core *b = usf_core_open(files, count, error, sizeof error);
        size_t want = total < (size_t)rate * 20 ? total : (size_t)rate * 20, step = rate / 10;
        int16_t *from_a = malloc(want * 4), *from_b = malloc(want * 4);
        size_t got_a = 0, got_b = 0;
        while (a && b && (got_a < want || got_b < want)) {
            if (got_a < want) {
                size_t n = want - got_a < step ? want - got_a : step;
                if (usf_core_render(a, from_a + got_a * 2, n) != n) break;
                got_a += n;
            }
            if (got_a >= rate && got_b < want) {
                size_t n = want - got_b < step ? want - got_b : step;
                if (usf_core_render(b, from_b + got_b * 2, n) != n) break;
                got_b += n;
            }
        }
        int alike = a && b && got_a == want && got_b == want && !memcmp(from_a, all, want * 4) && !memcmp(from_b, all, want * 4);
        printf("two consoles side by side: %s\n", alike ? "each plays what the song played alone" : "NOT what the song played alone");
        usf_core_close(a);
        usf_core_close(b);
        free(from_a);
        free(from_b);
    }
    usf_core_close(console);
    return 0;
}
