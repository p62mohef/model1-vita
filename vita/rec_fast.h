// What the code of emit_fast.py is written in (in place of rec_gen.h). See emit_fast.py for the idea.
#pragma once
#include "rec_rt.h"
#include "../core/v60_macros.h"
#include <cstring>

namespace rec {
// 64 KB pages of the V60's space that are plain memory; null: the bus. model1::map_pages fills them.
extern const uint8_t *rd_page[256];
extern uint8_t *wr_page[256];
// After an instruction whose cycles ran out, or whose device access left the interrupt line up
int tick_slow(uint32_t pc, int cyc);
// The bus: value in the low half, the cycles left in the high one
uint64_t slow_rd8(uint32_t a, uint32_t pc, int cyc);
uint64_t slow_rd16(uint32_t a, uint32_t pc, int cyc);
uint64_t slow_rd32(uint32_t a, uint32_t pc, int cyc);
int slow_wr8(uint32_t a, uint32_t v, uint32_t pc, int cyc);
int slow_wr16(uint32_t a, uint32_t v, uint32_t pc, int cyc);
int slow_wr32(uint32_t a, uint32_t v, uint32_t pc, int cyc);
uint64_t io_rd(int size, uint32_t a, uint32_t pc, int cyc);
int io_wr(int size, uint32_t a, uint32_t v, uint32_t pc, int cyc);

#define REC_INLINE static inline __attribute__((always_inline))
#define REC_RD(bits, T) \
REC_INLINE T rdw##bits(uint32_t a, uint32_t pc, int &cyc) { const uint64_t r = slow_rd##bits(a, pc, cyc); cyc = int(r >> 32); return T(r); } \
REC_INLINE T rd##bits(uint32_t a, uint32_t pc, int &cyc) \
{ \
	const uint8_t *const p = rd_page[(a >> 16) & 0xff]; \
	if (__builtin_expect(p != nullptr, 1)) { T v; memcpy(&v, p + (a & 0xffff), sizeof v); return v; } \
	return rdw##bits(a, pc, cyc); \
} \
REC_INLINE void wrw##bits(uint32_t a, T v, uint32_t pc, int &cyc) { cyc = slow_wr##bits(a, v, pc, cyc); } \
REC_INLINE void wr##bits(uint32_t a, T v, uint32_t pc, int &cyc) \
{ \
	uint8_t *const p = wr_page[(a >> 16) & 0xff]; \
	if (__builtin_expect(p != nullptr, 1)) { memcpy(p + (a & 0xffff), &v, sizeof v); return; } \
	wrw##bits(a, v, pc, cyc); \
}
extern bool stirred;   // tick_slow: whether anything else ran (not when all there was is an interrupt the V60 has masked)
// A loop's IDLE_HEAD wasn't passed, or something else has run since
constexpr int NOT_IDLE = -(1 << 30);
// Whether reading there does nothing, and gives the same for the whole slice unless this CPU writes:
// plain memory, the display lists' control and the sound's serial port's status
REC_INLINE bool still(uint32_t a)
{
	a &= 0xffffff;
	return rd_page[a >> 16] || (a >= 0x680000 && a < 0x680004) || (a >= 0xc40002 && a < 0xc40004);
}
REC_RD(8, uint8_t)
REC_RD(16, uint16_t)
REC_RD(32, uint32_t)
REC_INLINE uint32_t ior(int size, uint32_t a, uint32_t pc, int &cyc) { const uint64_t r = io_rd(size, a, pc, cyc); cyc = int(r >> 32); return uint32_t(r); }
}

