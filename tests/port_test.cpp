// The port's own changes, on the PC and without ROMs: the sound board on its thread gives the same
// samples and answers as on the caller's, and the whole machine runs alike with and without the thread.
#include "../src/machine/model1.h"
#include "../src/rt/coro.h"
#include "../src/rt/rec_rt.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <chrono>
static void trace(const char *what, int n)   // log.txt on the Vita
{
#ifdef __vita__
	static const auto t0 = std::chrono::steady_clock::now();
	fprintf(stderr, "test %s %d at %d ms\n", what, n, int(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count()));
#endif
}
#define CHECK(x) do { if (!(x)) throw std::runtime_error("line " + std::to_string(__LINE__) + ": " #x); } while (0)

// echoes each byte it is sent, plus one, and rings the YM's registers
static const uint16_t echo[] = {
	0x46fc, 0x2000,                  // 400 move.w #$2000,SR
	0x5287, 0x60fc,                  // 404 addq.l #1,D7; bra.s 404
	0x1a39, 0x00c2, 0x0001,          // 408 move.b ($c20001).l,D5
	0x5205, 0x13c5, 0x00c2, 0x0001,  // 40e addq.b #1,D5; move.b D5,($c20001).l
	0x4e73,                          // 416 rte
};
static std::vector<uint8_t> sound_rom()
{
	std::vector<uint8_t> rom(0xc0000);
	auto put32 = [&](size_t a, uint32_t v) { for (int i = 0; i < 4; i++) rom[a + i] = uint8_t(v >> (24 - 8 * i)); };
	put32(0, 0xf0fff0); put32(4, 0x400); put32(0x68, 0x408);
	for (size_t i = 0; i < std::size(echo); i++) { rom[0x400 + i * 2] = echo[i] >> 8; rom[0x401 + i * 2] = uint8_t(echo[i]); }
	return rom;
}
static void sound()
{
	auto rom = sound_rom();
	std::vector<uint8_t> pcm1, pcm2, tx[2];
	std::vector<int16_t> out[2];
	const double usec = 656.0 / 16;
	for (int threaded = 0; threaded < 2; threaded++) {
		m1audio board(rom, pcm1, pcm2);
		board.reset();
		{
			audio_async async(board, usec);
			for (int f = 0; f < 200; f++) {
				if (f % 40 == 0) trace(threaded ? "sound thread, frame" : "sound, frame", f);
				for (int line = 0; line < 424; line++) {
					const bool byte = (f * 424 + line) % 97 == 0;
					if (threaded) { if (byte) async.rx(uint8_t(f + line)); async.line(); }
					else { if (byte) board.rx_byte(uint8_t(f + line)); board.run(usec, out[0]); while (board.tx_pending()) tx[0].push_back(board.tx_byte()); }
				}
				if (threaded) { async.end_frame(out[1]); while (async.has_reply()) tx[1].push_back(async.reply()); }
			}
			if (threaded) { async.collect(out[1]); while (async.has_reply()) tx[1].push_back(async.reply()); }
		}
	}
	CHECK(tx[0].size() > 500);
	CHECK(tx[0] == tx[1]);
	CHECK(!out[0].empty() && out[0] == out[1]);
	printf("sound thread: %zu answers and %zu samples the same\n", tx[0].size(), out[0].size() / 2);
}
static coro_ctx host_ctx, game_ctx;
static int g_steps;
static void co(void *arg) { double d = 1.5; for (int i = 0;; i++) { d = d * 1.25 + i; g_steps += *static_cast<int *>(arg) + (d > 0); coro_switch(&game_ctx, &host_ctx); } }
static void coroutine()
{
	static std::vector<char> stack(1 << 16);
	int three = 3;
	coro_init(&game_ctx, stack.data(), stack.size(), co, &three);
	double keep = 0.1;
	for (int i = 0; i < 1000; i++) { coro_switch(&host_ctx, &game_ctx); keep += 0.1; }
	CHECK(g_steps == 4000 && keep > 100.0 && keep < 100.2);
	puts("coroutine: ok");
}
// a board whose program is one branch to itself: no ROM needed
model1::regions port_test_board()
{
		model1::regions r;
		r.title = game::id{ "swa" };
		r.maincpu.assign(0x2000000, 0xff);
		for (size_t base : { size_t(0xfffff0), size_t(0x1fffff0) }) { r.maincpu[base] = 0x6a; r.maincpu[base + 1] = 0; }   // br self
		r.copro_tables.assign(0x40000, 0); r.polygons.assign(0x1000000, 0);
		r.sndcpu = sound_rom(); r.pcm1.assign(0x400000, 0); r.pcm2.assign(0x400000, 0);
		return r;
}
static void machine()
{
	auto run = [](bool mix, bool recompiled = false) {
		model1 m(port_test_board());
		m.enable_sound();
		m.reset();
		if (recompiled) { rec::attach(m.cpu(), "selftest"); m.run_cpu = [](int n) { rec::run(n); }; }
		std::vector<uint32_t> seen;
		for (int f = 0; f < 60; f++) {
			if (f % 20 == 0) trace(mix ? "board with thread, frame" : "board, frame", f);
			if (mix) m.set_sound_thread(f / 7 & 1);
			m.run_frame();
			uint32_t h = m.cpu().pc();
			for (int i = 0; i < m.frame_w() * m.frame_h(); i += 13) h = h * 31 + m.frame().data()[i];
			seen.push_back(h);
		}
		m.set_sound_thread(false);
		if (recompiled) { CHECK(rec::fallback_count() == 0); rec::detach(m.cpu()); }
		return std::pair(seen, m.m_audio_out);
	};
	const auto a = run(false), b = run(true);
	CHECK(a.first == b.first);
	CHECK(!a.second.empty() && a.second == b.second);
	if (rec::find_game("selftest")) {
		CHECK(run(true, true) == a);
		fprintf(stderr, "recompiled code: the same as the interpreter, no fallbacks\n");
	}
	printf("machine: %zu frames and %zu samples the same, switching the thread on and off\n", a.first.size(), a.second.size() / 2);
}
// "" when all is well
std::string port_tests()
{
	try { sound(); coroutine(); machine(); }
	catch (const std::exception &e) { return e.what(); }
	return "";
}
#ifndef __vita__
int main()
{
	const std::string bad = port_tests();
	puts(bad.empty() ? "port tests passed" : ("FAILED " + bad).c_str());
	return !bad.empty();
}
#endif
