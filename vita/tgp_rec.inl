// The TGP's instructions for the program recompiled by tgp_rec.py, inside model1::tgp_lle. Each is
// mb86233.cpp's, its fields known when compiling: the same reads and writes in the same order.
// The registers are locals while it runs. The status is kept as the last result that set it
// (0: zero; negative: sign), with -0 counted as zero; the loop counters' bits follow from them.
#define TGP_INLINE inline __attribute__((always_inline))
enum { REC_WAITS, REC_UNKNOWN, REC_OUT };
struct regs { u32 a, b, d, p, fl, b0, b1, x0, x1, i0, i1, vsmr, sft, m; u8 r, c0, c1; };

TGP_INLINE void load(regs &r)
{
	const mb86233_device &c = cpu;
	r = { c.m_a, c.m_b, c.m_d, c.m_p, c.m_st & mb86233_device::F_ZRD ? 0u : c.m_st & mb86233_device::F_SGD ? 0x80000000u : 1u,
		c.m_b0, c.m_b1, c.m_x0, c.m_x1, c.m_i0, c.m_i1, c.m_vsmr, c.m_sft, c.m_m, c.m_r, c.m_c0, c.m_c1 };
}
TGP_INLINE void save(const regs &r, u16 pc, u32 cycles)
{
	typedef mb86233_device D;
	D &c = cpu;
	c.m_a = r.a; c.m_b = r.b; c.m_d = r.d; c.m_p = r.p;
	c.m_st = (c.m_st & ~(D::F_ZRD | D::F_SGD | D::F_ZC0 | D::F_ZC1)) | (r.fl == 0 ? D::F_ZRD : int(r.fl) < 0 ? D::F_SGD : 0) |
		(r.c0 == 1 ? D::F_ZC0 : 0) | (r.c1 == 1 ? D::F_ZC1 : 0);
	c.m_b0 = r.b0; c.m_b1 = r.b1; c.m_x0 = r.x0; c.m_x1 = r.x1; c.m_i0 = r.i0; c.m_i1 = r.i1; c.m_vsmr = r.vsmr;
	c.m_sft = r.sft; c.m_r = r.r; c.m_c0 = r.c0; c.m_c1 = r.c1;
	c.m_pc = c.m_ppc = pc;
	m.m_tgp_cycles += cycles;
}
TGP_INLINE void push(u16 pc) { cpu.m_pcs[3] = cpu.m_pcs[2]; cpu.m_pcs[2] = cpu.m_pcs[1]; cpu.m_pcs[1] = cpu.m_pcs[0]; cpu.m_pcs[0] = pc; }
TGP_INLINE u16 pop() { const u16 pc = cpu.m_pcs[0]; cpu.m_pcs[0] = cpu.m_pcs[1]; cpu.m_pcs[1] = cpu.m_pcs[2]; cpu.m_pcs[2] = cpu.m_pcs[3]; return pc; }

// Addresses: ea_pre_0/1 and ea_post_0/1
template<u32 R> TGP_INLINE static u32 ea(u32 b, u32 x, u32 vsmr)
{
	if constexpr ((R & 0x180) == 0) return R & 0x7f;
	else if constexpr ((R & 0x180) != 0x180) return ((R & 0x7f) + b + x) & 0xffff;
	else if constexpr ((R & 0x60) == 0x00) return (b + x) & 0xffff;
	else if constexpr ((R & 0x60) == 0x20) return x & 0xffff;
	else if constexpr ((R & 0x60) == 0x40) return (b + (x & vsmr)) & 0xffff;
	else return x & vsmr & 0xffff;
}
template<u32 R> TGP_INLINE static void step_x(u32 &x, u32 i)
{
	if constexpr (R & 0x100) x += (R & 0x080) ? u32(util::sext(R, 5)) : i;
}
template<u32 R> TGP_INLINE static u32 ea0(const regs &r) { return ea<R>(r.b0, r.x0, r.vsmr); }
template<u32 R> TGP_INLINE static u32 ea1(const regs &r) { return ea<R>(r.b1, r.x1, r.vsmr); }

