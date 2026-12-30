/* Repeated small allocations, interleaved frees, realloc and heap reset. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "mm.h"
#include "memlib.h"

enum { N = 1024 };

static void check(unsigned char *p, size_t n, int id)
{
    assert(p && (uintptr_t)p % 8 == 0);
    for (size_t i = 0; i < n; ++i)
        assert(p[i] == (unsigned char)(id + i));
}

static void fill(unsigned char *p, size_t n, int id)
{
    assert(p && (uintptr_t)p % 8 == 0);
    for (size_t i = 0; i < n; ++i)
        p[i] = (unsigned char)(id + i);
}

int main(void)
{
    unsigned char *p[N];
    size_t len[N];
    mem_init();
    for (int pass = 0; pass < 32; ++pass) {
        mem_reset_brk();
        int rc = mm_init();
        assert(rc == 0);
        for (int i = 0; i < N; ++i) {
            len[i] = (i & 1) ? 97 + 13 * pass : 1 + 2 * pass;
            p[i] = mm_malloc(len[i]);
            fill(p[i], len[i], i);
        }
        for (int j = 0; j < N / 2; ++j) {
            int i = j * 773 % N;
            check(p[i], len[i], i);
            mm_free(p[i]);
        }
        for (int j = 0; j < N / 2; ++j) {
            int i = j * 773 % N;
            p[i] = mm_malloc(len[i]);
            fill(p[i], len[i], i);
        }
        for (int i = N - 1; i >= 0; --i) {
            check(p[i], len[i], i);
            if (i % 3 == 0) {
                size_t size = (i & 1) ? len[i] / 2 : len[i] + 1024;
                p[i] = mm_realloc(p[i], size);
                check(p[i], len[i] < size ? len[i] : size, i);
                len[i] = size;
                fill(p[i], len[i], i);
            }
        }
        for (int j = 0; j < N; ++j) {
            int i = j * 317 % N;
            check(p[i], len[i], i);
            mm_free(p[i]);
        }
        size_t before = mem_heapsize();
        void *large = mm_malloc(before / 2);
        assert(large && mem_heapsize() == before);
        mm_free(large);
    }
    mem_deinit();
    puts("slab reuse and realloc passed");
    return 0;
}
