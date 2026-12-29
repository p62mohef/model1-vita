// The out-of-line half of rec_fast.h (included at the end of rec_rt.cpp).
#include "rec_fast.h"
#undef TICK
#undef CALL
#undef PC

namespace rec {
const uint8_t *rd_page[256];
uint8_t *wr_page[256];

// A device access that leaves the interrupt line up takes this off the cycles, so that the check
// every instruction makes of them sees it.
static constexpr int LINE_UP = 1 << 28;
static bool line_noted = false;
bool stirred = false;
struct access : v60_device { static v60_space &program(v60_device &c) { return *static_cast<access &>(c).m_program; } static v60_space &io(v60_device &c) { return *static_cast<access &>(c).m_io; } };

int tick_slow(uint32_t at, int cyc)
{
	if (line_noted) { cyc += LINE_UP; line_noted = false; }
	cycles = cyc;
	*pc = at;
	stirred = true;
	if (cyc <= 0) after_insn_slow();
	else if (cpu->irq_line_up() && cpu->service_irq()) call(*pc);   // (as after_insn_slow does)
	else stirred = false;
	return cycles;
}
static inline void enter(uint32_t at, int cyc) { *pc = at; cycles = cyc; }
static inline int leave_bus()
{
	if (cpu->irq_line_up() && !line_noted) { cycles -= LINE_UP; line_noted = true; }
	return cycles;
}
static inline uint64_t both(uint32_t v) { return v | uint64_t(uint32_t(leave_bus())) << 32; }
uint64_t slow_rd8(uint32_t a, uint32_t at, int cyc) { enter(at, cyc); return both(access::program(*cpu).read_byte(a)); }
uint64_t slow_rd16(uint32_t a, uint32_t at, int cyc) { enter(at, cyc); return both(access::program(*cpu).read_word_unaligned(a)); }
uint64_t slow_rd32(uint32_t a, uint32_t at, int cyc) { enter(at, cyc); return both(access::program(*cpu).read_dword_unaligned(a)); }
int slow_wr8(uint32_t a, uint32_t v, uint32_t at, int cyc) { enter(at, cyc); access::program(*cpu).write_byte(a, uint8_t(v)); return leave_bus(); }
int slow_wr16(uint32_t a, uint32_t v, uint32_t at, int cyc) { enter(at, cyc); access::program(*cpu).write_word_unaligned(a, uint16_t(v)); return leave_bus(); }
int slow_wr32(uint32_t a, uint32_t v, uint32_t at, int cyc) { enter(at, cyc); access::program(*cpu).write_dword_unaligned(a, v); return leave_bus(); }
uint64_t io_rd(int size, uint32_t a, uint32_t at, int cyc)
{
	enter(at, cyc);
	v60_space &io = access::io(*cpu);
	return both(size == 1 ? io.read_byte(a) : size == 2 ? io.read_word_unaligned(a) : io.read_dword_unaligned(a));
}
int io_wr(int size, uint32_t a, uint32_t v, uint32_t at, int cyc)
{
	enter(at, cyc);
	v60_space &io = access::io(*cpu);
	if (size == 1) io.write_byte(a, uint8_t(v)); else if (size == 2) io.write_word_unaligned(a, uint16_t(v)); else io.write_dword_unaligned(a, v);
	return leave_bus();
}
}
