/* White-box test. Compile this file with memlib.c, without a second mm.c. */
#include <assert.h>
#include "mm.c"

static void check_space(void)
{
    unsigned bytes = 0, count = 0, listed = 0, nodes = 0, mask = 0;
    char *p = origin + DSIZE;
    while (p < endp) {
        unsigned size = GET_SIZE(HDRP(p));
        assert(size >= MINBLK && size <= (unsigned)(endp - p));
        assert(GET(HDRP(p)) == GET(FTRP(p)));
        if (!GET_ALLOC(HDRP(p))) {
            assert(GET_ALLOC(HDRP(NEXT_BLK(p))));
            bytes += size;
            ++count;
        }
        p += size;
    }
    assert(p == endp && GET(HDRP(p)) == PACK(0, 1));
    int bins = seg_list == &first_list ? 1 : LISTS;
    for (int i = 0; i < bins; ++i) {
        void *prev = NULL;
        for (void *b = seg_list[i]; b; b = SUCC_PTR(b)) {
            assert(nodes < count && PRED_PTR(b) == prev);
            assert(!GET_ALLOC(HDRP(b)) && list_index(GET_SIZE(HDRP(b))) == i);
            mask |= 1u << i;
            listed += GET_SIZE(HDRP(b));
            ++nodes;
            prev = b;
        }
    }
    assert(nodes == count && listed == bytes && bytes == space);
    assert(mask == occupied && short_count == (bins == 1 ? count : 0));
}

int main(void)
{
    static void *blocks[128];
    mem_init();
    for (int pass = 0; pass < 3; ++pass) {
        mem_reset_brk();
        int rc = mm_init();
        assert(rc == 0 && seg_list == &first_list);
        check_space();
        for (unsigned i = 0; i < 128; ++i) {
            blocks[i] = mm_malloc(8192 + i * 128);
            assert(blocks[i]);
            check_space();
        }
        for (unsigned i = 0; i < 16; i += 2) {
            mm_free(blocks[i]);
            check_space();
        }
        assert(short_count == 8);
        for (unsigned i = 0; i < 16; i += 2) {
            blocks[i] = mm_malloc(6144 + i * 32);
            assert(blocks[i] && seg_list != &first_list);
            check_space();
        }
        for (unsigned i = 0; i < 128; ++i) {
            mm_free(blocks[i * 53 % 128]);
            check_space();
        }
        for (unsigned i = 0; i < 128; ++i) {
            blocks[i] = mm_malloc(48);
            assert(blocks[i]);
            check_space();
        }
        for (unsigned i = 0; i < 128; ++i) {
            mm_free(blocks[i]);
            check_space();
        }
    }
    mem_deinit();
    puts("free-space accounting passed");
    return 0;
}
