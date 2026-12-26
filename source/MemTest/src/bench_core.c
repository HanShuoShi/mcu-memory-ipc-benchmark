/*
 * bench_core.c —— 与平台无关的测试引擎
 *
 * 用例：smoke（冒烟）、min_limit / max_limit（最小/最大极限）、
 *       throughput（吞吐）、latency（单次延迟分布）、stress（压力）、
 *       stability（稳定性）、fragment（外部碎片）、scenario_*（场景模拟）
 *
 * 所有用例只经由 Bench_Ops 调用被测实现；计时、arena、输出走 port_*。
 */
#include "bench.h"

#include <string.h>
#include <stdio.h>

#ifndef BENCH_ITERS
#define BENCH_ITERS 1
#endif
/* 目标板可整体缩小迭代次数（百分比），把整轮测试压到可接受时长 */
#ifndef BENCH_SCALE_PCT
#define BENCH_SCALE_PCT 100
#endif
/* 计时类用例重复次数：取最快一次，抑制桌面系统上的偶发抖动 */
#ifndef BENCH_REPS
#define BENCH_REPS 3
#endif
#define BENCH_OPS(n) ((uint32_t)(((uint64_t)(n) * (uint64_t)BENCH_SCALE_PCT) / 100ull))
#ifndef BENCH_LAT_SAMPLES
#define BENCH_LAT_SAMPLES 8192 /* 延迟样本上限 */
#endif

#define ARENA_GUARD 0x5Au

/* ------------------------------------------------------------------ */
/* 基础工具                                                            */
/* ------------------------------------------------------------------ */
static void* bench_memset(void* d, int c, size_t n)
{
    unsigned char* p = (unsigned char*)d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}

void bench_rng_seed(Bench_Rng* r, uint64_t seed)
{
    r->s = seed ? seed : 0x9E3779B97F4A7C15ull;
}

uint64_t bench_rng_next(Bench_Rng* r)
{
    uint64_t x = r->s;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    r->s = x;
    return x * 0x2545F4914F6CDD1Dull;
}

uint32_t bench_rng_range(Bench_Rng* r, uint32_t lo, uint32_t hi)
{
    if (hi <= lo) return lo;
    return lo + (uint32_t)(bench_rng_next(r) % (uint64_t)(hi - lo + 1u));
}

/* ------------------------------------------------------------------ */
/* JSON 输出                                                            */
/* ------------------------------------------------------------------ */
void bj_begin(Bench_Json* j, const char* case_name, const char* impl)
{
    j->len = (size_t)snprintf(j->buf, sizeof(j->buf), "{\"case\":\"%s\",\"impl\":\"%s\"",
                              case_name, impl);
    if (j->len >= sizeof(j->buf)) j->len = 0;
}

void bj_str(Bench_Json* j, const char* k, const char* v)
{
    if (j->len + 80 >= sizeof(j->buf)) return;
    j->len += (size_t)snprintf(j->buf + j->len, sizeof(j->buf) - j->len, ",\"%s\":\"%s\"", k, v);
}

void bj_int(Bench_Json* j, const char* k, long long v)
{
    if (j->len + 48 >= sizeof(j->buf)) return;
    j->len += (size_t)snprintf(j->buf + j->len, sizeof(j->buf) - j->len, ",\"%s\":%lld", k, v);
}

void bj_end(Bench_Json* j)
{
    if (j->len + 3 < sizeof(j->buf)) {
        j->buf[j->len++] = '}';
        j->buf[j->len] = 0;
    }
    port_puts(j->buf);
}

/* ------------------------------------------------------------------ */
/* arena：前后各留哨兵，越界立刻可见                                     */
/* ------------------------------------------------------------------ */
int bench_arena_create(Bench_Arena* a, size_t bytes, int external)
{
    size_t total = bytes + BENCH_GUARD_BYTES * 2;
    void* raw = port_arena_alloc(total, external);
    if (!raw) return -1;
    memset(a, 0, sizeof(*a));
    a->raw = raw;
    a->guard_lo = (unsigned char*)raw;
    a->base = (unsigned char*)raw + BENCH_GUARD_BYTES;
    a->bytes = bytes;
    a->guard_hi = a->base + bytes;
    a->external = external;
    bench_memset(a->guard_lo, ARENA_GUARD, BENCH_GUARD_BYTES);
    bench_memset(a->guard_hi, ARENA_GUARD, BENCH_GUARD_BYTES);
    return 0;
}

int bench_arena_check(const Bench_Arena* a)
{
    for (int i = 0; i < BENCH_GUARD_BYTES; i++) {
        if (a->guard_lo[i] != ARENA_GUARD || a->guard_hi[i] != ARENA_GUARD) return 1;
    }
    return 0;
}

void bench_arena_destroy(Bench_Arena* a)
{
    if (a->raw) port_arena_free(a->raw);
    a->raw = NULL;
}

/* ------------------------------------------------------------------ */
/* 定长排序 + 分位数                                                    */
/* ------------------------------------------------------------------ */
static void swap_u32(uint32_t* a, uint32_t* b) { uint32_t t = *a; *a = *b; *b = t; }

static void sort_u32(uint32_t* v, long n)   /* 堆排序，无递归、无 libc 依赖 */
{
    for (long i = n / 2 - 1; i >= 0; i--) {
        long root = i;
        for (;;) {
            long child = root * 2 + 1;
            if (child >= n) break;
            if (child + 1 < n && v[child] < v[child + 1]) child++;
            if (v[root] >= v[child]) break;
            swap_u32(&v[root], &v[child]);
            root = child;
        }
    }
    for (long end = n - 1; end > 0; end--) {
        swap_u32(&v[0], &v[end]);
        long root = 0;
        for (;;) {
            long child = root * 2 + 1;
            if (child >= end) break;
            if (child + 1 < end && v[child] < v[child + 1]) child++;
            if (v[root] >= v[child]) break;
            swap_u32(&v[root], &v[child]);
            root = child;
        }
    }
}

