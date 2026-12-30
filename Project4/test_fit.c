/* Run with the course's 32-bit memlib. Keep allocated guards between holes. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "mm.h"
#include "memlib.h"

static void *block(size_t bytes)
{
    void *p = mm_malloc(bytes);
    assert(p && (uintptr_t)p % 8 == 0);
    return p;
}

int main(void)
{
    mem_init();
    int rc = mm_init();
    assert(rc == 0);
    /* Keep all guards and test blocks in one extent regardless of growth policy. */
    mm_free(block(4096));

    /* Total block sizes 72, 88 and 112 share a bin. 160 is in the next. */
    void *small = block(64);
    block(128);
    void *best = block(80);
    block(128);
    void *large = block(104);
    block(128);
    void *next = block(152);
    block(128);

    mm_free(best);
    mm_free(large);
    mm_free(small);
    mm_free(next);

    void *a = block(72);  /* 80: skip 72 and choose 88 over 112 */
    void *b = block(112); /* 120: skip remaining candidates and use 160 */
    void *c = block(104); /* 112: exact fit */
    void *d = block(64);
    assert(a == best && c == large && d == small);
    /* A split can place the payload at either end of the selected block. */
    assert((uintptr_t)b >= (uintptr_t)next && (uintptr_t)b + 112 <= (uintptr_t)next + 152);
    puts("best-fit checks passed");
    return 0;
}