TGP_INLINE bool get(u32 at, u32 &v)
{
	at &= 0xffff;
	if (__builtin_expect(at == 0x100, 0)) {
		if (fifo_in.empty()) { diagnostics.input_waits++; return false; }
		v = fifo_in.front();
		fifo_in.pop_front();
		diagnostics.input_read++;
		return true;
	}
	v = at < 0x400 ? mem[at] : 0;
	return true;
}
TGP_INLINE void put(u32 at, u32 v)
{
	at &= 0xffff;
	if (at < 0x400) { if ((at & 0x300) != 0x100) mem[at] = v; }
	else if (at == 0x400) tgp_lle::data_w(at, v);
}
template<u32 R, u32 BANK = 0> TGP_INLINE bool load_0(regs &r, u32 &v) { if (!get(ea0<R>(r) + BANK, v)) return false; step_x<R>(r.x0, r.i0); return true; }
template<u32 R, u32 BANK = 0> TGP_INLINE bool load_1(regs &r, u32 &v) { if (!get(ea1<R>(r) + BANK, v)) return false; step_x<R>(r.x1, r.i1); return true; }
template<u32 R, u32 BANK = 0> TGP_INLINE void store_1(regs &r, u32 v) { put(ea1<R>(r) + BANK, v); step_x<R>(r.x1, r.i1); }
template<u32 R> TGP_INLINE void store_io(regs &r, u32 v) { tgp_lle::io_w(ea1<R>(r), v); step_x<R>(r.x1, r.i1); }

TGP_INLINE static u32 exp_of(u32 v) { return v >> 23 & 0xff; }
TGP_INLINE static u32 mant_of(u32 v) { return v & 0x80000000 ? v | 0x7f800000 : v & 0x807fffff; }
TGP_INLINE static u32 with_exp(u32 v, u32 e) { return (v & 0x807fffff) | ((e & 0xff) << 23); }
TGP_INLINE static u32 with_mant(u32 v, u32 n) { return (v & 0x07f800000) | ((n & 0x00800000) << 8) | (n & 0x007fffff); }
template<u32 R_> TGP_INLINE u32 read_reg(const regs &r)
{
	constexpr u32 R = R_ & 0x3f;
	if constexpr (R == 0x00) return r.b0; else if constexpr (R == 0x01) return r.b1;
	else if constexpr (R == 0x02) return r.x0 & 0xffff; else if constexpr (R == 0x03) return r.x1 & 0xffff;
	else if constexpr (R == 0x0c) return r.c0; else if constexpr (R == 0x0d) return r.c1;
	else if constexpr (R == 0x10) return r.a; else if constexpr (R == 0x11) return exp_of(r.a); else if constexpr (R == 0x12) return mant_of(r.a);
	else if constexpr (R == 0x13) return r.b; else if constexpr (R == 0x14) return exp_of(r.b); else if constexpr (R == 0x15) return mant_of(r.b);
	else if constexpr (R == 0x19) return r.d; else if constexpr (R == 0x1a) return exp_of(r.d); else if constexpr (R == 0x1b) return mant_of(r.d);
	else if constexpr (R == 0x1c) return r.p; else if constexpr (R == 0x1d) return exp_of(r.p); else if constexpr (R == 0x1e) return mant_of(r.p);
	else if constexpr (R == 0x1f) return r.sft; else if constexpr (R == 0x34) return cpu.m_rpc;
	else return 0;
}
template<u32 R_> TGP_INLINE void write_reg(regs &r, u32 v)
{
	constexpr u32 R = R_ & 0x3f;
	if constexpr (R == 0x00) r.b0 = u16(v); else if constexpr (R == 0x01) r.b1 = u16(v);
	else if constexpr (R == 0x02) r.x0 = v; else if constexpr (R == 0x03) r.x1 = v;
	else if constexpr (R == 0x05) r.i0 = u16(v); else if constexpr (R == 0x06) r.i1 = u16(v);
	else if constexpr (R == 0x08) cpu.m_sp = v;
	else if constexpr (R == 0x0a) { cpu.m_vsm = v & 7; r.vsmr = (8 << (v & 7)) - 1; }
	else if constexpr (R == 0x0c) r.c0 = u8(v); else if constexpr (R == 0x0d) r.c1 = u8(v);
	else if constexpr (R == 0x10) r.a = v; else if constexpr (R == 0x11) r.a = with_exp(r.a, v); else if constexpr (R == 0x12) r.a = with_mant(r.a, v);
	else if constexpr (R == 0x13) r.b = v; else if constexpr (R == 0x14) r.b = with_exp(r.b, v); else if constexpr (R == 0x15) r.b = with_mant(r.b, v);
	else if constexpr (R == 0x19) r.d = v; else if constexpr (R == 0x1a) r.d = with_exp(r.d, v); else if constexpr (R == 0x1b) r.d = with_mant(r.d, v);
	else if constexpr (R == 0x1c) r.p = v; else if constexpr (R == 0x1d) r.p = with_exp(r.p, v); else if constexpr (R == 0x1e) r.p = with_mant(r.p, v);
	else if constexpr (R == 0x1f) r.sft = u8(v); else if constexpr (R == 0x34) cpu.m_rpc = v; else if constexpr (R == 0x3c) cpu.m_mask = v;
}

