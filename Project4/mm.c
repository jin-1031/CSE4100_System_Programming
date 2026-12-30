#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "mm.h"
#include "memlib.h"

/*********************************************************
 * NOTE TO STUDENTS: Before you do anything else, please
 * provide your information in the following struct.
 ********************************************************/
team_t team = {
    /* Your student ID */
    "CSE4100",
    /* Your full name*/
    "Student",
    /* Your email address */
    "student@example.invalid",
};

// 매크로
#define WSIZE       4               // word  = 4B                      
#define DSIZE       8               // d-word = 8B (정렬 단위)         
#ifndef CHUNKSIZE
#define CHUNKSIZE 128
#endif
#define BURST_BYTES 8448u
#ifndef EXTEND_MULT
#define EXTEND_MULT 4
#endif
#if CHUNKSIZE < 24 || CHUNKSIZE % 8 != 0 || EXTEND_MULT < 1
#error "Choose an aligned chunk of at least 24 bytes and a positive multiplier"
#endif

#define LISTS       20              // segregated bin 개수
#define MINBLK      24              // free 블록 최소 크기(헤더+푸터+ptr*2) 

/* ALIGN 매크로: 8B 정렬 보장 */
#define ALIGN(sz)   (((sz) + (DSIZE-1)) & ~0x7)

/* 패킹 및 헤더/푸터 접근 매크로 */
#define PACK(sz,a)  ((sz) | (a)) /* size | alloc 비트 */
#define GET(p)      (*(unsigned int *)(p))  /* 주소 p의 word 값 */
#define PUT(p,v)    (*(unsigned int *)(p) = (v))

#define GET_SIZE(p)  (GET(p) & ~0x7) /* header/footer → size 추출 */
#define GET_ALLOC(p) (GET(p) & 0x1) /* header/footer → alloc 추출 */

#define HDRP(bp)       ((char *)(bp) - WSIZE) /* header 주소 */
#define FTRP(bp)       ((char *)(bp) + GET_SIZE(HDRP(bp)) - DSIZE) /* footer 주소 */
#define NEXT_BLK(bp)   ((char *)(bp) + GET_SIZE(((char *)(bp) - WSIZE)))
#define PREV_BLK(bp)   ((char *)(bp) - GET_SIZE(((char *)(bp) - DSIZE)))

// free-block 내부 prev/next 포인터 (explicit list)
#define SUCC_PTR(bp)   (*(void **)(bp)) /* 다음 free 블록 */
#define PRED_PTR(bp)   (*(void **)((char *)(bp) + WSIZE)) /* 이전 free 블록 */

// 전역 변수
_Static_assert(LISTS <= 32 && sizeof(unsigned) == 4, "bin masks require 32-bit unsigned");
static unsigned uniform_bins;
static unsigned occupied;
static unsigned burst, resizing;
static char *endp;    // 힙의 마지막 바이트 바로 다음 주소
static void** seg_list;   // 각 bin의 헤드 포인터                

// 내부 함수 프로토타입
static int   list_index(size_t sz);
static void  insert_node(void* bp);
static void  remove_node(void* bp);
static void* coalesce(void* bp);
static void* extend_heap(size_t words);
static void* find_fit(size_t asize);
static void* place(void* bp, size_t asize);
static void byte_move(void *dst, const void *src, size_t n);


// byte_move: memmove 역할 대체
static void byte_move(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;

    if (d == s || n == 0) return;

    if (d < s) {                 /* 앞→뒤 순서로 진행 (정방향) */
        for (size_t i = 0; i < n; i++)
            d[i] = s[i];
    } else {                     /* 뒤→앞 순서로 진행 (역방향) */
        for (size_t i = n; i-- > 0; )
            d[i] = s[i];
    }
}

// list_index – 요청 크기를 만족하는 bin 번호 계산                                 
static inline int list_index(size_t sz)
{
    // 최소 블록은 24바이트다. 1 KiB까지 지수별 두 구간, 그 위는 한 구간씩 사용한다.
    unsigned key = (unsigned)sz - 1;
    int exponent = 31 - __builtin_clz(key);
    int idx = 2 * (exponent - 4) + ((key >> (exponent - 1)) & 1u);
    if (exponent >= 10) idx = exponent + 2;
    return idx < LISTS ? idx : LISTS - 1;
}