static uint32_t pct_u32(const uint32_t* sorted, long n, int p)
{
    long idx;
    if (n <= 0) return 0;
    idx = (long)((long long)(n - 1) * p / 100);
    if (idx < 0) idx = 0;
    if (idx >= n) idx = n - 1;
    return sorted[idx];
}

/* ------------------------------------------------------------------ */
/* 工作负载引擎                                                        */
/* ------------------------------------------------------------------ */
typedef struct
{
    void*    p;
    uint32_t sz;
    uint32_t tag;
    uint32_t expire;
} Slot;

/* 统一 realloc 调用：有原生接口用原生，否则用 realloc_old（alloc+copy+free） */
static void* wl_realloc(const Bench_Ops* ops, void* p, size_t oldn, size_t newn)
{
    if (ops->realloc) return ops->realloc(p, newn);
    if (ops->realloc_old) return ops->realloc_old(p, oldn, newn);
    return NULL;
}

/* TTL 过期用小顶堆维护，避免每步扫描全部槽位歪曲计时 */
typedef struct
{
    uint32_t* idx;
    uint32_t* exp;
    int       n;
    int       cap;
} ExpHeap;

static void eh_swap(ExpHeap* h, int a, int b)
{
    uint32_t ti = h->idx[a], te = h->exp[a];
    h->idx[a] = h->idx[b]; h->exp[a] = h->exp[b];
    h->idx[b] = ti;        h->exp[b] = te;
}

static void eh_push(ExpHeap* h, uint32_t idx, uint32_t exp)
{
    int i;
    if (h->n >= h->cap) return;
    i = h->n++;
    h->idx[i] = idx; h->exp[i] = exp;
    while (i > 0) {
        int p = (i - 1) / 2;
        if (h->exp[p] <= h->exp[i]) break;
        eh_swap(h, p, i);
        i = p;
    }
}

static int eh_pop(ExpHeap* h, uint32_t* idx, uint32_t* exp)
{
    int i = 0;
    if (h->n <= 0) return 0;
    *idx = h->idx[0]; *exp = h->exp[0];
    h->n--;
    if (h->n > 0) {
        h->idx[0] = h->idx[h->n];
        h->exp[0] = h->exp[h->n];
        for (;;) {
            int l = i * 2 + 1, r = l + 1, m = i;
            if (l < h->n && h->exp[l] < h->exp[m]) m = l;
            if (r < h->n && h->exp[r] < h->exp[m]) m = r;
            if (m == i) break;
            eh_swap(h, i, m);
            i = m;
        }
    }
    return 1;
}

typedef struct
{
    uint32_t nslots;
    uint32_t ops;
    uint32_t size_min, size_max;
    int      dist;        /* 0 均匀 1 对数均匀(偏小) 2 双峰 */
    uint32_t alloc_pct, free_pct, realloc_pct;
    int      verify;
    int      use_ttl;
    uint32_t ttl_min, ttl_max;
    uint32_t growth_step;

    uint64_t total_ns;
    uint64_t cycles;
    uint64_t n_alloc, n_free, n_realloc, n_fail, n_realloc_fail;
    uint64_t peak_live_bytes, peak_live, final_live;
    uint64_t alive_bytes;
    uint64_t peak_block;
    uint64_t corrupt;
    uint32_t lat[BENCH_LAT_SAMPLES];
    uint32_t lat_n;
} Workload;

/* 按 arena 大小与平均对象大小推活动块数，使工作集约为堆的 55%，
 * 避免用例本身造成的"假失败"，让不同实现比的是分配器而不是堆容量 */
static uint32_t slots_for(size_t pool, uint32_t mean_size, uint32_t cap)
{
    size_t s = (size_t)((double)pool * 0.55 / (double)(mean_size ? mean_size : 1));
    if (s < 8) s = 8;
    if (s > cap) s = cap;
    return (uint32_t)s;
}

static uint32_t pick_size(Workload* w, Bench_Rng* rng)
{
    if (w->size_max <= w->size_min) return w->size_min;
    if (w->dist == 1) {
        uint32_t lo = w->size_min, hi = w->size_max, l = 0, h = 0;
        uint64_t v, b, s;
        for (uint32_t t = lo; t > 1; t >>= 1) l++;
        for (uint32_t t = hi; t > 1; t >>= 1) h++;
        v = bench_rng_range(rng, l, h);
        b = 1ull << v;
        s = b + bench_rng_next(rng) % (b ? b : 1);
        if (s < lo) s = lo;
        if (s > hi) s = hi;
        return (uint32_t)s;
    }
    if (w->dist == 2) {
        uint32_t mid = (w->size_min + w->size_max) / 2;
        if (bench_rng_range(rng, 0, 99) < 70) return bench_rng_range(rng, w->size_min, mid);
        return bench_rng_range(rng, mid + 1, w->size_max);
    }
    return bench_rng_range(rng, w->size_min, w->size_max);
}

static void stamp_slot(Slot* s)
{
    if (!s->p || s->sz == 0) return;
    ((unsigned char*)s->p)[0] = (unsigned char)s->tag;
    ((unsigned char*)s->p)[s->sz - 1] = (unsigned char)(s->tag ^ 0x3C);
}

static int verify_slot(Slot* s)
{
    if (!s->p || s->sz == 0) return 1;
    if (((unsigned char*)s->p)[0] != (unsigned char)s->tag) return 0;
    if (((unsigned char*)s->p)[s->sz - 1] != (unsigned char)(s->tag ^ 0x3C)) return 0;
    return 1;
}