// The ALU: alu_pre, then alu_post_1 (whole numbers) and alu_post_2 (floats)
template<u32 A> TGP_INLINE static void alu(const regs &r, u32 &v1, u32 &v2)
{
	if constexpr (A == 0x01) v1 = r.d & r.a;
	if constexpr (A == 0x02) v1 = r.d | r.a;
	if constexpr (A == 0x03) v1 = r.d ^ r.a;
	if constexpr (A == 0x04) v1 = ~r.d;
	if constexpr (A == 0x05 || A == 0x07) v1 = f2u(u2f(r.d) - u2f(r.a));
	if constexpr (A == 0x06) v1 = f2u(u2f(r.d) + u2f(r.a));
	if constexpr (A == 0x08) v1 = f2u(u2f(r.a) * u2f(r.b));
	if constexpr (A == 0x09 || A == 0x0c) v1 = f2u(u2f(r.d) + u2f(r.p));
	if constexpr (A == 0x0a) v1 = f2u(u2f(r.d) - u2f(r.p));
	if constexpr (A == 0x0d) v1 = r.p;
	if constexpr (A == 0x09 || A == 0x0a || A == 0x0d) v2 = f2u(u2f(r.a) * u2f(r.b));
	if constexpr (A == 0x0b) v1 = r.d & 0x7fffffff;
	if constexpr (A == 0x0e) v1 = f2u(s32(r.d));
	if constexpr (A == 0x0f) switch ((r.m >> 1) & 3) {
		case 0: v1 = s32(roundf(u2f(r.d))); break;
		case 1: v1 = s32(ceilf(u2f(r.d))); break;
		case 2: v1 = s32(floorf(u2f(r.d))); break;
		case 3: v1 = s32(u2f(r.d)); break;
	}
	if constexpr (A == 0x10) v1 = f2u(u2f(r.d) / u2f(r.a));
	if constexpr (A == 0x11) v1 = r.d ? r.d ^ 0x80000000 : 0;
	if constexpr (A == 0x13) v1 = f2u(u2f(r.b) + u2f(r.a));
	if constexpr (A == 0x14) v1 = f2u(u2f(r.b) - u2f(r.a));
	if constexpr (A == 0x16) v1 = r.d >> r.sft;
	if constexpr (A == 0x17) v1 = r.d << r.sft;
	if constexpr (A == 0x18) v1 = s32(r.d) >> r.sft;
	if constexpr (A == 0x19) v1 = s32(r.d) << r.sft;
	if constexpr (A == 0x1a) v1 = r.d + r.a;
	if constexpr (A == 0x1b) v1 = r.d - r.a;
}
template<u32 A> TGP_INLINE static void done_1(regs &r, u32 v1)
{
	if constexpr ((A >= 0x01 && A <= 0x04) || A == 0x0e || A == 0x0f || (A >= 0x16 && A <= 0x1b)) r.d = r.fl = v1;
}
template<u32 A> TGP_INLINE static void done_2(regs &r, u32 v1, u32 v2, u32 &cyc)
{
	constexpr bool both = A == 0x09 || A == 0x0a || A == 0x0d;
	constexpr bool d = both || A == 0x06 || A == 0x07 || A == 0x0b || A == 0x0c || A == 0x10 || A == 0x11 || A == 0x13 || A == 0x14;
	if constexpr (d) r.d = v1;
	if constexpr (d || A == 0x05) r.fl = v1 == 0x80000000 ? 0 : v1;
	if constexpr (both) r.p = v2;
	if constexpr (A == 0x08) r.p = v1;
	if constexpr (d || A == 0x05 || A == 0x08) cyc++;
}