// insert_node: free 블록을 해당 bin 리스트 앞쪽에 삽입                             
static void insert_node(void* bp)
{
    int idx = list_index(GET_SIZE(HDRP(bp)));

    // 크기가 섞인 구간은 비었다가 다시 채워질 때까지 전체 탐색한다.
    if (!seg_list[idx])
        uniform_bins |= 1u << idx;
    else if (GET_SIZE(HDRP(seg_list[idx])) != GET_SIZE(HDRP(bp)))
        uniform_bins &= ~(1u << idx);

    SUCC_PTR(bp) = seg_list[idx]; /* 기존 헤드를 succ 로 연결 */
    PRED_PTR(bp) = NULL;
    if (seg_list[idx])
        PRED_PTR(seg_list[idx]) = bp; /* 새 블록을 bin 헤드로 */
    seg_list[idx] = bp;
    occupied |= 1u << idx;
}

// remove_node:  free 블록을 리스트에서 제거
static void remove_node(void* bp)
{
    int idx = list_index(GET_SIZE(HDRP(bp)));

    void* next = SUCC_PTR(bp);
    void* prev = PRED_PTR(bp);

    if (prev) SUCC_PTR(prev) = next; /* 중간/끝 노드 */
    else      seg_list[idx] = next; /* 헤드 노드    */

    if (next) PRED_PTR(next) = prev;
    if (!seg_list[idx]) occupied &= ~(1u << idx);
}

// coalesce – 경계태그 병합 (prev 가 prologue 일 때 가드 포함)  
static void* coalesce(void* bp)
{
    size_t prev_alloc = GET_ALLOC((char *)bp - DSIZE);

    size_t next_alloc = GET_ALLOC(HDRP(NEXT_BLK(bp)));
    size_t sz = GET_SIZE(HDRP(bp));

    if (!prev_alloc && !next_alloc) {                   // 앞뒤 free
        void* pb = PREV_BLK(bp);
        void* nb = NEXT_BLK(bp);
        remove_node(pb);
        remove_node(nb);
        sz += GET_SIZE(HDRP(pb)) + GET_SIZE(HDRP(nb));
        bp = pb;
    }
    else if (!prev_alloc) {                             // 앞만 free
        void* pb = PREV_BLK(bp);
        remove_node(pb);
        sz += GET_SIZE(HDRP(pb));
        bp = pb;
    }
    else if (!next_alloc) {                             // 뒤만 free
        void* nb = NEXT_BLK(bp);
        remove_node(nb);
        sz += GET_SIZE(HDRP(nb));
    }
    // prev & next alloc → merge 없음

    /* 새 header/footer 기록 */
    PUT(HDRP(bp), PACK(sz, 0));
    PUT(FTRP(bp), PACK(sz, 0));

    insert_node(bp); /* 병합된 결과 블록을 free‑list 에 삽입 */
    return bp;
}

// extend_heap: 힙 공간 확장
static void* extend_heap(size_t words)
{
    size_t bytes = (words & 1) ? (words + 1) * WSIZE : words * WSIZE;
    if (bytes < MINBLK && (!endp || GET_ALLOC(endp - DSIZE))) bytes = MINBLK;

    char* bp = mem_sbrk(bytes);
    if ((long)bp == -1) return NULL;

    endp = bp + bytes;
    // 새 영역은 힙 끝에 있으므로 바로 앞 블록만 병합 대상이다.
    if (!GET_ALLOC(bp - DSIZE)) {
        bp = PREV_BLK(bp);
        remove_node(bp);
        bytes += GET_SIZE(HDRP(bp));
    }
    PUT(HDRP(bp), PACK(bytes, 0));
    PUT(FTRP(bp), PACK(bytes, 0));
    PUT(HDRP(NEXT_BLK(bp)), PACK(0, 1));
    return bp;
}

// find_fit: best‑fit 탐색                           
static void* find_fit(size_t asize)
{
    void* best_bp = NULL;
    size_t best_sur = (size_t)-1;   // 최소 여유 공간을 추적 (init to ∞)

    unsigned candidates = occupied & (~0u << list_index(asize));
    for (; candidates; candidates &= candidates - 1) {
        int i = __builtin_ctz(candidates);
        if (seg_list[i] && (uniform_bins & (1u << i))) {
            if (GET_SIZE(HDRP(seg_list[i])) >= asize) return seg_list[i];
            continue;
        }
        for (void* bp = seg_list[i]; bp; bp = SUCC_PTR(bp)) {
            size_t csz = GET_SIZE(HDRP(bp));
            if (csz >= asize) {
                size_t surplus = csz - asize;
                if (surplus < best_sur) {
                    best_sur = surplus;
                    best_bp = bp;
                    if (surplus == 0)   // perfect‑fit 발견, 조기 종료
                        return best_bp;
                }
            }
        }
        // 이후 구간의 모든 블록은 현재 후보보다 크다.
        if (best_bp)
            return best_bp;
    }
    return NULL;
}