static int run_workload(const Bench_Ops* ops, Workload* w, uint64_t seed)
{
    Bench_Rng rng;
    Slot* slot;
    ExpHeap eh;
    uint32_t tick = 0;
    uint32_t live = 0;
    uint64_t t0, t1;

    if (w->nslots == 0) w->nslots = 1;
    slot = (Slot*)port_arena_alloc(sizeof(Slot) * w->nslots, 0);
    if (!slot) return -1;
    memset(slot, 0, sizeof(Slot) * w->nslots);

    memset(&eh, 0, sizeof(eh));
    if (w->use_ttl) {
        eh.cap = (int)w->nslots;
        eh.idx = (uint32_t*)port_arena_alloc(sizeof(uint32_t) * w->nslots, 0);
        eh.exp = (uint32_t*)port_arena_alloc(sizeof(uint32_t) * w->nslots, 0);
        if (!eh.idx || !eh.exp) { eh.cap = 0; }
    }

    bench_rng_seed(&rng, seed);
    t0 = port_now_ns();

    for (uint32_t i = 0; i < w->ops; i++) {
        uint32_t pick = (uint32_t)(bench_rng_next(&rng) % w->nslots);
        uint32_t r = (uint32_t)(bench_rng_next(&rng) % 100u);
        uint64_t c = 0;
        int timed;

        tick++;

        /* 场景模式：回收所有已过期的块（小顶堆，O(log n) 摊还） */
        if (w->use_ttl && eh.cap) {
            uint32_t si, se;
            while (eh.n > 0 && eh.exp[0] <= tick) {
                eh_pop(&eh, &si, &se);
                if (si < w->nslots && slot[si].p && slot[si].expire == se) {
                    if (w->verify && !verify_slot(&slot[si])) w->corrupt++;
                    ops->free(slot[si].p);
                    w->alive_bytes -= slot[si].sz;
                    slot[si].p = NULL;
                    slot[si].expire = 0;
                    w->n_free++;
                    live--;
                }
            }
        }

        timed = (w->lat_n < BENCH_LAT_SAMPLES);
        if (timed) c = port_cycles();

        if (slot[pick].p == NULL) {
            uint32_t sz = pick_size(w, &rng);
            void* p;
            if (!w->use_ttl && r >= w->alloc_pct) {
                /* 抽到"释放"但槽已空：按申请处理，保持节奏 */
            }
            p = ops->alloc(sz);
            if (p) {
                w->n_alloc++;
                w->alive_bytes += sz;
                live++;
                slot[pick].p = p;
                slot[pick].sz = sz;
                slot[pick].tag = (uint32_t)(0xA5u + (((uintptr_t)p >> 4) & 0x3Fu)) ^ (sz & 0xFFu);
                if (w->use_ttl) {
                    slot[pick].expire = tick + bench_rng_range(&rng, w->ttl_min, w->ttl_max);
                    if (eh.cap) eh_push(&eh, pick, slot[pick].expire);
                }
                if (w->verify) stamp_slot(&slot[pick]);
                if (w->peak_block < sz) w->peak_block = sz;
                if (w->alive_bytes > w->peak_live_bytes) w->peak_live_bytes = w->alive_bytes;
                if (live > w->peak_live) w->peak_live = live;
            } else {
                w->n_fail++;
            }
        } else if (!w->use_ttl && r < w->alloc_pct + w->free_pct) {
            if (w->verify && !verify_slot(&slot[pick])) w->corrupt++;
            ops->free(slot[pick].p);
            w->alive_bytes -= slot[pick].sz;
            slot[pick].p = NULL;
            w->n_free++;
            live--;
        } else {
            uint32_t nsz;
            void* np;
            if (w->growth_step) nsz = slot[pick].sz + w->growth_step;
            else                 nsz = slot[pick].sz + slot[pick].sz / 2u + 1u;
            if (nsz > w->size_max) nsz = w->size_max;
            if (nsz < w->size_min) nsz = w->size_min;
            np = wl_realloc(ops, slot[pick].p, slot[pick].sz, nsz);
            if (np) {
                w->n_realloc++;
                w->alive_bytes -= slot[pick].sz;
                w->alive_bytes += nsz;
                slot[pick].p = np;
                slot[pick].sz = nsz;
                slot[pick].tag = (uint32_t)(0xA5u + (((uintptr_t)np >> 4) & 0x3Fu)) ^ (nsz & 0xFFu);
                if (w->verify) stamp_slot(&slot[pick]);
                if (w->alive_bytes > w->peak_live_bytes) w->peak_live_bytes = w->alive_bytes;
                if (w->peak_block < nsz) w->peak_block = nsz;
            } else {
                w->n_realloc_fail++;
            }
        }

        if (timed) {
            c = port_cycles() - c;
            w->lat[w->lat_n++] = (uint32_t)c;
        }
    }

    t1 = port_now_ns();

    for (uint32_t k = 0; k < w->nslots; k++) {
        if (slot[k].p) {
            w->final_live++;
            if (w->verify && !verify_slot(&slot[k])) w->corrupt++;
            ops->free(slot[k].p);
            slot[k].p = NULL;
        }
    }
    w->alive_bytes = 0;
    w->total_ns = t1 - t0;
    w->cycles = 0;

    if (eh.idx) port_arena_free(eh.idx);
    if (eh.exp) port_arena_free(eh.exp);
    port_arena_free(slot);
    return 0;
}

/* 同一种子重复跑，取总耗时最短的一次（环境抖动只会让某次变慢） */
static void run_workload_best(const Bench_Ops* ops, Workload* w, uint64_t seed)
{
    static Workload best;
    int have = 0;
    for (int r = 0; r < BENCH_REPS; r++) {
        run_workload(ops, w, seed);
        if (!have || w->total_ns < best.total_ns) {
            best = *w;
            have = 1;
        }
    }
    *w = best;
}