#define RD8(a) rec::rd8((a), pc_, cyc)
#define RD16(a) rec::rd16((a), pc_, cyc)
#define RD32(a) rec::rd32((a), pc_, cyc)
#define RDW8(a) rec::rdw8((a), pc_, cyc)
#define RDW16(a) rec::rdw16((a), pc_, cyc)
#define RDW32(a) rec::rdw32((a), pc_, cyc)
#define WR8(a, v) rec::wr8((a), (v), pc_, cyc)
#define WR16(a, v) rec::wr16((a), (v), pc_, cyc)
#define WR32(a, v) rec::wr32((a), (v), pc_, cyc)
#define WRW8(a, v) rec::wrw8((a), (v), pc_, cyc)
#define WRW16(a, v) rec::wrw16((a), (v), pc_, cyc)
#define WRW32(a, v) rec::wrw32((a), (v), pc_, cyc)
#define IOR8(a) uint8_t(rec::ior(1, (a), pc_, cyc))
#define IOR16(a) uint16_t(rec::ior(2, (a), pc_, cyc))
#define IOR32(a) rec::ior(4, (a), pc_, cyc)
#define IOW8(a, v) (void)(cyc = rec::io_wr(1, (a), uint8_t(v), pc_, cyc))
#define IOW16(a, v) (void)(cyc = rec::io_wr(2, (a), uint16_t(v), pc_, cyc))
#define IOW32(a, v) (void)(cyc = rec::io_wr(4, (a), (v), pc_, cyc))

// the handlers' scratch members, as locals; the flags are always 0 or 1 (v60WritePSW too, patched)
#define REC_LOCALS \
	uint32_t n = 0, pc_ = 0; int cyc = rec::cycles; \
	[[maybe_unused]] int idle_ = rec::NOT_IDLE; \
	[[maybe_unused]] uint32_t m_op1 = 0, m_op2 = 0, m_amout = 0, m_amlength1 = 0, m_amlength2 = 0, m_modwritevalw = 0; \
	[[maybe_unused]] uint16_t m_modwritevalh = 0; \
	[[maybe_unused]] uint8_t m_modwritevalb = 0, m_flag1 = 0, m_flag2 = 0, m_instflags = 0, m_subop = 0, m_amflag = 0, m_modm = 0;
#undef NORMALIZEFLAGS
#define NORMALIZEFLAGS() ((void)0)
#undef assert
#define assert(x) ((void)0)

#define TICK(p) do { if (__builtin_expect((cyc -= 8) <= 0, 0)) { const uint32_t at_ = (p); cyc = rec::tick_slow(at_, cyc); if (rec::stirred) idle_ = rec::NOT_IDLE; if (!n) pc_ = PC; } } while (0)
#define TICKF(p) do { if (__builtin_expect((cyc -= 8) <= 0 || irq_line_up(), 0)) { const uint32_t at_ = (p); cyc = rec::tick_slow(at_, cyc); if (rec::stirred) idle_ = rec::NOT_IDLE; if (!n) pc_ = PC; } } while (0)
// The loops that wait for something (emit_fast.py finds them: they only read, and every turn leaves the CPU
// as the one before did). What they wait for changes between slices or in an interrupt, never inside a
// slice: after a whole turn with neither (idle_ says so), the turns left in the slice are taken off the
// cycles at once. The last one is run, so the slice ends at the same instruction as ever.
#define IDLE_HEAD() (void)(idle_ = cyc)
#define IDLE(insns, same) do { \
	constexpr int turn_ = 8 * (insns); \
	if (idle_ - cyc == turn_ && cyc > turn_ && (same)) cyc -= (cyc - 1) / turn_ * turn_; \
} while (0)
// (the ones that count down as well: not past the turn before the last)
#define IDLED(insns, reg, same) do { \
	constexpr int turn_ = 8 * (insns); \
	if (idle_ - cyc == turn_ && cyc > turn_ && (same)) { \
		uint32_t k_ = uint32_t((cyc - 1) / turn_); \
		if (k_ > (reg) - 1) k_ = (reg) - 1; \
		(reg) -= k_; cyc -= int(k_) * turn_; \
	} \
} while (0)
#define LEAVING() (void)(PC = pc_, rec::cycles = cyc)
#define BACK() (void)(cyc = rec::cycles)
#define LENGTH(a, len) do { if (n != (len)) rec::len_mismatch(a, n, len); } while (0)
#define HANDLER() do { PC = pc_; rec::cycles = cyc; n = exec_handler(); cyc = rec::cycles; if (!n) pc_ = PC; } while (0)
#define CALL(a) rec::call(a)
#define JUMP(a) rec::call(a)
#define BAD(a) rec::bad(a)
#define LEAVE(fn) rec::leave(fn, PC)
