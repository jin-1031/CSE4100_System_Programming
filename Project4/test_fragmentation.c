/* White-box test. Compile this file with memlib.c, without a second mm.c. */
#include <assert.h>
#include "mm.c"

static void check_space(void)
{
    unsigned bytes = 0, count = 0, listed = 0, nodes = 0, mask = 0;
    char *p = origin + DSIZE;
    unsigned previous = PREV_USED;
    while (p < endp) {
        unsigned size = GET_SIZE(HDRP(p));
        assert(size >= MINBLK && size <= (unsigned)(endp - p));
        assert(PREV_FLAG(p) == previous);
        previous = GET_ALLOC(HDRP(p)) ? PREV_USED : 0;
        if (!GET_ALLOC(HDRP(p))) {
            assert(GET(FTRP(p)) == size);
            assert(GET_ALLOC(HDRP(NEXT_BLK(p))));
            bytes += size;
            ++count;
        }
        p += size;
    }
    assert(p == endp && GET(HDRP(p)) == PACK(0, 1 | previous));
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

// Fill the former footer word and exercise all four neighbour combinations.
static void check_payload(void)
{
    for (unsigned mask = 0; mask < 4; ++mask) {
        mem_reset_brk();
        int rc = mm_init();
        assert(rc == 0);
        void *left = mm_malloc(28);
        unsigned char *mid = mm_malloc(28);
        void *right = mm_malloc(28);
        void *guard = mm_malloc(28);
        assert(left && mid && right && guard);
        assert(GET_SIZE(HDRP(mid)) == 32);
        assert(NEXT_BLK(mid) == left && NEXT_BLK(right) == (char *)mid);
        memset(mid, 0xa5, 28);
        if (mask & 1) mm_free(left);
        if (mask & 2) mm_free(right);
        check_space();
        unsigned char *grown = mm_realloc(mid, mask == 3 ? 92 : 60);
        assert(grown);
        for (unsigned i = 0; i < 28; ++i) assert(grown[i] == 0xa5);
        check_space();
        if (!(mask & 1)) mm_free(left);
        if (!(mask & 2)) mm_free(right);
        mm_free(grown);
        mm_free(guard);
        check_space();
        assert(space == (unsigned)(endp - origin) - DSIZE);
    }
}

int main(void)
{
    static void *blocks[128];
    mem_init();
    check_payload();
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
