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
    assert(nodes == count && count == holes && listed == bytes && bytes == space);
    assert(mask == occupied && short_count == (bins == 1 ? count : 0));
}

// Fill the former footer word and exercise all four neighbour combinations.
static void check_payload(void)
{
    for (unsigned mask = 0; mask < 4; ++mask) {
        mem_reset_brk();
        int rc = mm_init();
        assert(rc == 0);
        // Select physical neighbours independently of the split direction.
        static void *allocated[4];
        for (unsigned i = 0; i < 4; ++i) {
            allocated[i] = mm_malloc(28);
            assert(allocated[i] && GET_SIZE(HDRP(allocated[i])) == 32);
            for (unsigned j = i; j && (uintptr_t)allocated[j] < (uintptr_t)allocated[j - 1]; --j) {
                void *tmp = allocated[j];
                allocated[j] = allocated[j - 1];
                allocated[j - 1] = tmp;
            }
        }
        void *right = allocated[0], *left = allocated[2], *guard = allocated[3];
        unsigned char *mid = allocated[1];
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

// Cross multiple large slabs and reuse slots before moving one into a regular block.
static void check_large_slots(void)
{
    static unsigned char *p[83];
    mem_reset_brk();
    int rc = mm_init();
    assert(rc == 0);
    for (unsigned i = 0; i < 83; ++i) {
        p[i] = mm_malloc(3072);
        assert(p[i] && (uintptr_t)p[i] % DSIZE == 0);
        memset(p[i], i, 3072);
        check_space();
    }
    unsigned groups = 0;
    for (Slab *s = slabs; s; s = s->next) {
        assert(s->stride == 3072 && s->capacity <= 20);
        ++groups;
    }
    assert(groups >= 4);
    size_t before = mem_heapsize();
    for (unsigned i = 5; i < 83; i += 3) mm_free(p[i]);
    for (unsigned i = 5; i < 83; i += 3) {
        p[i] = mm_malloc(3072);
        assert(p[i] && mem_heapsize() == before);
        memset(p[i], i, 3072);
    }
    assert(owner(p[8]));
    p[8] = mm_realloc(p[8], 9216);
    assert(p[8] && !owner(p[8]));
    for (unsigned j = 0; j < 83; ++j) {
        unsigned i = j * 37 % 83;
        for (unsigned k = 0; k < 3072; ++k) assert(p[i][k] == i);
        mm_free(p[i]);
        check_space();
    }
    assert(!slabs && !partial && holes == 1);
}

// Reuse a lower address for a new slab. The older high slabs must remain visible.
static void check_slab_order(void)
{
    static void *big[64], *small[80];
    mem_reset_brk();
    int rc = mm_init();
    assert(rc == 0);
    void *hole = mm_malloc(24576);
    void *guard = mm_malloc(128);
    assert(hole && guard);
    for (unsigned i = 0; i < 64; ++i) {
        big[i] = mm_malloc(3072);
        assert(big[i]);
    }
    assert(descending && slabs && slabs->next);
    mm_free(hole);
    for (unsigned i = 0; i < 80; ++i) {
        small[i] = mm_malloc(48);
        assert(small[i]);
    }
    assert(!descending && owner(small[79]) == slabs);
    recent = NULL;
    assert(owner(big[63]) && !owner(guard));
    check_space();
    for (unsigned i = 0; i < 64; ++i) mm_free(big[i]);
    for (unsigned i = 0; i < 80; ++i) mm_free(small[i]);
    mm_free(guard);
    check_space();
    assert(!slabs && descending && holes == 1);
}

int main(void)
{
    static void *blocks[128];
    mem_init();
    check_payload();
    check_large_slots();
    check_slab_order();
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
        int last = 0;
        for (unsigned n = MINBLK; n <= 1048576; n += DSIZE) {
            int idx = list_index(n);
            assert(idx >= last && idx < LISTS);
            last = idx;
        }
        assert(last == LISTS - 1);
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