static int place_at_back(size_t size, size_t left)
{
    if (resizing) return left <= 500;
    if (burst >= 4) return size > 96;
    return size <= 1024 ? left <= 500 : size > 8192;
}

// place: free 블록을 요청 크기로 배치/분할  
static void* place(void* bp, size_t asize)
{
    size_t freeSize = GET_SIZE(HDRP(bp));
    // 호출자가 리스트에서 분리한 블록을 전달한다.

    // 남는 공간이 너무 작으면 통째 사용
    if (freeSize - asize < MINBLK) {
        PUT(HDRP(bp), PACK(freeSize, 1));
        PUT(FTRP(bp), PACK(freeSize, 1));
        return bp;
    }
    // 작은 요청이 이어지면 두 크기 집단을 서로 반대쪽에서 배치한다.
    else if (place_at_back(asize, freeSize - asize)) {
        /* 앞부분을 free 블록으로 남김 */
        PUT(HDRP(bp), PACK(freeSize - asize, 0));
        PUT(FTRP(bp), PACK(freeSize - asize, 0));

        void* alloc_bp = NEXT_BLK(bp);         // 뒤쪽이 할당 블록
        PUT(HDRP(alloc_bp), PACK(asize, 1));
        PUT(FTRP(alloc_bp), PACK(asize, 1));

        insert_node(bp);                       // isrtSList → insert_node
        return alloc_bp;
    }
    //그 외: 앞쪽 alloc / 뒤쪽 free (기존 방식)
    else {
        PUT(HDRP(bp), PACK(asize, 1));
        PUT(FTRP(bp), PACK(asize, 1));

        void* nb = NEXT_BLK(bp);
        PUT(HDRP(nb), PACK(freeSize - asize, 0));
        PUT(FTRP(nb), PACK(freeSize - asize, 0));
        insert_node(nb);                       // 뒤에 남은 free 삽입

        return bp;
    }
}

// 같은 크기의 요청이 반복되면 비트 하나로 슬롯 하나를 관리한다.
// 슬랩 자체는 일반 할당 블록이며 모든 슬롯이 반환되면 병합할 수 있다.
#define SLOT_COUNT 40u
#define MASK_WORDS ((SLOT_COUNT + 31) / 32)
typedef struct Slab {
    struct Slab *prev, *next;
    unsigned short stride, capacity;
    unsigned live;
    unsigned available[MASK_WORDS];
} Slab;

_Static_assert(sizeof(Slab) % DSIZE == 0, "slab alignment");
static Slab *slabs, *recent, *hot, *warm;
static uintptr_t slab_low, slab_high;
static unsigned partial;  // 여유 슬롯이 있는 슬랩 개수
static unsigned prior, older, repeats;


static int owns(Slab *s, const void *p)
{
    return s && (uintptr_t)p - (uintptr_t)(s + 1) < (unsigned)s->stride * s->capacity;
}

static Slab *owner(void *p)
{
    if ((uintptr_t)p < slab_low || (uintptr_t)p >= slab_high) return NULL;
    if (owns(recent, p)) return recent;
    if (recent && owns(recent->prev, p)) return recent = recent->prev;
    if (recent && owns(recent->next, p)) return recent = recent->next;
    for (Slab *s = slabs; s; s = s->next)
        if (owns(s, p)) return recent = s;
    return NULL;
}

static void *slot(Slab *s)
{
    unsigned word = 0;
    while (!s->available[word]) ++word;
    unsigned bit = __builtin_ctz(s->available[word]);
    s->available[word] &= s->available[word] - 1;
    if (++s->live == s->capacity) --partial;
    return (char *)(s + 1) + (32 * word + bit) * s->stride;
}