// One instruction that isn't a branch; false: it waits for input (nothing done, to be tried again)
template<u32 O> TGP_INLINE bool step(regs &r, u32 &cyc)
{
	constexpr u32 KIND = O >> 26, R1 = O & 0x1ff, R2 = O >> 9 & 0x1ff, OP = O >> 18 & 7;
	u32 v = 0, w = 0, v1 = 0, v2 = 0;
	if constexpr (KIND == 0x00) {
		constexpr u32 A = O >> 21 & 0x1f;
		alu<A>(r, v1, v2);
		if constexpr (OP == 0 || OP == 1) {
			if (!get(ea0<R1>(r), v)) return false;
			w = tgp_lle::io_r(ea1<R2>(r));
		} else if constexpr (OP == 3) {
			if (!get(ea0<R1>(r), v) || !get(ea1<R2>(r) + 0x200, w)) return false;
		} else if constexpr (OP == 4) {
			if (!get(ea0<R1>(r) + 0x200, v) || !get(ea1<R2>(r), w)) return false;
		}
		if constexpr (OP == 0 || OP == 1 || OP == 3 || OP == 4) { step_x<R1>(r.x0, r.i0); step_x<R2>(r.x1, r.i1); r.a = v; r.b = w; }
		done_1<A>(r, v1);
		done_2<A>(r, v1, v2, cyc);
	} else if constexpr (KIND == 0x07) {
		constexpr u32 A = O >> 21 & 0x1f, SUB = OP == 7 ? 8 + (R2 >> 6) : OP;
		alu<A>(r, v1, v2);
		if constexpr (SUB <= 1 || SUB == 3) { if (!load_0<R1>(r, v)) return false; }
		if constexpr (SUB == 2) { v = tgp_lle::io_r(ea0<R1>(r)); step_x<R1>(r.x0, r.i0); }
		if constexpr (SUB == 4) { if (!load_0<R1, 0x200>(r, v)) return false; }
		if constexpr (SUB == 5 || SUB == 13) { v = prog[ea0<R1>(r) & 0x7ff]; step_x<R1>(r.x0, r.i0); }
		if constexpr (SUB == 8 || SUB == 9) v = read_reg<R2>(r);
		if constexpr (SUB == 10) { if (!load_1<R1, 0x200>(r, v)) return false; }
		if constexpr (SUB == 11) { if (!load_1<R1>(r, v)) return false; }
		if constexpr (SUB == 12) { v = tgp_lle::io_r(ea1<R1>(r)); step_x<R1>(r.x1, r.i1); }
		if constexpr (SUB == 14) v = read_reg<R1>(r);
		done_1<A>(r, v1);
		if constexpr (SUB <= 1) store_io<R2>(r, v);
		if constexpr (SUB == 2 || SUB == 4 || SUB == 5) store_1<R2>(r, v);
		if constexpr (SUB == 3) store_1<R2, 0x200>(r, v);
		if constexpr (SUB == 8) store_1<R1>(r, v);
		if constexpr (SUB == 9) store_io<R1>(r, v);
		if constexpr (SUB >= 10 && SUB <= 14) write_reg<R2>(r, v);
		done_2<A>(r, v1, v2, cyc);
	} else if constexpr (KIND == 0x0e) {
		constexpr u32 N = u32(util::sext(O, 24));
		if constexpr ((O >> 24 & 3) == 0) r.p = (r.p & 0xffffff000000) | (O & 0xffffff);
		if constexpr ((O >> 24 & 3) == 1) r.a = N;
		if constexpr ((O >> 24 & 3) == 2) r.b = N;
		if constexpr ((O >> 24 & 3) == 3) r.d = N;
	} else if constexpr (KIND == 0x0f) {
		constexpr u32 A = O >> 20 & 0x1f, SUB = O >> 17 & 7;
		alu<A>(r, v1, v2);
		if constexpr (SUB == 0) { if (O & 4) r.a = 0; if (O & 8) r.b = 0; if (O & 0x10) r.d = 0; }
		if constexpr (SUB == 2) r.r = u8(O & 0x8000 ? read_reg<O>(r) : O);
		else done_1<A>(r, v1);
	} else if constexpr (KIND >= 0x10 && KIND <= 0x1f)
		write_reg<(O >> 24)>(r, u32(util::sext(O, 24)));
	cyc++;
	return true;
}
