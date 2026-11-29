/*
 * Random data-processing instructions through the core, one at a time:
 * all 16 opcodes with and without S, immediates and shifted registers
 * (shifts by an immediate and by a register), boundary and random values,
 * every carry-in. Prints a hash of R0-R14 and the PSR after each block of
 * instructions: two builds (the portable flags, the host's) must print the
 * same lines.
 *
 *   build/trace [count]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "arm2.h"

#define MEM_SIZE    (64 * 1024)

static uint64_t s_rng = 0x9E3779B97F4A7C15ull;

static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 7;
    s_rng ^= s_rng << 17;
    return (uint32_t)(s_rng >> 16);
}

static uint32_t value(void)
{
    static const uint32_t edge[] = {
        0, 1, 2, 0x7FFFFFFF, 0x80000000, 0x80000001, 0xFFFFFFFF, 0xFFFFFFFE, 0x40000000, 0xC0000000, 31, 32, 33,
    };
    return rnd() % 3 ? edge[rnd() % (sizeof(edge) / sizeof(edge[0]))] : rnd();
}

static uint32_t bus_read(void *ctx, uint32_t addr, bool byte, bool *abort)
{
    *abort = true;
    return 0;
}

static void bus_write(void *ctx, uint32_t addr, uint32_t v, bool byte, bool *abort)
{
    *abort = true;
}

int main(int argc, char **argv)
{
    long count = argc > 1 ? atol(argv[1]) : 2000000;
    uint8_t *mem = aligned_alloc(4096, MEM_SIZE);
    static uintptr_t page[ARM2_PAGES];
    for (uint32_t p = 0; p < MEM_SIZE / ARM2_PAGE_SIZE; p++) {
        page[p] = (uintptr_t)(mem + p * ARM2_PAGE_SIZE) | ARM2_USER_R | ARM2_USER_W | ARM2_PRIV_R | ARM2_PRIV_W;
    }
    memset(mem, 0, MEM_SIZE);
    static arm2_t cpu;
    arm2_bus_t bus = { .read = bus_read, .write = bus_write };
    arm2_init(&cpu, &bus, page);
    uint64_t hash = 1469598103934665603ull;
    for (long n = 0; n < count; n++) {
        uint32_t op = 0xE0000000u | (rnd() & 0x01F00000u);          /* AL, opcode and S */
        op |= (rnd() % 15) << 16 | (rnd() % 15) << 12;                /* Rn, Rd: R0-R14 */
        switch (rnd() % 3) {
        case 0:                                                       /* immediate, rotated */
            op |= 0x02000000u | (rnd() & 0xFFF);
            break;
        case 1:                                                       /* Rm shifted by an immediate */
            op |= (rnd() & 0xF80) | (rnd() & 0x60) | (rnd() % 15);
            break;
        default:                                                      /* Rm shifted by Rs */
            op |= (rnd() % 15) << 8 | (rnd() & 0x60) | 0x10 | (rnd() % 15);
            break;
        }
        ((uint32_t *)mem)[0] = op;
        ((uint32_t *)mem)[1] = 0xEAFFFFFE;                            /* B . */
        arm2_reset(&cpu);
        for (int i = 0; i < 15; i++) {
            cpu.r[i] = value();
        }
        arm2_set_psr(&cpu, (rnd() & 0xF0000000u) | ARM2_I | ARM2_F | ARM2_SVC);
        cpu.pc = 0;
        arm2_flush(&cpu);
        arm2_run(&cpu, 12);
        for (int i = 0; i < 15; i++) {
            hash = (hash ^ cpu.r[i]) * 1099511628211ull;
        }
        hash = (hash ^ cpu.psr) * 1099511628211ull;
        if ((n + 1) % (count / 10) == 0) {
            printf("%9ld %016llx\n", n + 1, (unsigned long long)hash);
        }
    }
    return 0;
}