/* ------------------------------------------------------------------ */
/* 用例实现                                                            */
/* ------------------------------------------------------------------ */
static void emit_latency(Bench_Json* j, Workload* w)
{
    if (w->lat_n == 0) { bj_int(j, "lat_n", 0); return; }
    sort_u32(w->lat, (long)w->lat_n);
    bj_int(j, "lat_n", (long long)w->lat_n);
    bj_int(j, "p50_cyc", pct_u32(w->lat, (long)w->lat_n, 50));
    bj_int(j, "p90_cyc", pct_u32(w->lat, (long)w->lat_n, 90));
    bj_int(j, "p99_cyc", pct_u32(w->lat, (long)w->lat_n, 99));
    bj_int(j, "p999_cyc", pct_u32(w->lat, (long)w->lat_n, 999));
    bj_int(j, "max_cyc", pct_u32(w->lat, (long)w->lat_n, 100));
    bj_int(j, "min_cyc", pct_u32(w->lat, (long)w->lat_n, 0));
}

/* 1. 冒烟 */
static int case_smoke(const Bench_Ops* ops, size_t pool)
{
    static const uint32_t sizes[8] = { 8, 16, 24, 32, 64, 128, 256, 512 };
    Bench_Json j;
    void* p[8];
    size_t bad_align = 0, bad_data = 0, fails = 0, oks = 0;
    size_t avail0 = 0, avail1 = 0;
    int i;

    bj_begin(&j, "smoke", ops->name);
    bj_int(&j, "pool", (long long)pool);
    if (ops->avail) avail0 = ops->avail();

    for (i = 0; i < 8; i++) {
        p[i] = ops->alloc(sizes[i]);
        if (!p[i]) { fails++; continue; }
        oks++;
        if (((uintptr_t)p[i] & (sizeof(void*) - 1)) != 0) bad_align++;
        memset(p[i], 0x11 + i, sizes[i]);
    }
    for (i = 0; i < 8; i++) {
        unsigned char* q = (unsigned char*)p[i];
        if (!q) continue;
        for (uint32_t k = 0; k < sizes[i]; k++) {
            if (q[k] != (unsigned char)(0x11 + i)) { bad_data++; break; }
        }
    }
    if (p[3]) {
        unsigned char first = ((unsigned char*)p[3])[0];
        void* np = wl_realloc(ops, p[3], sizes[3], 4096);
        if (np) {
            p[3] = np;
            if (((unsigned char*)np)[0] != first) bad_data++;
            memset(np, 0x77, 4096);
        } else fails++;
    }
    for (i = 0; i < 8; i++) if (p[i]) ops->free(p[i]);
    if (ops->avail) avail1 = ops->avail();

    bj_int(&j, "alloc_ok", (long long)oks);
    bj_int(&j, "alloc_fail", (long long)fails);
    bj_int(&j, "bad_align", (long long)bad_align);
    bj_int(&j, "bad_data", (long long)bad_data);
    bj_int(&j, "avail_before", (long long)avail0);
    bj_int(&j, "avail_after", (long long)avail1);
    bj_int(&j, "leak_bytes", (long long)(avail0 > avail1 ? avail0 - avail1 : 0));
    bj_int(&j, "pass", (bad_align == 0 && bad_data == 0 && fails == 0) ? 1 : 0);
    bj_end(&j);
    return 0;
}

/* 2. 最小极限 */
static int case_min_limit(const Bench_Ops* ops, size_t pool)
{
    Bench_Json j;
    size_t first_ok = 0, max_overhead = 0, min_overhead = (size_t)-1;
    size_t bs1 = 0, bs8 = 0, bs16 = 0, bs32 = 0, bs64 = 0;
    size_t overlap = 0;

    bj_begin(&j, "min_limit", ops->name);
    bj_int(&j, "pool", (long long)pool);

    for (size_t n = 1; n <= 64; n++) {
        void* p = ops->alloc(n);
        if (!p) continue;
        if (!first_ok) first_ok = n;
        if (ops->block_size) {
            size_t b = ops->block_size(p);
            if (b > n && b - n > max_overhead) max_overhead = b - n;
            if (b >= n && b - n < min_overhead) min_overhead = b - n;
            if (n == 1) bs1 = b;
            if (n == 8) bs8 = b;
            if (n == 16) bs16 = b;
            if (n == 32) bs32 = b;
            if (n == 64) bs64 = b;
        }
        memset(p, 0x5A, n);
        ops->free(p);
    }
    {
        void* z = ops->alloc(0);
        if (z) ops->free(z);
    }
    {
        void* a = ops->alloc(64);
        void* b = ops->alloc(64);
        if (a && b) {
            uintptr_t ua = (uintptr_t)a, ub = (uintptr_t)b;
            if (ub > ua && ub - ua < 64) overlap = 64 - (ub - ua);
            if (ua > ub && ua - ub < 64) overlap = 64 - (ua - ub);
        }
        if (a) ops->free(a);
        if (b) ops->free(b);
    }

    bj_int(&j, "min_alloc_ok", (long long)first_ok);
    bj_int(&j, "bs_1", (long long)bs1);
    bj_int(&j, "bs_8", (long long)bs8);
    bj_int(&j, "bs_16", (long long)bs16);
    bj_int(&j, "bs_32", (long long)bs32);
    bj_int(&j, "bs_64", (long long)bs64);
    bj_int(&j, "head_overhead_min", min_overhead == (size_t)-1 ? -1 : (long long)min_overhead);
    bj_int(&j, "head_overhead_max", (long long)max_overhead);
    bj_int(&j, "overlap_bytes", (long long)overlap);
    bj_int(&j, "pass", (first_ok != 0 && overlap == 0) ? 1 : 0);
    bj_end(&j);
    return 0;
}

