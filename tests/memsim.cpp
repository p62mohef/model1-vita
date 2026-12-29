// The Vita's caches, fed by GCC's thread-sanitizer hooks: 32 KB a thread (4 ways), 2 MB shared (16 ways), lines of 32
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>
#include <map>
#include <string>
#include <algorithm>
#include <link.h>
static std::atomic<bool> on{false};
static uint32_t l2tag[4096][16]; static uint8_t l2dirty[4096][16]; static uint8_t l2next[4096];
struct count { uintptr_t pc; uint64_t n, l1, l2, wb; };
struct thread_state { uintptr_t tag[256][4]; uint8_t next[256]; bool dirty[256][4]; count table[1 << 15]; int id; };
static std::mutex mu; static std::vector<thread_state *> all;
static thread_local thread_state *me;
static uint64_t marks; static int frames;
static thread_state *mine() { if (!me) { me = static_cast<thread_state *>(calloc(1, sizeof(thread_state))); std::lock_guard<std::mutex> l(mu); me->id = int(all.size()); all.push_back(me); } return me; }
static count &at(thread_state *t, uintptr_t pc) { for (uint32_t h = uint32_t(pc * 2654435761u) >> 17;; h = (h + 1) & 32767) { if (t->table[h].pc == pc) return t->table[h]; if (!t->table[h].pc) { t->table[h].pc = pc; return t->table[h]; } } }
static void l2(uintptr_t line, bool wr, count &c)
{
	const uint32_t s = line & 4095, tag = uint32_t(line >> 12) | 0x80000000u;
	for (int k = 0; k < 16; k++) if (l2tag[s][k] == tag) { l2dirty[s][k] |= wr; return; }
	c.l2++;
	const int v = l2next[s]++ & 15;
	c.wb += l2dirty[s][v]; l2tag[s][v] = tag; l2dirty[s][v] = wr;
}
static void touch(uintptr_t p, size_t n, bool wr, uintptr_t pc)
{
	if (!on.load(std::memory_order_relaxed)) return;
	thread_state *t = mine(); count &c = at(t, pc); c.n++;
	for (uintptr_t line = p >> 5; line <= (p + n - 1) >> 5; line++) {
		const int s = line & 255; bool hit = false;
		for (int k = 0; k < 4; k++) if (t->tag[s][k] == line) { t->dirty[s][k] |= wr; hit = true; break; }
		if (hit) continue;
		c.l1++;
		const int v = t->next[s]++ & 3;
		if (t->dirty[s][v]) { count none{}; l2(t->tag[s][v], true, none); }
		t->tag[s][v] = line; t->dirty[s][v] = wr;
		l2(line, false, c);
	}
}
#define PC uintptr_t(__builtin_return_address(0))
extern "C" {
#define RW(n) void __tsan_read##n(void *p) { touch(uintptr_t(p), n, false, PC); } void __tsan_write##n(void *p) { touch(uintptr_t(p), n, true, PC); } \
 void __tsan_unaligned_read##n(void *p) { touch(uintptr_t(p), n, false, PC); } void __tsan_unaligned_write##n(void *p) { touch(uintptr_t(p), n, true, PC); } \
 void __tsan_volatile_read##n(void *) {} void __tsan_volatile_write##n(void *) {}
RW(1) RW(2) RW(4) RW(8) RW(16)
void __tsan_read_range(void *p, size_t n) { if (n) touch(uintptr_t(p), n, false, PC); }
void __tsan_write_range(void *p, size_t n) { if (n) touch(uintptr_t(p), n, true, PC); }
void __tsan_func_entry(void *) {} void __tsan_func_exit() {} void __tsan_init() {}
void __tsan_vptr_update(void **, void *) {} void __tsan_vptr_read(void **) {}
#define AT(b, T) T __tsan_atomic##b##_load(const volatile T *p, int) { return __atomic_load_n(p, 5); } void __tsan_atomic##b##_store(volatile T *p, T v, int) { __atomic_store_n(p, v, 5); } \
 T __tsan_atomic##b##_exchange(volatile T *p, T v, int) { return __atomic_exchange_n(p, v, 5); } T __tsan_atomic##b##_fetch_add(volatile T *p, T v, int) { return __atomic_fetch_add(p, v, 5); } \
 T __tsan_atomic##b##_fetch_sub(volatile T *p, T v, int) { return __atomic_fetch_sub(p, v, 5); } T __tsan_atomic##b##_fetch_and(volatile T *p, T v, int) { return __atomic_fetch_and(p, v, 5); } \
 T __tsan_atomic##b##_fetch_or(volatile T *p, T v, int) { return __atomic_fetch_or(p, v, 5); } T __tsan_atomic##b##_fetch_xor(volatile T *p, T v, int) { return __atomic_fetch_xor(p, v, 5); } \
 int __tsan_atomic##b##_compare_exchange_strong(volatile T *p, T *e, T d, int, int) { return __atomic_compare_exchange_n(p, e, d, false, 5, 5); } \
 int __tsan_atomic##b##_compare_exchange_weak(volatile T *p, T *e, T d, int, int) { return __atomic_compare_exchange_n(p, e, d, true, 5, 5); }
AT(8, uint8_t) AT(16, uint16_t) AT(32, uint32_t) AT(64, uint64_t)
void __tsan_atomic_thread_fence(int) { __atomic_thread_fence(5); } void __tsan_atomic_signal_fence(int) {}
void *__real_memcpy(void *, const void *, size_t); void *__real_memset(void *, int, size_t); void *__real_memmove(void *, const void *, size_t); int __real_memcmp(const void *, const void *, size_t);
void *__wrap_memcpy(void *d, const void *s, size_t n) { if (n) { touch(uintptr_t(s), n, false, PC); touch(uintptr_t(d), n, true, PC); } return __real_memcpy(d, s, n); }
void *__wrap_memmove(void *d, const void *s, size_t n) { if (n) { touch(uintptr_t(s), n, false, PC); touch(uintptr_t(d), n, true, PC); } return __real_memmove(d, s, n); }
void *__wrap_memset(void *d, int v, size_t n) { if (n) touch(uintptr_t(d), n, true, PC); return __real_memset(d, v, n); }
int __wrap_memcmp(const void *a, const void *b, size_t n) { if (n) { touch(uintptr_t(a), n, false, PC); touch(uintptr_t(b), n, false, PC); } return __real_memcmp(a, b, n); }
void __real__ZN6model19run_frameEv(void *);
void __wrap__ZN6model19run_frameEv(void *m)
{
	static const int from = getenv("MEM") ? atoi(getenv("MEM")) : 1 << 30, to = getenv("MEM") ? atoi(strchr(getenv("MEM"), '-') + 1) : 0;
	const int f = ++frames;
	if (f == from) { mine()->id = -1; on = true; }
	if (f == to) {
		on = false;
		uintptr_t base = 0;
		dl_iterate_phdr([](dl_phdr_info *i, size_t, void *b) { *static_cast<uintptr_t *>(b) = i->dlpi_addr; return 1; }, &base);
		FILE *o = fopen(getenv("MEMOUT"), "w");
		for (thread_state *t : all) for (const count &c : t->table) if (c.l1) fprintf(o, "%d %lx %lu %lu %lu %lu\n", t->id, c.pc - base - 1, c.n, c.l1, c.l2, c.wb);
		fclose(o);
	}
	__real__ZN6model19run_frameEv(m);
}
}
