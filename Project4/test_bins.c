/* Exercise uniform, mixed and reused bins without assuming the heap growth unit. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "mm.h"
#include "memlib.h"

static void *take(size_t bytes)
{
    void *ptr = mm_malloc(bytes);
    assert(ptr && (uintptr_t)ptr % 8 == 0);
    return ptr;
}

int main(void)
{
    mem_init();
    for (int pass = 0; pass < 3; ++pass) {
        mem_reset_brk();
        int rc = mm_init();
        assert(rc == 0);
        mm_free(take(32768));
        void *same[64];
        for (int i = 0; i < 64; ++i) {
            same[i] = take(296);
            take(128);
        }
        void *bigger = take(352);
        take(128);
        for (int i = 0; i < 64; ++i) mm_free(same[i]);
        /* Uniform list is too small, so the next request must use a larger bin. */
        void *other = take(328);
        mm_free(bigger);
        /* The newest, larger node must not obscure the exact fits behind it. */
        for (int i = 63; i >= 0; --i) {
            void *p = take(296);
            assert(p == same[i]);
        }
        void *p = take(352);
        assert(p == bigger);
        mm_free(other);
        /* A different size is now the first entry in the empty bin. */
        mm_free(bigger);
        p = take(352);
        assert(p == bigger);
    }
    puts("bin transitions passed");
    return 0;
}