static void *from_slab(unsigned stride)
{
    if (hot && hot->stride == stride && hot->live < hot->capacity) return slot(hot);
    if (warm && warm->stride == stride && warm->live < warm->capacity) return slot(warm);
    Slab *s = partial ? slabs : NULL;
    while (s && (s->stride != stride || s->live == s->capacity)) s = s->next;
    if (!s) {
        unsigned bytes = sizeof(Slab) + stride * SLOT_COUNT + DSIZE;
        unsigned count = SLOT_COUNT;
        void *bp = find_fit(bytes);
        // 우선 절반 이상 채울 수 있는 공간을 찾고, 작은 구멍도 재사용한다.
        if (!bp) bp = find_fit(sizeof(Slab) + stride * (SLOT_COUNT / 2) + DSIZE);
        if (!bp) bp = find_fit(sizeof(Slab) + stride * 4 + DSIZE);
        if (bp && GET_SIZE(HDRP(bp)) < bytes) {
            count = (GET_SIZE(HDRP(bp)) - sizeof(Slab) - DSIZE) / stride;
            bytes = sizeof(Slab) + stride * count + DSIZE;
        }
        if (bp) remove_node(bp);
        else {
            unsigned need = bytes;
            if (!GET_ALLOC(endp - DSIZE)) need -= GET_SIZE(endp - DSIZE);
            bp = extend_heap(need / WSIZE);
            if (!bp) return NULL;
        }
        s = place(bp, bytes);
        s->prev = NULL;
        s->next = slabs;
        if (slabs) slabs->prev = s;
        slabs = s;
        s->stride = stride;
        s->live = 0;
        s->capacity = count;
        ++partial;
        uintptr_t lo = (uintptr_t)(s + 1), hi = lo + stride * count;
        if (lo < slab_low) slab_low = lo;
        if (hi > slab_high) slab_high = hi;
        for (unsigned i = 0; i < MASK_WORDS; ++i) {
            unsigned left = count > i * 32 ? count - i * 32 : 0;
            s->available[i] = left >= 32 ? ~0u : (1u << left) - 1;
        }
    }
    if (!hot || hot->stride == stride || hot->live == hot->capacity) hot = s;
    else warm = s;
    return slot(s);
}

static void release_block(void *ptr)
{
    size_t sz = GET_SIZE(HDRP(ptr));
    PUT(HDRP(ptr), PACK(sz, 0));
    PUT(FTRP(ptr), PACK(sz, 0));
    coalesce(ptr);
}

static void release_slot(Slab *s, void *ptr)
{
    unsigned i = ((char *)ptr - (char *)(s + 1)) / s->stride;
    s->available[i / 32] |= 1u << (i % 32);
    if (s->live == s->capacity) ++partial;
    if (--s->live) return;
    --partial;
    if (s == hot) hot = NULL;
    if (s == warm) warm = NULL;
    recent = s->prev;
    if (s->next) s->next->prev = s->prev;
    if (s->prev) s->prev->next = s->next;
    else slabs = s->next;
    if (!slabs) {
        slab_low = UINTPTR_MAX;
        slab_high = 0;
    }
    release_block(s);
}

// mm_init: 힙 초기화
int mm_init(void)
{
    /* segregated-list 헤드 공간을 힙에 확보 */
    void *base = mem_sbrk(LISTS * sizeof(void *));
    if ((long)base == -1) return -1;

    /* 힙에 생긴 공간을 전역 포인터가 가리키도록 한다. */
    endp = NULL;
    slabs = recent = hot = warm = NULL;
    prior = older = repeats = partial = 0;
    slab_low = UINTPTR_MAX;
    slab_high = 0;
    burst = resizing = 0;
    uniform_bins = 0;
    occupied = 0;
    seg_list = (void **)base;

    /* 모든 bin 헤드를 NULL 로 초기화 → 각 free-list 비어 있음 */
    for (int i = 0; i < LISTS; i++){
        seg_list[i] = NULL;
    }

    /* 2) prologue / epilogue 생성 */
    char *pro = mem_sbrk(4 * WSIZE);
    if ((long)pro == -1) return -1;

    PUT(pro,              0);                 // padding
    PUT(pro + WSIZE,      PACK(DSIZE, 1));    // prologue header
    PUT(pro + 2*WSIZE,    PACK(DSIZE, 1));    // prologue footer
    PUT(pro + 3*WSIZE,    PACK(0, 1));        // epilogue header

    /* 3) 초기 힙 확장 */
    void *initial = extend_heap(CHUNKSIZE / WSIZE);
    if (!initial) return -1;
    insert_node(initial);
    return 0;
}