/* 3. 最大极限 */
static int case_max_limit(const Bench_Ops* ops, size_t pool)
{
    Bench_Json j;
    size_t lo, hi, largest_ok = 0;
    size_t fill32 = 0, fill24 = 0, fill16 = 0;
    void** acc;
    int n = 0;

    acc = (void**)port_arena_alloc(sizeof(void*) * 4096, 0);
    if (!acc) return -1;

    bj_begin(&j, "max_limit", ops->name);
    bj_int(&j, "pool", (long long)pool);

    lo = 1; hi = pool;
    while (lo <= hi && lo != 0) {
        size_t mid = lo + (hi - lo) / 2;
        void* p = ops->alloc(mid);
        if (p) {
            largest_ok = mid;
            ops->free(p);
            if (mid == hi) break;
            lo = mid + 1;
        } else {
            if (mid <= 1) break;
            hi = mid - 1;
        }
    }
    if (largest_ok) {
        void* big = ops->alloc(largest_ok);
        if (big) { memset(big, 0x33, largest_ok); ops->free(big); }
    }

    for (;;) {
        void* p;
        if (n >= 4096) break;
        p = ops->alloc(32);
        if (!p) break;
        acc[n++] = p;
        fill32 += 32;
    }
    for (int i = 0; i < n; i++) ops->free(acc[i]);
    n = 0;
    for (;;) {
        void* p;
        if (n >= 4096) break;
        p = ops->alloc(24);
        if (!p) break;
        acc[n++] = p;
        fill24 += 24;
    }
    for (int i = 0; i < n; i++) ops->free(acc[i]);
    n = 0;
    for (;;) {
        void* p;
        if (n >= 4096) break;
        p = ops->alloc(16);
        if (!p) break;
        acc[n++] = p;
        fill16 += 16;
    }
    for (int i = 0; i < n; i++) ops->free(acc[i]);

    bj_int(&j, "largest_single", (long long)largest_ok);
    bj_int(&j, "largest_pct_x10", (long long)(pool ? (largest_ok * 1000ull) / pool : 0));
    bj_int(&j, "fill16_bytes", (long long)fill16);
    bj_int(&j, "fill24_bytes", (long long)fill24);
    bj_int(&j, "fill32_bytes", (long long)fill32);
    bj_int(&j, "fill32_pct_x10", (long long)(pool ? (fill32 * 1000ull) / pool : 0));
    bj_int(&j, "pass", largest_ok > 0 ? 1 : 0);
    bj_end(&j);
    port_arena_free(acc);
    return 0;
}

/* 4. 吞吐 */
static int case_throughput(const Bench_Ops* ops, size_t pool)
{
    static Workload w;
    Bench_Json j;
    int rc;

    memset(&w, 0, sizeof(w));
    w.nslots = slots_for(pool, 630, 512);
    w.ops = BENCH_OPS(400000);
    w.size_min = 16;
    w.size_max = 2048;
    w.dist = 1;
    w.alloc_pct = 50;
    w.free_pct = 30;
    w.realloc_pct = 20;
    run_workload_best(ops, &w, 0x9E3779B97F4A7C15ull);
    rc = 0;

    bj_begin(&j, "throughput_mixed", ops->name);
    bj_int(&j, "pool", (long long)pool);
    bj_int(&j, "ops", (long long)w.ops);
    bj_int(&j, "total_ns", (long long)w.total_ns);
    bj_int(&j, "ns_per_op_x100", (long long)(w.ops ? (w.total_ns * 100ull) / w.ops : 0));
    bj_int(&j, "n_alloc", (long long)w.n_alloc);
    bj_int(&j, "n_free", (long long)w.n_free);
    bj_int(&j, "n_realloc", (long long)w.n_realloc);
    bj_int(&j, "n_fail", (long long)w.n_fail);
    bj_int(&j, "peak_bytes", (long long)w.peak_live_bytes);
    bj_int(&j, "corrupt", (long long)w.corrupt);
    bj_int(&j, "rc", rc);
    bj_end(&j);

    {
        static const uint32_t sizes[] = { 16, 32, 64, 128, 256, 1024 };
        for (unsigned s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
            void* blk[32];
            uint64_t t0, t1;
            uint32_t rounds = BENCH_OPS(20000);
            int ok = 1;
            t0 = port_now_ns();
            for (int rep = 0; rep < BENCH_REPS; rep++) {
                uint64_t r0 = port_now_ns();
                for (uint32_t r = 0; r < rounds && ok; r++) {
                    for (int i = 0; i < 32; i++) {
                        blk[i] = ops->alloc(sizes[s]);
                        if (!blk[i]) { ok = 0; break; }
                        ((volatile char*)blk[i])[0] = (char)i;
                    }
                    for (int i = 0; i < 32 && ok; i++) ops->free(blk[i]);
                }
                {
                    uint64_t r1 = port_now_ns();
                    if (rep == 0 || (r1 - r0) < (t1 - t0)) { t0 = r0; t1 = r1; }
                }
            }
            bj_begin(&j, "throughput_fixed", ops->name);
            bj_int(&j, "pool", (long long)pool);
            bj_int(&j, "size", (long long)sizes[s]);
            bj_int(&j, "pairs", (long long)rounds * 32ull);
            bj_int(&j, "total_ns", (long long)(t1 - t0));
            bj_int(&j, "ns_per_pair_x100",
                   (long long)((t1 - t0) * 100ull / (rounds ? rounds * 32ull : 1ull)));
            bj_int(&j, "ok", ok);
            bj_end(&j);
        }
    }

    {
        static const uint32_t counts[] = { 8, 16, 32, 64, 128, 256 };
        for (unsigned c = 0; c < sizeof(counts) / sizeof(counts[0]); c++) {
            memset(&w, 0, sizeof(w));
            w.nslots = counts[c];
            w.ops = BENCH_OPS(60000);
            w.size_min = 16;
            w.size_max = 512;
            w.dist = 1;
            w.alloc_pct = 50;
            w.free_pct = 30;
            w.realloc_pct = 20;
            run_workload_best(ops, &w, 0x1234567890ABCDEFull);
            bj_begin(&j, "scale", ops->name);
            bj_int(&j, "pool", (long long)pool);
            bj_int(&j, "live_blocks", (long long)counts[c]);
            bj_int(&j, "ns_per_op_x100", (long long)(w.ops ? (w.total_ns * 100ull) / w.ops : 0));
            bj_int(&j, "n_fail", (long long)w.n_fail);
            bj_end(&j);
        }
    }
    return 0;
}