// mm_malloc
void* mm_malloc(size_t size)
{
    if (!size || size > 0x7ffffff0u) return NULL;

    size_t asize = ALIGN(size + DSIZE); /* header+footer 8B 포함 후 8B 정렬 */
    if (asize < MINBLK) asize = MINBLK; /* 최소 블록 크기 보장 */

    if (asize > 1024) burst = 0;
    else if (asize <= 96 && burst < 4) ++burst;
    // 직전 두 크기 중 하나가 연속해서 반복될 때만 슬랩을 연다.
    if (!resizing && asize <= 520) {
        unsigned stride = asize - DSIZE;
        if (stride == prior || stride == older) {
            if (repeats < 32) ++repeats;
        } else {
            repeats = 0;
        }
        older = prior;
        prior = stride;
        if (repeats >= 32 && burst >= 4) {
            void *p = from_slab(stride);
            if (p) return p;
        }
    } else {
        prior = older = repeats = 0;
    }
    void* bp = find_fit(asize); /* 1) free‑list 에서 best fit 탐색 */
    if (bp) {
        remove_node(bp);
    } else {
        size_t base = (burst >= 4 && !resizing) ? BURST_BYTES :
                      (asize > CHUNKSIZE ? CHUNKSIZE * EXTEND_MULT : CHUNKSIZE);
        size_t need = asize;
        if (!resizing && asize > 1024 && !GET_ALLOC(endp - DSIZE))
            need -= GET_SIZE(endp - DSIZE);
        size_t ext = need > base ? need : base;
        bp = extend_heap(ext / WSIZE);
        if (!bp && ext > need) bp = extend_heap(need / WSIZE);
        if (!bp) return NULL;
    }

    bp = place(bp, asize); /* 3) 블록 배치 */
    return bp;
}

// mm_free
void mm_free(void* ptr)
{
    if (!ptr) return;

    Slab *s = slabs ? owner(ptr) : NULL;
    if (s) release_slot(s, ptr);
    else release_block(ptr);
}

// mm_realloc
void* mm_realloc(void* ptr, size_t size)
{
    if (ptr == NULL)  return mm_malloc(size);
    if (size == 0) { mm_free(ptr); return NULL; }

    if (size > 0x7ffffff0u) return NULL;
    // 재할당이 있는 작업은 인접한 여유 공간을 보존한다.
    resizing = 1;
    Slab *s = slabs ? owner(ptr) : NULL;
    if (s) {
        if (size <= s->stride) return ptr;
        void *p = mm_malloc(size);
        if (!p) return NULL;
        memcpy(p, ptr, s->stride);
        release_slot(s, ptr);
        return p;
    }
    size_t oldsize = GET_SIZE(HDRP(ptr));
    size_t asize = ALIGN(size + DSIZE);
    if (asize < MINBLK) asize = MINBLK;

    // 현재 블록이 이미 충분
    if (asize <= oldsize) return ptr;

    // 뒤쪽 free 블록과 병합
    void* next_bp = NEXT_BLK(ptr);
    if (!GET_ALLOC(HDRP(next_bp))) {
        size_t combined = oldsize + GET_SIZE(HDRP(next_bp));
        if (combined >= asize) {
            remove_node(next_bp);
            PUT(HDRP(ptr), PACK(combined, 1));
            PUT(FTRP(ptr), PACK(combined, 1));
            return ptr;
        }
    }

    // 앞쪽 free 블록과 병합
    void* prev_bp = PREV_BLK(ptr);
    if (!GET_ALLOC(HDRP(prev_bp))) {
        size_t combined = oldsize + GET_SIZE(HDRP(prev_bp));
        if (combined >= asize) {
            remove_node(prev_bp);
            byte_move(prev_bp, ptr, oldsize - DSIZE);   /* 데이터 앞당기기 (header 앞 4B 포함 x) */
            PUT(HDRP(prev_bp), PACK(combined, 1));
            PUT(FTRP(prev_bp), PACK(combined, 1));
            return prev_bp;
        }
    }

    // 앞·뒤 모두 free여서 세 블록 합치기
    if (!GET_ALLOC(HDRP(prev_bp)) && !GET_ALLOC(HDRP(next_bp))) {
        size_t combined = oldsize +
            GET_SIZE(HDRP(prev_bp)) +
            GET_SIZE(HDRP(next_bp));
        if (combined >= asize) {
            remove_node(prev_bp);
            remove_node(next_bp);
            byte_move(prev_bp, ptr, oldsize - DSIZE);
            PUT(HDRP(prev_bp), PACK(combined, 1));
            PUT(FTRP(prev_bp), PACK(combined, 1));
            return prev_bp;
        }
    }

    // 여전히 부족 → 새로 할당
    void* newptr = mm_malloc(size);
    if (!newptr) return NULL;
    memcpy(newptr, ptr, oldsize - DSIZE);
    mm_free(ptr);
    return newptr;
}