/* 5. 延迟分布 */
static int case_latency(const Bench_Ops* ops, size_t pool)
{
    static Workload w;
    Bench_Json j;

    memset(&w, 0, sizeof(w));
    w.nslots = slots_for(pool, 300, 256);
    w.ops = BENCH_OPS(40000);
    if (w.ops > (uint32_t)BENCH_LAT_SAMPLES) w.ops = (uint32_t)BENCH_LAT_SAMPLES;
    w.size_min = 16;
    w.size_max = 512;
    w.dist = 1;
    w.alloc_pct = 50;
    w.free_pct = 30;
    w.realloc_pct = 20;
    run_workload_best(ops, &w, 0xDEADBEEFCAFEull);
    /* 扣除两次 port_cycles() 之间的固定开销 */
    {
        uint64_t best = ~0ull;
        uint32_t ov;
        for (int i = 0; i < 128; i++) {
            uint64_t a = port_cycles();
            uint64_t b = port_cycles();
            if (b - a < best) best = b - a;
        }
        ov = (uint32_t)best;
        for (uint32_t i = 0; i < w.lat_n; i++) {
            w.lat[i] = (w.lat[i] > ov) ? (w.lat[i] - ov) : 1u;
        }
    }

    bj_begin(&j, "latency", ops->name);
    bj_int(&j, "pool", (long long)pool);
    bj_int(&j, "ops", (long long)w.ops);
    bj_int(&j, "total_ns", (long long)w.total_ns);
    emit_latency(&j, &w);
    bj_end(&j);
    return 0;
}

/* 6. 压力 */
static int case_stress(const Bench_Ops* ops, size_t pool)
{
    static Workload w;
    Bench_Json j;

    memset(&w, 0, sizeof(w));
    w.nslots = slots_for(pool, 980, 1024);
    w.ops = BENCH_OPS(1500000);
    w.size_min = 8;
    w.size_max = 4096;
    w.dist = 1;
    w.alloc_pct = 50;
    w.free_pct = 35;
    w.realloc_pct = 15;
    w.verify = 1;
    run_workload_best(ops, &w, 0x5DEECE66Dull);

    bj_begin(&j, "stress", ops->name);
    bj_int(&j, "pool", (long long)pool);
    bj_int(&j, "ops", (long long)w.ops);
    bj_int(&j, "total_ns", (long long)w.total_ns);
    bj_int(&j, "n_alloc", (long long)w.n_alloc);
    bj_int(&j, "n_free", (long long)w.n_free);
    bj_int(&j, "n_realloc", (long long)w.n_realloc);
    bj_int(&j, "n_fail", (long long)w.n_fail);
    bj_int(&j, "n_realloc_fail", (long long)w.n_realloc_fail);
    bj_int(&j, "corrupt", (long long)w.corrupt);
    bj_int(&j, "peak_bytes", (long long)w.peak_live_bytes);
    bj_int(&j, "peak_live", (long long)w.peak_live);
    bj_int(&j, "fail_rate_ppm", (long long)(w.ops ? (w.n_fail * 1000000ull) / w.ops : 0));
    bj_int(&j, "pass", (w.corrupt == 0) ? 1 : 0);
    bj_end(&j);
    return 0;
}

/* 7. 稳定性 */
static int case_stability(const Bench_Ops* ops, size_t pool)
{
    enum { WINDOWS = 6 };
    Bench_Json j;
    uint64_t window_ns[WINDOWS];
    uint64_t avail_after[WINDOWS];
    uint64_t avail0 = 0;
    uint32_t ops_per_window = BENCH_OPS(120000);

    if (ops->avail) avail0 = ops->avail();

    for (int k = 0; k < WINDOWS; k++) {
        static Workload w;
        memset(&w, 0, sizeof(w));
        w.nslots = slots_for(pool, 630, 512);
        w.ops = ops_per_window;
        w.size_min = 16;
        w.size_max = 2048;
        w.dist = 1;
        w.alloc_pct = 50;
        w.free_pct = 30;
        w.realloc_pct = 20;
        run_workload(ops, &w, 0xABCDEF0123456789ull + (uint64_t)k);
        window_ns[k] = w.total_ns;
        avail_after[k] = ops->avail ? (uint64_t)ops->avail() : 0;
    }

    bj_begin(&j, "stability", ops->name);
    bj_int(&j, "pool", (long long)pool);
    bj_int(&j, "windows", WINDOWS);
    bj_int(&j, "ops_per_window", (long long)ops_per_window);
    bj_int(&j, "avail_before", (long long)avail0);
    for (int k = 0; k < WINDOWS; k++) {
        char key[24];
        snprintf(key, sizeof(key), "w%d_ns", k);
        bj_int(&j, key, (long long)window_ns[k]);
        snprintf(key, sizeof(key), "w%d_avail", k);
        bj_int(&j, key, (long long)avail_after[k]);
    }
    bj_int(&j, "drift_x100",
           (long long)(window_ns[0] ? (window_ns[WINDOWS - 1] * 100ull) / window_ns[0] : 0));
    bj_int(&j, "end_leak",
           (long long)((avail0 && avail_after[WINDOWS - 1] < avail0) ? avail0 - avail_after[WINDOWS - 1] : 0));
    bj_end(&j);
    return 0;
}

/* 8. 碎片 */
static int case_fragment(const Bench_Ops* ops, size_t pool)
{
    enum { MAXB = 1024 };
    void* blk[MAXB];
    Bench_Rng rng;
    Bench_Json j;
    size_t largest = 0, refill = 0, used_before = 0;
    int n = 0, first_fill = 0;

    bj_begin(&j, "fragment", ops->name);
    bj_int(&j, "pool", (long long)pool);
    bench_rng_seed(&rng, 0xFEEDFACEull);
    memset(blk, 0, sizeof(blk));

    while (n < MAXB) {
        uint32_t s = bench_rng_range(&rng, 16, 256);
        void* p = ops->alloc(s);
        if (!p) break;
        blk[n++] = p;
        used_before += s;
    }
    first_fill = n;
    /* 释放策略：中段连续 25% 整段释放（可合并者能回收大块），其余隔块释放 */
    {
        int lo = n / 3, hi = lo + n / 4;
        if (hi > n) hi = n;
        for (int i = lo; i < hi; i++) { ops->free(blk[i]); blk[i] = NULL; }
        for (int i = 0; i < n; i += 2) { if (blk[i]) { ops->free(blk[i]); blk[i] = NULL; } }
    }

    {
        size_t lo = 1, hi = pool;
        while (lo <= hi) {
            size_t mid = lo + (hi - lo) / 2;
            void* p = ops->alloc(mid);
            if (p) {
                largest = mid;
                ops->free(p);
                if (mid == hi) break;
                lo = mid + 1;
            } else {
                if (mid <= 1) break;
                hi = mid - 1;
            }
        }
    }

    while (n < MAXB) {
        uint32_t s = bench_rng_range(&rng, 8, 128);
        void* p = ops->alloc(s);
        if (!p) break;
        blk[n++] = p;
        refill += s;
    }
    for (int i = 0; i < MAXB; i++) if (blk[i]) ops->free(blk[i]);

    bj_int(&j, "first_fill_blocks", first_fill);
    bj_int(&j, "first_fill_bytes", (long long)used_before);
    bj_int(&j, "refill_bytes", (long long)refill);
    bj_int(&j, "largest_after_holes", (long long)largest);
    bj_int(&j, "largest_pct_x10", (long long)(pool ? (largest * 1000ull) / pool : 0));
    bj_end(&j);
    return 0;
}

/* ------------------------------------------------------------------ */
/* 场景模拟                                                            */
/* ------------------------------------------------------------------ */
typedef struct
{
    const char* name;
    uint32_t cap_slots;   /* 活动块数上限 */
    uint32_t ops;
    uint32_t size_min, size_max;
    int      dist;
    uint32_t ttl_min, ttl_max;
    int      verify;
    uint32_t mean;        /* 平均对象字节，用于按堆大小定活动块数 */
} Scenario;

static const Scenario k_scenarios[] = {
    /* name, cap_slots, ops, min, max, dist, ttl_min, ttl_max, verify, mean */
    { "scenario_proto",   192, 300000u, 16,   128,  1, 4,     24,    0, 80   },
    { "scenario_gui",     256, 300000u, 32,   512,  2, 200,   4000,  0, 224  },
    { "scenario_sensor",  128, 300000u, 32,   96,   1, 2,     8,     0, 64   },
    { "scenario_json",    160, 300000u, 64,   1024, 1, 2,     16,    0, 320  },
    { "scenario_log",     96,  200000u, 128,  4096, 1, 2000,  20000, 0, 1200 },
    { "scenario_audio",   32,  120000u, 1024, 8192, 0, 1000,  3000,  0, 4608 },
    { "scenario_task",    64,  150000u, 256,  2048, 0, 50,    500,   0, 1152 },
    { "scenario_stream",  128, 250000u, 64,   4096, 1, 100,   800,   0, 900  },
    { "scenario_mixed",   224, 400000u, 16,   2048, 2, 20,    600,   0, 830  },
};

static int run_scenario(const Bench_Ops* ops, size_t pool, const Scenario* sc, int idx)
{
    static Workload w;
    Bench_Json j;

    memset(&w, 0, sizeof(w));
    w.nslots = slots_for(pool, sc->mean, sc->cap_slots);
    w.ops = sc->ops * BENCH_ITERS;
    w.size_min = sc->size_min;
    w.size_max = sc->size_max;
    w.dist = sc->dist;
    w.use_ttl = 1;
    w.ttl_min = sc->ttl_min;
    w.ttl_max = sc->ttl_max;
    w.verify = sc->verify;
    run_workload(ops, &w, 0x0BADF00Dull + (uint64_t)idx * 7919ull);

    bj_begin(&j, sc->name, ops->name);
    bj_int(&j, "pool", (long long)pool);
    bj_int(&j, "ops", (long long)w.ops);
    bj_int(&j, "total_ns", (long long)w.total_ns);
    bj_int(&j, "ns_per_op_x100", (long long)(w.ops ? (w.total_ns * 100ull) / w.ops : 0));
    bj_int(&j, "n_alloc", (long long)w.n_alloc);
    bj_int(&j, "n_free", (long long)w.n_free);
    bj_int(&j, "n_fail", (long long)w.n_fail);
    bj_int(&j, "peak_bytes", (long long)w.peak_live_bytes);
    bj_int(&j, "peak_live", (long long)w.peak_live);
    bj_int(&j, "peak_block", (long long)w.peak_block);
    bj_int(&j, "fail_rate_ppm", (long long)(w.ops ? (w.n_fail * 1000000ull) / w.ops : 0));
    bj_end(&j);
    return 0;
}

/* ------------------------------------------------------------------ */
/* 用例表                                                              */
/* ------------------------------------------------------------------ */
typedef int (*Bench_Case)(const Bench_Ops* ops, size_t pool);

typedef struct
{
    const char* name;
    Bench_Case  fn;
} Case_Entry;

static int case_scen_all(const Bench_Ops* ops, size_t pool)
{
    for (unsigned i = 0; i < sizeof(k_scenarios) / sizeof(k_scenarios[0]); i++)
        run_scenario(ops, pool, &k_scenarios[i], (int)i);
    return 0;
}

static const Case_Entry k_cases[] = {
    { "smoke",      case_smoke      },
    { "min_limit",  case_min_limit  },
    { "max_limit",  case_max_limit  },
    { "throughput", case_throughput },
    { "latency",    case_latency    },
    { "stress",     case_stress     },
    { "stability",  case_stability  },
    { "fragment",   case_fragment   },
    { "scenario",   case_scen_all   },
};

const char* const bench_case_names[] = {
    "smoke", "min_limit", "max_limit", "throughput",
    "latency", "stress", "stability", "fragment", "scenario"
};

int bench_case_count(void) { return (int)(sizeof(k_cases) / sizeof(k_cases[0])); }

static int case_selected(const char* only, const char* name)
{
    if (!only || !*only || strcmp(only, "all") == 0) return 1;
    return strcmp(only, name) == 0;
}

int bench_run_suite(const Bench_Ops* ops, size_t pool_bytes, const char* only, int external)
{
    Bench_Arena arena;
    Bench_Json meta;
    int rc = 0;

    if (!ops) return -2;

    if (bench_arena_create(&arena, pool_bytes, external) != 0) {
        bj_begin(&meta, "error", ops->name);
        bj_str(&meta, "reason", "arena_alloc_failed");
        bj_int(&meta, "pool", (long long)pool_bytes);
        bj_end(&meta);
        return -3;
    }

    if (!ops->init(arena.base, arena.bytes)) {
        bj_begin(&meta, "error", ops->name);
        bj_str(&meta, "reason", "impl_init_failed");
        bj_int(&meta, "pool", (long long)pool_bytes);
        bj_end(&meta);
        bench_arena_destroy(&arena);
        return -4;
    }

    for (int i = 0; i < bench_case_count(); i++) {
        if (!case_selected(only, k_cases[i].name)) continue;
        port_scratch_reset();
        if (k_cases[i].fn(ops, arena.bytes) != 0) rc = -5;
        if (bench_arena_check(&arena)) {
            bj_begin(&meta, "guard", ops->name);
            bj_str(&meta, "case", k_cases[i].name);
            bj_int(&meta, "violation", 1);
            bj_end(&meta);
            rc = -6;
            break;
        }
        port_flush();
    }

    if (ops->deinit) ops->deinit();
    bench_arena_destroy(&arena);
    return rc;
}

/* ------------------------------------------------------------------ */
/* 鲁棒性：误用是否安全                                                */
/* ------------------------------------------------------------------ */
int bench_run_robust(const Bench_Ops* ops, size_t pool_bytes, const char* only)
{
    Bench_Arena arena;
    Bench_Json j;
    int pass = 0, n = 0;

    (void)only;
    if (bench_arena_create(&arena, pool_bytes, 0) != 0) return -3;
    if (!ops->init(arena.base, arena.bytes)) { bench_arena_destroy(&arena); return -4; }

#define RB_BEGIN(nm) do { bj_begin(&j, nm, ops->name); n++; } while (0)
#define RB_END(ok)   do { bj_int(&j, "pass", (ok) ? 1 : 0); bj_end(&j); if (ok) pass++; } while (0)

    {   /* 1) 重复释放 */
        void* p = ops->alloc(64);
        int ok = 0;
        RB_BEGIN("robust_double_free");
        if (p) {
            ops->free(p);
            ops->free(p);
            void* q = ops->alloc(64);
            ok = (q != NULL);
            if (q) ops->free(q);
        }
        RB_END(ok);
    }
    {   /* 2) 释放块内指针 */
        void* p = ops->alloc(128);
        int ok = 0;
        RB_BEGIN("robust_free_interior");
        if (p) {
            ops->free((char*)p + 8);
            void* q = ops->alloc(128);
            ok = (q != NULL);
            if (q) ops->free(q);
        }
        RB_END(ok);
    }
    {   /* 3) 释放未对齐指针 */
        void* p = ops->alloc(128);
        int ok = 0;
        RB_BEGIN("robust_free_unaligned");
        if (p) {
            ops->free((char*)p + 3);
            void* q = ops->alloc(128);
            ok = (q != NULL);
            if (q) ops->free(q);
        }
        RB_END(ok);
    }
    {   /* 4) 释放后 realloc */
        void* p = ops->alloc(64);
        int ok = 0;
        RB_BEGIN("robust_realloc_after_free");
        if (p) {
            ops->free(p);
            if (ops->realloc) (void)ops->realloc(p, 128);
            else if (ops->realloc_old) (void)ops->realloc_old(p, 64, 128);
            {
                void* q = ops->alloc(128);
                ok = (q != NULL);
                if (q) ops->free(q);
            }
        }
        RB_END(ok);
    }
    {   /* 5) 超大申请 */
        int ok = 0;
        RB_BEGIN("robust_oversize");
        {
            void* p = ops->alloc((size_t)1 << (sizeof(size_t) * 8 - 6));
            ok = (p == NULL);
            if (p) ops->free(p);
        }
        RB_END(ok);
    }
    {   /* 6) 0 字节申请 */
        int ok = 0;
        RB_BEGIN("robust_zero_size");
        {
            void* p = ops->alloc(0);
            ok = 1;
            if (p) ops->free(p);
        }
        RB_END(ok);
    }

#undef RB_BEGIN
#undef RB_END

    if (ops->deinit) ops->deinit();
    bench_arena_destroy(&arena);
    return (pass == n) ? 0 : 1;
}
