// Model 1 on PS Vita: a benchmark of what each part of the board costs, and a bare playable mode.
//   ux0:data/model1/   swa.zip, vr.zip, vf.zip, wingwar.zip, netmerc.zip, with model1io.zip / model1io2.zip
//   ux0:data/model1/bench.txt   the results (written as they come); log.txt: messages
#include "../src/machine/zones.h"
#include "../src/machine/model1.h"
#include "../src/machine/model1_romset.h"
#include "../src/games/script.h"
#include "../src/rt/rec_rt.h"
#include "service.h"
#include "ui.h"
#include "font.h"
#include "detail.h"
#include <arm_neon.h>
#include <malloc.h>
#undef quad
#include <exception>
#include <atomic>
#include <cstdarg>
#include <pthread.h>
#include <psp2/audioout.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/dmac.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

extern "C" {
int _newlib_heap_size_user = 208 * 1024 * 1024;
extern uint8_t *m1_game_stack;          // the recompiled code's stack (rec_rt.cpp): part of this program's thread's
extern size_t m1_game_stack_size;

// the library's threads start with a 4 KB stack
int __real_pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
int __wrap_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *arg)
{
	if (a) return __real_pthread_create(t, a, f, arg);
	pthread_attr_t mine;
	pthread_attr_init(&mine);
	pthread_attr_setstacksize(&mine, 512 * 1024);
	const int r = __real_pthread_create(t, &mine, f, arg);
	pthread_attr_destroy(&mine);
	return r;
}
}

static constexpr int CORE[4] = { SCE_KERNEL_CPU_MASK_USER_0, SCE_KERNEL_CPU_MASK_USER_1, SCE_KERNEL_CPU_MASK_USER_2, SCE_KERNEL_CPU_MASK_SYSTEM };
static bool g_core4 = false;   // whether the system lets the app use the fourth core

// The main board is on core 0. The rows' two workers: cores 1 and 2. The sound: core 3 when the
// system allows it, else core 2. The picture's own thread: core 1 (it shares the rows with the workers).
extern "C" void m1_worker_started(int kind, int index)
{
	const int core = kind == M1_WORKER_AUDIO ? (g_core4 ? 3 : 2) : kind == M1_WORKER_PICTURE ? 1 : 1 + index % 2;
	const int r = sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), CORE[core]);
	// The console runs the first in order, not a bit of each: the sound before the rows it shares a core with
	// (the next frame waits for it), and all of them after nothing else (the game's thread is at 160).
	sceKernelChangeThreadPriority(sceKernelGetThreadId(), kind == M1_WORKER_AUDIO ? 150 : kind == M1_WORKER_PICTURE ? 165 : 170);
	fprintf(stderr, "worker kind %d #%d on core %d: %08x\n", kind, index, core, r);
}

static uint64_t now_us() { return sceKernelGetProcessTimeWide(); }

// ---- The screen: its own 960x544, or 720x408, which the display hardware enlarges to that ----
static int FB_W = 720, FB_H = 408, FB_PITCH = 768;
static void screen_size(bool native)      // (with no picture being shown: from the next flip)
{
	FB_W = native ? 960 : 720; FB_H = native ? 544 : 408; FB_PITCH = native ? 960 : 768;
}
static uint32_t *g_fb[3];                 // one shown, one waiting to be, one being drawn into
static int g_back = 0;

static bool screen_init()
{
	const size_t size = (960 * 544 * 4 + 0x3ffff) & ~size_t(0x3ffff);
	for (auto &fb : g_fb) {
		const SceUID id = sceKernelAllocMemBlock("fb", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, size, nullptr);
		void *p = nullptr;
		if (id < 0 || sceKernelGetMemBlockBase(id, &p) < 0) return false;
		fb = static_cast<uint32_t *>(p);
		memset(fb, 0, size);
	}
	return true;
}
static void flip()
{
	SceDisplayFrameBuf f = {};
	f.size = sizeof f;
	f.base = g_fb[g_back];
	f.pitch = FB_PITCH;
	f.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
	f.width = FB_W; f.height = FB_H;
	const int r = sceDisplaySetFrameBuf(&f, SCE_DISPLAY_SETBUF_NEXTFRAME);
	static bool told = false;
	if (r < 0 && !told) { told = true; fprintf(stderr, "sceDisplaySetFrameBuf: %08x\n", r); }
	g_back = (g_back + 1) % 3;
}
static void clear_screen() { memset(g_fb[g_back], 0, FB_PITCH * FB_H * 4); }
static void text(int x, int y, const char *s, uint32_t colour = 0xffffffff)
{
	for (; *s && x + 8 <= FB_W; s++, x += 7) {
		const int c = uint8_t(*s) < 32 || uint8_t(*s) > 126 ? '?' : *s;
		for (int r = 0; r < 12 && y + r < FB_H; r++)
			for (int b = 0; b < 8; b++)
				g_fb[g_back][(y + r) * FB_PITCH + x + b] = (FONT[c - 32][r] & (0x80 >> b)) ? colour : 0xff000000;
	}
}
// The app's look (ui.h): the loading screen until a game starts, and the report over the same background
static std::unique_ptr<ui::art> g_art;
static bool g_loading = false;            // the loading screen instead of the report
static std::string g_doing;
static void show_canvas()
{
	screen_size(true);
	for (int y = 0; y < FB_H; y++) memcpy(g_fb[g_back] + size_t(y) * FB_PITCH, &ui::canvas[size_t(y) * ui::W], ui::W * 4);
}
static void show_loading()
{
	g_art->loading(g_doing);
	show_canvas();
	flip();
	sceDisplayWaitVblankStart();
}
// n pixels (a multiple of 8) from the game's order of colours to the screen's
static inline void screen_colours(uint32_t *d, const uint32_t *s, size_t n)
{
	const uint32_t *const end = s + n;
	if (!n) return;
	asm volatile(
		"vmov.i32 q10, #0xff000000\n"
		"1: pld [%[s], #192]\n"
		"vld1.32 {d16-d19}, [%[s]]!\n"
		"vrev32.8 q8, q8\n"
		"vrev32.8 q9, q9\n"
		"vshr.u32 q8, q8, #8\n"
		"vshr.u32 q9, q9, #8\n"
		"vorr q8, q8, q10\n"
		"vorr q9, q9, q10\n"
		"cmp %[s], %[end]\n"
		"vst1.32 {d16-d19}, [%[d]]!\n"
		"blo 1b\n"
		: [s] "+r"(s), [d] "+r"(d) : [end] "r"(end) : "q8", "q9", "q10", "cc", "memory");
}
// rows from-to of a picture W x H, starting at `px`
static void blit(const uint32_t *px, int from, int to, int W, int H)
{
	const int w = std::min(W, FB_W), h = std::min(H, FB_H);
	const int x0 = (FB_W - w) / 2, y0 = (FB_H - h) / 2;
	for (int y = from; y < std::min(to, h); y++) screen_colours(g_fb[g_back] + (y + y0) * FB_PITCH + x0, px + size_t(y - from) * W, w);
}
// the same with rows that needn't be kept: their colours changed where they are, and copied by the console's
// copying hardware if it's faster (screen_test) and they're whole rows of the screen
static bool g_dma = false;
static void blit_rows(uint32_t *px, int from, int to, int W, int H)
{
	if (!g_dma || W != FB_W || W != FB_PITCH || H != FB_H || to > H) { blit(px, from, to, W, H); return; }
	const size_t n = size_t(to - from) * W;
	screen_colours(px, px, n);
	if (sceDmacMemcpy(g_fb[g_back] + size_t(from) * W, px, n * 4) < 0) memcpy(g_fb[g_back] + size_t(from) * W, px, n * 4);
}
static void blit(const bitmap_rgb32 &b) { blit(b.data(), 0, b.height(), b.width(), b.height()); }
static void say(const char *f, ...);
#include "gxm.h"
static std::unique_ptr<gxm_out> g_gpu;          // the graphics chip, if it can be used
// Which way a picture gets to the screen sooner, in bands of 32 rows as they come; and that it gets there right
static void screen_test()
{
	constexpr int W = 960, H = 544, ROWS = 32;
	screen_size(true);
	std::vector<uint32_t> band(size_t(W) * ROWS);
	auto fill = [&] { for (size_t i = 0; i < band.size(); i++) band[i] = uint32_t(i * 2654435761u) & 0xffffff; };
	auto right = [&](int y) {
		for (size_t i = 0; i < band.size(); i += 61) {
			const uint32_t c = uint32_t(i * 2654435761u) & 0xffffff;
			if (g_fb[g_back][size_t(y) * W + i] != (0xff000000 | (c & 0xff) << 16 | (c & 0xff00) | c >> 16)) return false;
		}
		return true;
	};
	double took[2] = {};
	bool ok[2] = { true, true };
	for (int how = 0; how < 2; how++) for (int y = 0; y < H; y += ROWS) {
		fill();
		g_dma = how;
		const uint64_t t0 = now_us();
		blit_rows(band.data(), y, y + ROWS, W, H);
		took[how] += (now_us() - t0) / 1000.0;
		if (y % 128 == 0) ok[how] &= right(y);
	}
	g_dma = ok[1] && took[1] < took[0];
	clear_screen();
	screen_size(false);
	say("A picture to the screen: %.1f ms by a core%s, %.1f by the copying hardware%s: with %s", took[0], ok[0] ? "" : " (WRONG)", took[1], ok[1] ? "" : " (wrong)", g_dma ? "the hardware" : "a core");
}

// ---- The report: on screen, and in bench.txt ----
static const char *DIR = "ux0:data/model1/";
static std::vector<std::string> g_lines;
static FILE *g_out;
static void show_report(const char *status = nullptr)
{
	if (g_loading) return;
	if (g_art && FB_W == ui::W) { g_art->start(g_art->back); show_canvas(); }
	else clear_screen();
	const size_t fit = FB_H / 12 - 2, from = g_lines.size() > fit ? g_lines.size() - fit : 0;
	for (size_t i = from; i < g_lines.size(); i++) text(4, int(i - from) * 12, g_lines[i].c_str());
	if (status) text(4, FB_H - 14, status, 0xff40e0ff);
	flip();
	sceDisplayWaitVblankStart();
}
static void say(const char *f, ...)
{
	char s[256];
	va_list a;
	va_start(a, f);
	vsnprintf(s, sizeof s, f, a);
	va_end(a);
	g_lines.push_back(s);
	fprintf(stderr, "%s\n", s);
	if (g_out) { fprintf(g_out, "%s\n", s); fflush(g_out); }
	show_report();
}

// ---- The cores ----
struct core_job { int kind; uint64_t us; };
static std::atomic<int> g_go{0};
static constexpr size_t BIG = 3 << 18;    // words, 3 MB each: more than the caches (the second one is 2 MB)
static uint32_t *g_big[4];
static int core_thread(SceSize, void *arg)
{
	core_job *j = *static_cast<core_job **>(arg);
	const int me = j->kind >> 8, kind = j->kind & 0xff;
	while (!g_go.load()) sceKernelDelayThread(50);
	const uint64_t t0 = now_us();
	if (kind == 0) {                       // sums that stay in the core
		uint32_t a = 1, b = 7;
		float f = 1.0f;
		for (int i = 0; i < 12000000; i++) { a = a * 1664525u + b; b ^= a >> 13; f = f * 0.999f + 0.5f; }
		g_big[me][0] = a + b + uint32_t(f);
	} else if (kind == 2) {                // read only, asked for ahead
		uint32_t s = 0;
		for (int r = 0; r < 8; r++) for (size_t i = 0; i < BIG; i += 8) { __builtin_prefetch(&g_big[me][i + 32]); s += g_big[me][i]; }
		g_big[me][1] = s;
	} else if (kind == 3) {                // read only
		uint32_t s = 0;
		for (int r = 0; r < 8; r++) for (size_t i = 0; i < BIG; i += 8) s += g_big[me][i];
		g_big[me][1] = s;
	} else {                               // memory all the way
		uint32_t s = 0;
		for (int r = 0; r < 8; r++) for (size_t i = 0; i < BIG; i += 8) { s += g_big[me][i]; g_big[me][i] = s; }
		g_big[me][1] = s;
	}
	j->us = now_us() - t0;
	return sceKernelExitThread(0);
}
static double run_cores(int n, int kind)   // the work done a second, all cores together (relative)
{
	core_job jobs[4];
	SceUID id[4];
	g_go = 0;
	for (int i = 0; i < n; i++) {
		jobs[i] = { kind | i << 8, 0 };
		core_job *p = &jobs[i];
		id[i] = sceKernelCreateThread("core", core_thread, 0x40, 0x10000, 0, CORE[i], nullptr);
		if (id[i] < 0 || sceKernelStartThread(id[i], sizeof p, &p) < 0) {
			g_go = 1;
			for (int k = 0; k < i; k++) { sceKernelWaitThreadEnd(id[k], nullptr, nullptr); sceKernelDeleteThread(id[k]); }
			if (id[i] >= 0) sceKernelDeleteThread(id[i]);
			return 0;
		}
	}
	g_go = 1;
	double rate = 0;
	for (int i = 0; i < n; i++) { sceKernelWaitThreadEnd(id[i], nullptr, nullptr); sceKernelDeleteThread(id[i]); rate += 1e6 / std::max<uint64_t>(jobs[i].us, 1); }
	return rate;
}
static void cores()
{
	const SceUID t = sceKernelCreateThread("core4", core_thread, 0x40, 0x10000, 0, CORE[3], nullptr);
	g_core4 = t >= 0;
	if (g_core4) sceKernelDeleteThread(t);
	say("Clocks: CPU %d MHz, bus %d, GPU %d", scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency());
	say("Fourth core: %s", g_core4 ? "available" : "kept by the system (3 cores for the game)");
	const uint64_t t0 = now_us();
	for (int i = 0; i < 10000; i++) now_us();
	say("Reading the clock: %.2f us", (now_us() - t0) / 10000.0);
	const int n = g_core4 ? 4 : 3;
	for (int i = 0; i < n; i++) if (!(g_big[i] = static_cast<uint32_t *>(calloc(BIG, 4)))) return;
	const double c1 = run_cores(1, 0), m1 = run_cores(1, 1);
	say("One core: 12 M sums in %.0f ms, 8 x 3 MB of memory in %.0f ms", 1e3 / c1, 1e3 / m1);
	const double r1 = run_cores(1, 3), p1 = run_cores(1, 2);
	say("Only read: %.0f ms, and asked for ahead %.0f; on %d cores x%.2f and x%.2f", 1e3 / r1, 1e3 / p1, n, run_cores(n, 3) / r1, run_cores(n, 2) / p1);
	for (int i = 2; i <= n; i++) say("%d cores: sums x%.2f, memory x%.2f of one", i, run_cores(i, 0) / c1, run_cores(i, 1) / m1);
	auto fill = [&](uint32_t *p) {             // a screen's worth, as the drawing does
		const uint64_t f0 = now_us();
		const uint32x4_t v = vdupq_n_u32(0xff000000);
		for (int r = 0; r < 4; r++) for (size_t i = 0; i < 960 * 544; i += 4) vst1q_u32(p + i, v);
		return (now_us() - f0) / 4000.0;
	};
	const double heap = fill(g_big[0]), screen = fill(g_fb[g_back]);
	say("A screen written: %.1f ms to memory, %.1f ms to the screen's", heap, screen);
	for (auto &p : g_big) { free(p); p = nullptr; }
	screen_test();
}

// The graphics chip made ready and tried. gpu.try is there while it's tried: found at the start, the last time it
// didn't get to the end of that, and this time the processor does it all
static const std::string GPU_TRY = std::string(DIR) + "gpu.try";
static void gpu_trying(bool on)
{
	if (!on) { remove(GPU_TRY.c_str()); return; }
	if (FILE *p = fopen(GPU_TRY.c_str(), "w")) { fputs("1\n", p); fclose(p); }
}
static void start_gpu()
{
	SceIoStat st;
	if (sceIoGetstat(GPU_TRY.c_str(), &st) >= 0) {
		gpu_trying(false);
		say("Graphics chip: not used this time (the last one stopped while trying it)");
		return;
	}
	gpu_trying(true);
	auto gpu = std::make_unique<gxm_out>();
	double ms = 0;
	const bool good = gpu->start() && gpu->test(&ms);
	gpu_trying(false);
	if (good) say("Graphics chip: its test picture has %d points wrong, %d a little off, by %d at most", gpu->far, gpu->near, gpu->most);
	if (good && !gpu->off.empty()) say("Graphics chip: NOT used unless asked with SELECT + R: %s", gpu->off.c_str());
	else if (good) say("Graphics chip: works, a test picture in %.1f ms; a screen written to its memory in %.1f ms, to its own in %.1f: the layers in %s", ms, gpu->plain_ms, gpu->video_ms, gpu->layers_in_cdram ? "its own" : "the console's");
	else say("Graphics chip: NOT used: %s", gpu->bad.c_str());
	if (good) g_gpu = std::move(gpu); else gpu.release();       // (what it has mapped stays)
}

// ---- What to look at when it stops: the last line of log.txt ----
static int g_steps = 60;                  // the first ones only
static void step(const char *f, ...)
{
	if (g_steps <= 0) return;
	g_steps--;
	va_list a;
	va_start(a, f);
	vfprintf(stderr, f, a);
	va_end(a);
	fputc('\n', stderr); fflush(stderr);
}
static void on_terminate()
{
	const char *what = "no exception";
	if (std::exception_ptr p = std::current_exception()) try { std::rethrow_exception(p); } catch (const std::exception &x) { what = x.what(); } catch (...) { what = "unknown"; }
	fprintf(stderr, "terminate: %s\n", what); fflush(stderr);
	sceKernelExitProcess(1);
}

// ---- Controls ----
static uint8_t axis(game::host_axis a, const SceCtrlData &p)
{
	auto dead = [](uint8_t v) { return uint8_t(abs(int(v) - 128) < 18 ? 128 : v); };
	switch (a) {
	case game::host_axis::left_x: return dead(p.lx);
	case game::host_axis::left_y: return dead(p.ly);
	case game::host_axis::right_x: return dead(p.rx);
	case game::host_axis::right_y: return dead(p.ry);
	case game::host_axis::left_trigger: return p.buttons & SCE_CTRL_LTRIGGER ? 255 : 0;
	case game::host_axis::right_trigger: return p.buttons & SCE_CTRL_RTRIGGER ? 255 : 0;
	default: return 128;
	}
}
static void controls(model1 &m, std::string_view game, service::menu &tests)
{
	SceCtrlData p;
	sceCtrlPeekBufferPositive(0, &p, 1);
	const bool down = p.buttons & SCE_CTRL_DOWN, cross = p.buttons & SCE_CTRL_CROSS;
	if (tests.on) p.buttons &= ~SCE_CTRL_CROSS;     // (the test menu's: not the game's button too)
	const auto &io = game::get_io_profile(game::id{ game });
	for (size_t c = 0; c < 8; c++)
		if (io.host_axis_defaults[c] != game::host_axis::none && !io.analog_controls[c].empty() && io.analog_player[c] == 0)
			m.set_analog_input(int(c), io.analog_port(c, axis(io.host_axis_defaults[c], p)));
	uint8_t sys = 0, p1 = 0;
	auto on = [&](uint32_t b, uint8_t &port, uint8_t bit) { if (p.buttons & b) port |= bit; };
	on(SCE_CTRL_SELECT, sys, 0x01);
	on(SCE_CTRL_START, sys, 0x10);
	if (game == "swa") {
		on(SCE_CTRL_RTRIGGER | SCE_CTRL_CROSS, p1, 0x01);
		on(SCE_CTRL_LTRIGGER | SCE_CTRL_CIRCLE, p1, 0x02);
		on(SCE_CTRL_TRIANGLE, p1, 0x10);
	} else if (game == "vf") {             // square guard, cross punch, circle kick; triangle, R and L: two at once
		on(SCE_CTRL_CROSS | SCE_CTRL_TRIANGLE | SCE_CTRL_RTRIGGER, p1, 0x01);
		on(SCE_CTRL_CIRCLE | SCE_CTRL_RTRIGGER | SCE_CTRL_LTRIGGER, p1, 0x02);
		on(SCE_CTRL_SQUARE | SCE_CTRL_TRIANGLE | SCE_CTRL_LTRIGGER, p1, 0x04);
		if (p.buttons & SCE_CTRL_DOWN || p.ly > 192) p1 |= 0x10;
		if (p.buttons & SCE_CTRL_UP || p.ly < 64) p1 |= 0x20;
		if (p.buttons & SCE_CTRL_RIGHT || p.lx > 192) p1 |= 0x40;
		if (p.buttons & SCE_CTRL_LEFT || p.lx < 64) p1 |= 0x80;
	} else if (game == "netmerc") {        // cross or R the trigger, circle or L the thumb's
		on(SCE_CTRL_RTRIGGER | SCE_CTRL_CROSS, p1, 0x01);
		on(SCE_CTRL_LTRIGGER | SCE_CTRL_CIRCLE, p1, 0x02);
		on(SCE_CTRL_TRIANGLE, p1, 0x04);
	} else {
		on(SCE_CTRL_UP, sys, 0x20); on(SCE_CTRL_RIGHT, sys, 0x40); on(SCE_CTRL_DOWN, sys, 0x80); on(SCE_CTRL_LEFT, p1, 0x01);
		if (game == "vr") { on(SCE_CTRL_CROSS, p1, 0x20); on(SCE_CTRL_CIRCLE, p1, 0x10); }
		else { on(SCE_CTRL_CROSS, p1, 0x10); on(SCE_CTRL_CIRCLE, p1, 0x20); on(SCE_CTRL_SQUARE, p1, 0x40); }
	}
	tests.frame(m, sys, down, cross);
	m.m_inputs[0] = uint8_t(~sys);
	m.m_inputs[1] = uint8_t(~p1);
	m.m_inputs[2] = 0xff;
}

// ---- Sound out ----
static m1_mutex g_snd_mu;
static std::vector<int16_t> g_snd;
static std::atomic<bool> g_snd_on{false};
// what went wrong on the way out since last asked: buffers with a hole in them, samples thrown away
static std::atomic<int> g_snd_short{0}, g_snd_lost{0}, g_snd_low{1 << 30}, g_snd_high{0};
// It starts with some waiting, and again after running out, each time with more; played up to 0.5% faster or
// slower to keep that much; and it fades out and in at a hole, instead of a click.
struct sound_out
{
	static constexpr int LEN = 512, FADE = 128, MOST = 6000;
	bool playing = false;
	int target = 2400, fade_in = 0;
	double level = 0, at = 0;                          // the usual samples waiting; how far into the first one
	void fill(int16_t *out)                            // (with g_snd_mu)
	{
		const int have = int(g_snd.size() / 2);
		if (!playing) {
			if (have < target) return;
			playing = true; level = have; at = 0; fade_in = 0;
		}
		g_snd_low = std::min(int(g_snd_low), have); g_snd_high = std::max(int(g_snd_high), have);
		level += (have - level) / 32;
		const double off = (level - target) / target;
		const double rate = std::fabs(off) < 0.1 ? 1 : 1 + std::clamp(off * 0.01, -0.005, 0.005);
		const int n = std::min(LEN, std::max(0, int((have - 1 - at) / rate)));     // (each needs the next one too)
		for (int i = 0; i < n; i++) {
			const int k = int(at), part = int((at - k) * 32768);
			int gain = std::min(FADE, fade_in);
			if (fade_in < FADE) fade_in++;
			if (n < LEN) gain = std::min(gain, n - 1 - i);
			for (int c = 0; c < 2; c++) {
				const int a = g_snd[k * 2 + c], b = g_snd[k * 2 + 2 + c];
				const int v = a + int((int64_t(b - a) * part) >> 15);
				out[i * 2 + c] = int16_t(gain < FADE ? v * gain / FADE : v);
			}
			at += rate;
		}
		const int used = std::min(int(at), have);
		g_snd.erase(g_snd.begin(), g_snd.begin() + used * 2);
		at -= used;
		if (n < LEN) { g_snd_short++; playing = false; target = std::min(MOST, target + 800); }
	}
};
static int sound_thread(SceSize, void *)
{
	constexpr int LEN = sound_out::LEN;
	const int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, LEN, 48000, SCE_AUDIO_OUT_MODE_STEREO);
	if (port < 0) { fprintf(stderr, "sceAudioOutOpenPort: %08x\n", port); return sceKernelExitThread(0); }
	static int16_t buf[2][LEN * 2];
	static sound_out out;
	for (int k = 0;; k ^= 1) {
		memset(buf[k], 0, sizeof buf[k]);
		if (g_snd_on) {
			std::lock_guard<m1_mutex> l(g_snd_mu);
			out.fill(buf[k]);
		}
		sceAudioOutOutput(port, buf[k]);
	}
}

// ---- The game ----
std::string port_tests();             // tests/port_test.cpp
model1::regions port_test_board();

struct config { const char *name; bool sound_thread; int rows; bool apart; bool probe; int shape; bool extras = false; };   // apart: the picture made while the next frame runs
// The arcade's 4:3, or the same height with 720 columns: the console's whole width, without stretching
static constexpr float SHAPE_43 = 4.0f / 3.0f, SHAPE_WIDE = 720.0f / 496.0f * 4.0f / 3.0f;
enum { AT_43, AT_WIDE, AT_NATIVE };       // AT_NATIVE: 960x544, every pixel of the console's (needs the picture's thread)
static int set_shape(model1 &m, int shape)
{
	m.finish_picture();
	if (shape == AT_NATIVE && !m.set_fit(960, 544)) shape = AT_WIDE;
	if (shape != AT_NATIVE) m.set_aspect(shape == AT_WIDE ? SHAPE_WIDE : SHAPE_43);
	screen_size(shape == AT_NATIVE);
	return shape;
}

// What each part of a picture takes, the heaviest first
static void say_zones(double n)
{
	std::sort(m1_zones::list, m1_zones::list + m1_zones::count, [](auto &a, auto &b) { return a.time > b.time; });
	std::string where = "Picture:";
	for (int i = 0; i < m1_zones::count && i < 12; i++) {
		char z[80];
		const char *name = m1_zones::list[i].name;
		snprintf(z, sizeof z, "%s%s %.1f", i ? ", " : " ", strncmp(name, "M1 ", 3) ? name : name + 3, m1_zones::list[i].time / n);
		where += z;
		if (i == 5) { say("%s", where.c_str()); where = "  "; }
	}
	say("%s", where.c_str());
}

static void benchmark(model1 &m, const std::string &game, const std::vector<int> &starts, bool scripted)
{
	std::unique_ptr<game::auto_play> play;
	if (scripted) play = game::make_auto_play(game::id{ game }, "", 12345, false);
	static const config CONFIGS[] = {
		{ "1 core", false, 1, false, false, AT_43 },
		{ "1 core, timed", false, 1, false, true, AT_43 },
		{ "sound + rows on other cores", true, 3, false, false, AT_43 },
		{ "+ picture beside the next frame", true, 3, true, false, AT_43 },
		{ "WIDE: sound + rows", true, 3, false, false, AT_WIDE },
		{ "WIDE: + picture beside", true, 3, true, false, AT_WIDE },
		{ "960x544: + picture beside", true, 3, true, false, AT_NATIVE },
		{ "960x544 with the repo's extras", true, 3, true, false, AT_NATIVE, true },
	};
	constexpr int ALL = int(std::size(CONFIGS));
	const int N = scripted && has_detail(game) ? ALL : ALL - 1;
	int f = 0;
	m.picture_rows = [&](const uint32_t *px, int y0, int y1) { blit_rows(const_cast<uint32_t *>(px), y0, y1, m.frame_w(), m.frame_h()); };
	m.picture_ready = [&](const bitmap_rgb32 &b, int) { if (!m.picture_in_rows) blit(b); flip(); };
	auto frame = [&] {
		f++;
		if (play) {
			const auto in = play->frame(f, m);
			for (int c = 0; c < 8; c++) if (in.analog[c] >= 0) m.set_analog_input(c, uint8_t(in.analog[c]));
			for (int p = 0; p < 3; p++) m.m_inputs[p] = uint8_t(~in.pressed[p]);
		}
		m.run_frame();
		m.m_audio_out.clear();
	};
	for (const int start : starts) {
		row_pool::get().set_limit(3);
		m.set_picture_thread(false);
		m.set_sound_thread(true);
		m.set_drawing(false);
		const uint64_t skip0 = now_us();
		const int from = f;
		while (f < start) {
			frame();
			if (f % 60 == 0) {
				char s[96];
				snprintf(s, sizeof s, "%s: running to frame %d: %d (%.1f a second)", game.c_str(), start, f, (f - from) * 1e6 / (now_us() - skip0));
				show_report(s);
			}
		}
		say("-- %s, frames %d-%d (the arcade's: 57.5 a second, 17.4 ms) --", game.c_str(), start, start + 44 * N);
		m.set_drawing(true);
		struct { double us = 0, draw = 0, snd = 0, pic = 0; int n = 0; } sum[ALL];
		model1::phase_times part;
		uint64_t quads = 0;
		m1_zones::clear();
		for (int round = 0; round < 2; round++)
			for (int c = 0; c < N; c++) {
				const config &k = CONFIGS[c];
				row_pool::get().set_limit(k.rows);
				m.set_picture_thread(k.apart);
				set_shape(m, k.shape);
				if (scripted) set_detail(m, game, k.extras);
				for (int i = 0; i < 2; i++) frame();   // (the bigger picture's memory, first)
				m.set_sound_thread(k.sound_thread);
				m.phases.lines = m.phases.tgp = k.probe;
				if (k.probe) m1_zones::start(now_us);
				m.take_sound_thread_us();
				m.take_picture_thread_us();
				for (int i = 0; i < 20; i++) {
					m.phases.clear();
					const uint64_t t0 = now_us();
					frame();
					sum[c].us += now_us() - t0;
					sum[c].draw += m.phases.draw_us;
					sum[c].n++;
					quads += m.frame_quads();
					if (k.probe) {
						part.v60_us += m.phases.v60_us; part.tgp_us += m.phases.tgp_us; part.io_us += m.phases.io_us;
						part.sound_us += m.phases.sound_us; part.tgp_calls += m.phases.tgp_calls;
					}
				}
				sum[c].snd += m.take_sound_thread_us();
				sum[c].pic += m.take_picture_thread_us();
				m.phases.lines = m.phases.tgp = false;
				m1_zones::stop();
				m.finish_picture();
				if (!k.apart) { blit(m.frame()); flip(); }
				screen_size(false);
			}
		const double n = sum[1].n * 1000.0;
		say("%d polygons; timed: V60 %.1f, TGP %.1f (%d calls), I/O %.1f, sound %.1f ms", int(quads / (40 * N)),
			(double(part.v60_us) - double(part.tgp_us)) / n, part.tgp_us / n, int(part.tgp_calls / sum[1].n), part.io_us / n, part.sound_us / n);
		say_zones(n);
		for (int c = 0; c < N; c++)
		{
			const double k = sum[c].n * 1000.0;
			char more[80] = "";
			if (CONFIGS[c].apart) snprintf(more, sizeof more, " + %.1f beside", sum[c].pic / k);
			say("%-32s%5.1f ms a frame: picture %.1f%s%s", CONFIGS[c].name, sum[c].us / k, sum[c].draw / k, more,
				CONFIGS[c].sound_thread ? (std::string(", sound ") + std::to_string(int(sum[c].snd / k)) + " apart").c_str() : "");
		}
	}
	set_shape(m, AT_43);
	if (scripted) set_detail(m, game, false);
	m.set_picture_thread(false);
	m.picture_rows = nullptr;
	m.picture_ready = nullptr;
}

static bool g_probe = false;              // perf.txt with a demo too ("probe" after its mode)
// demo: the game played by its script, with the speed noted in the report every 500 frames
// What the battery keeps goes to the card from a thread of its own, that nobody waits for
static m1_mutex g_keep_mu;
static std::vector<uint8_t> g_keep;
static std::string g_keep_name;
static int keep_thread(SceSize, void *)
{
	for (;;) {
		sceKernelDelayThread(200000);
		std::vector<uint8_t> v;
		{ std::lock_guard<m1_mutex> l(g_keep_mu); v.swap(g_keep); }
		if (!v.empty() && !service::write_file(g_keep_name, v)) fprintf(stderr, "couldn't write %s\n", g_keep_name.c_str());
	}
}

// keep: its settings and records are kept. tests: its test menu, open already if it was asked for
static void play(model1 &m, const std::string &game, bool demo, int shape, bool simple, bool keep, service::menu tests)     // simple: one core, 4:3
{
	std::unique_ptr<game::auto_play> script;
	if (demo) script = game::make_auto_play(game::id{ game }, "", 12345, false);
	int f = 0, noted_shown = 0, clear = 3;    // clear: buffers with the report still on them
	std::atomic<int> all_shown{0};
	uint64_t noted = now_us();
	row_pool::get().set_limit(simple ? 1 : 3);
	m.set_sound_thread(!simple);
	g_snd_on = true;
	const SceUID t = sceKernelCreateThread("sound out", sound_thread, 0x40, 0x4000, 0, 0, nullptr);
	if (t >= 0) sceKernelStartThread(t, 0, nullptr);
	m1_zones::clear(); m1_zones::start(now_us);
	if (keep) {
		g_keep_name = DIR + game + ".sav";
		const SceUID k = sceKernelCreateThread("settings", keep_thread, 0xbf, 0x4000, 0, 0, nullptr);
		if (k >= 0) sceKernelStartThread(k, 0, nullptr);
	}
	uint32_t kept = service::settings_mark(m), last_mark = kept;
	bool was_open = false, held3 = false;     // SELECT + CIRCLE: the test menu
	m1_mutex status_mu;
	char status[128] = "";                // the line over the picture's foot: only for what's just been changed, and the test menu's keys
	const char *told = "";                // what's just been changed, and until when it's said
	uint64_t told_until = 0;
	const auto tell = [&](const char *what) {
		told = what; told_until = now_us() + 2500000;
		if (FILE *p = demo ? nullptr : fopen("ux0:data/model1/perf.txt", "a")) { fprintf(p, "* %s\n", what); fclose(p); }
	};
	static const char *const SHAPE_NAMES[] = { "Imagen: 4:3 original (496x384)", "Imagen: 720x384 ampliada", "Imagen: nativa, 960x544" };
	bool held = false;                    // SELECT + SQUARE: the next shape
	bool extras = false, held2 = false;   // SELECT + TRIANGLE: the repo's extra detail (detail.h)
	int by_gpu = 0;                       // pictures
	bool held4 = false;                   // SELECT + R: the graphics chip or the processor
	std::string gpu_status;
	if (g_gpu) g_gpu->status = [&] { std::lock_guard<m1_mutex> l(status_mu); gpu_status = status; return gpu_status.c_str(); };
	if (g_gpu && g_gpu->off.empty() && !simple && shape == AT_NATIVE) {
		gpu_trying(true);
		m.picture_gpu = g_gpu.get();
	}
	std::atomic<unsigned> pic_took{20000};    // what a picture takes on its own threads, microseconds
	// On the picture's thread, as soon as it's done. (This thread changes what it uses after finish_picture.)
	m.picture_ready = [&](const bitmap_rgb32 &b, int) {
		if (!m.picture_in_gpu && !m.picture_in_rows) {
			if (g_gpu) g_gpu->idle();
			if (clear) { clear_screen(); clear--; }
			blit(b);
		}
		if (!m.picture_in_gpu) {
			{ std::lock_guard<m1_mutex> l(status_mu); text(4, FB_H - 12, status, 0xff40e0ff); }
			flip();
		} else {
			if (!by_gpu++) step("picture asked of the graphics chip");
			if (by_gpu == 40) gpu_trying(false);
		}
		if (all_shown < 3) step("picture shown");
		all_shown++;
		if (m.picture_started) pic_took = (pic_took * 7 + unsigned(now_us() - m.picture_started)) / 8;
	};
	m.picture_begin = [&] { if (g_gpu) g_gpu->idle(); if (clear) { clear_screen(); clear--; } };
	m.picture_rows = [&](const uint32_t *px, int y0, int y1) { blit_rows(const_cast<uint32_t *>(px), y0, y1, m.frame_w(), m.frame_h()); };
	m.set_picture_thread(!simple);
	shape = set_shape(m, simple ? AT_43 : shape);
	step("shape %d, picture %dx%d", shape, m.frame_w(), m.frame_h());
	constexpr double FRAME_US = 656.0 * 424.0 / 16.0;
	double due = double(now_us());
	int skipped = 0;
	uint64_t heard = 14695981039346656037ull, loud = 0;   // the sound's mark, as tests/game_test.cpp's
	// The game's speed comes first. With the last picture done, another one costs this thread little (the other
	// cores make it): one in two frames at least. Being made yet, only if there's time to wait for its end, or
	// after six frames without.
	bool forced = false;
	double noting = 2000;                     // what this thread's part of a picture takes
	double part_took = 3000;                  // and one of the parts it's drawn in, lately
	m.want_picture = [&](bool busy) {
		const double behind = double(now_us()) - due;
		const double left = busy ? std::max(0.0, double(pic_took) - double(now_us() - m.picture_started)) : 0;
		const bool yes = forced || skipped >= 6 || (busy ? behind + left + noting <= FRAME_US : behind <= FRAME_US || skipped >= 1);
		skipped = yes ? 0 : skipped + 1;
		return yes;
	};
	// perf.txt: where the time goes, a line every ten seconds
	struct { double frame = 0, draw = 0, pic_wait = 0, snd_wait = 0, v60 = 0, tgp = 0, io = 0, helped = 0, naps = 0; int parts = 0, tries = 0, ended = 0, tight = 0; int frames = 0, pictures = 0, timed = 0; } part;
	uint64_t part_since = now_us();
	const bool probing = !demo || g_probe;
	m.take_sound_thread_us(); m.take_picture_us(); m.take_walk_us();
	for (int i = 0; i < model1::PARTS; i++) m.take_part_us(i);
	for (;;) {
		f++;
		SceCtrlData pad;
		sceCtrlPeekBufferPositive(0, &pad, 1);
		const bool change = (pad.buttons & (SCE_CTRL_SELECT | SCE_CTRL_SQUARE)) == (SCE_CTRL_SELECT | SCE_CTRL_SQUARE);
		if (change && !held) { shape = set_shape(m, (shape + 2) % 3); clear = 3; tell(SHAPE_NAMES[shape]); }
		held = change;
		const bool swap = (pad.buttons & (SCE_CTRL_SELECT | SCE_CTRL_RTRIGGER)) == (SCE_CTRL_SELECT | SCE_CTRL_RTRIGGER);
		if (swap && !held4) {
			if (!g_gpu || simple) tell("La GPU no se puede usar: dibuja la CPU");
			else if (shape != AT_NATIVE) tell("La GPU solo dibuja la imagen nativa (SELECT + cuadrado)");
			else { m.finish_picture(); m.picture_gpu = m.picture_gpu ? nullptr : g_gpu.get(); tell(m.picture_gpu ? "Dibuja la GPU" : "Dibuja la CPU"); }
		}
		held4 = swap;
		const bool detail = has_detail(game) && (pad.buttons & (SCE_CTRL_SELECT | SCE_CTRL_TRIANGLE)) == (SCE_CTRL_SELECT | SCE_CTRL_TRIANGLE);
		if (detail && !held2) { extras = !extras; set_detail(m, game, extras); tell(extras ? "Detalle extra: si (mas lento)" : "Detalle extra: no"); }
		held2 = detail;
		if (script) {
			const auto in = script->frame(f, m);
			for (int c = 0; c < 8; c++) if (in.analog[c] >= 0) m.set_analog_input(c, uint8_t(in.analog[c]));
			for (int p = 0; p < 3; p++) m.m_inputs[p] = uint8_t(~in.pressed[p]);
		} else {
			const bool open = (pad.buttons & (SCE_CTRL_SELECT | SCE_CTRL_CIRCLE)) == (SCE_CTRL_SELECT | SCE_CTRL_CIRCLE);
			if (open && !held3) { if (tests.on) tests.close(); else tests.open(); }
			held3 = open;
			controls(m, game, tests);
		}
		m.picture_keep = demo && f % 500 == 0;
		const bool look = demo && m.picture_gpu && f % 500 == 250;       // the graphics chip's picture, kept to compare (from the bottom, 14 rows less)
		forced = m.picture_keep || look;
		const bool timed = probing && f % 32 == 0;
		m.phases.clear();
		m.phases.lines = m.phases.tgp = timed;
		const uint64_t f0 = now_us();
		m.run_frame();
		const bool draw = skipped == 0;
		// Kept: a second after the settings change, on leaving the test menu, and each minute (the records)
		if (keep && f % 64 == 0) {
			const uint32_t mark = service::settings_mark(m);
			const bool settled = mark == last_mark;
			last_mark = mark;
			if ((settled && mark != kept) || (was_open && !tests.on) || f % 3456 == 0) {
				auto v = service::pack(m);
				kept = mark;
				std::lock_guard<m1_mutex> l(g_keep_mu);
				g_keep.swap(v);
			}
			was_open = tests.on;
		}
		{
			const auto &t = m.phases;
			const double notes = double(t.draw_us) - double(t.picture_wait_us);
			if (timed) { part.v60 += double(t.v60_us) - double(t.tgp_us); part.tgp += t.tgp_us; part.io += t.io_us; part.timed++; }
			else {
				part.frame += double(now_us() - f0); part.draw += notes; part.pic_wait += t.picture_wait_us; part.snd_wait += t.sound_wait_us;
				part.frames++; part.pictures += draw;
			}
			if (draw) noting += (notes - noting) / 8;
		}
		if (f <= 4 || f == 60 || f == 600) step("frame %d done", f);
		if (look) {
			m.finish_picture();
			if (m.picture_in_gpu) {
				g_gpu->wait();
				char n[64];
				snprintf(n, sizeof n, "ux0:data/model1/gpu_%05d.raw", f);
				if (FILE *o = fopen(n, "wb")) { fwrite(g_fb[(g_back + 2) % 3], 4, 960 * 530, o); fclose(o); }
			}
		}
		if (simple && draw) { m.picture_in_rows = false; m.picture_ready(m.frame(), 0); }
		if (shape == AT_NATIVE && !m.fitted()) { shape = set_shape(m, AT_WIDE); clear = 3; }   // (a picture it can't do)
		if (demo) for (int16_t v : m.m_audio_out) { heard = (heard ^ uint16_t(v)) * 1099511628211ull; loud += abs(v) > 200; }
		{
			std::lock_guard<m1_mutex> l(g_snd_mu);
			if (g_snd.size() < 48000 / 4 * 2) g_snd.insert(g_snd.end(), m.m_audio_out.begin(), m.m_audio_out.end());
			else g_snd_lost += m.m_audio_out.size() / 2;
		}
		m.m_audio_out.clear();
		if (demo && f % 500 == 0) {
			m.finish_picture();
			const double s = (now_us() - noted) / 1e6;
			// the picture's mark, the same as tests/game_test.cpp's: to compare with the PC's
			uint64_t h = 14695981039346656037ull;
			for (int i = 0; i < m.frame_w() * m.frame_h(); i++) h = (h ^ m.frame().data()[i]) * 1099511628211ull;
			say("Demo to frame %d: speed %.0f%%, %.1f pictures a second, picture %016llx", f, 500 / s / 57.5 * 100, (all_shown - noted_shown) / s, (unsigned long long)h);
			say("Sound to frame %d: mark %016llx, %llu loud samples, %d holes, %d samples lost, %d-%d waiting", f, (unsigned long long)heard, (unsigned long long)loud,
				g_snd_short.exchange(0), g_snd_lost.exchange(0), g_snd_low.exchange(1 << 30), g_snd_high.exchange(0));
			say_zones(std::max(1, all_shown - noted_shown) * 1000.0);
			m1_zones::clear();
			noted = now_us(); noted_shown = all_shown; clear = 3;
		}
		due += FRAME_US;
		// Until the next frame's time this thread draws too, a part of the picture at a time, if it fits
		for (;;) {
			const uint64_t t0 = now_us();
			const double left = due - double(t0);
			if (left < -5 * FRAME_US) due = double(t0);
			if (left <= 500) break;
			if (simple || !m.picture_busy() || left < part_took * 1.5 + 300) {
				if (m.picture_busy()) { part.tight++; part_took *= 0.98; } else part.ended++;
				// (less each time: one that took long doesn't end this for good)
				 sceKernelDelayThread(SceUInt(left)); break; }
			if (row_pool::get().help_once()) {
				const double t = double(now_us() - t0);
				part_took += (std::min(t, 8000.0) - part_took) / 8;
				part.helped += t; part.parts++;
			} else {                           // (what's being done now can't be shared)
				sceKernelDelayThread(300);
				part.tries++; part.naps += double(now_us() - t0);
			}
		}
		const char *const line = now_us() < told_until ? told : !tests.on ? "" : tests.wait ? "El menu TEST se abre enseguida..."
			: "TEST: abajo mueve, X elige, EXIT guarda. SELECT + circulo: volver a los botones del juego";
		if (strcmp(line, status)) {
			m.finish_picture();
			std::lock_guard<m1_mutex> l(status_mu);
			snprintf(status, sizeof status, "%s", line);
			clear = 3;                    // (the line before may be where there's no picture)
		}
		if (probing && now_us() - part_since >= 10000000) {
			const double s = (now_us() - part_since) / 1e6, n = 1000.0 * std::max(1, part.frames), all = 1000.0 * std::max(1, part.frames + part.timed);
			const double k = 1000.0 * std::max(1, part.timed), pics = std::max(1, part.pictures);
			static const char *const SHAPES[] = { "4:3", "720x384", "960x544" };
			if (FILE *p = fopen("ux0:data/model1/perf.txt", "a")) {
				fprintf(p, "%s %s%s, frame %d: speed %.0f%%, %.1f pictures/s | game's core, ms a frame: %.1f all = board %.1f (V60 %.1f, 3D chip %.1f, I/O %.1f) + noting %.1f (%.1f a picture) + waiting: picture %.1f, sound %.1f; and drawing while idle %.1f | sound's %.1f | drawing %.1f a picture (3D prepared in %.1f)\n",
					game.c_str(), SHAPES[shape], extras ? "+extras" : simple ? " simple" : "", f, (part.frames + part.timed) / s / 57.5 * 100, part.pictures / s,
					part.frame / n, (part.frame - part.draw - part.pic_wait - part.snd_wait) / n, part.v60 / k, part.tgp / k, part.io / k, part.draw / n, part.draw / 1000 / pics,
					part.pic_wait / n, part.snd_wait / n, part.helped / all, m.take_sound_thread_us() / all, m.take_picture_us() / 1000.0 / pics, m.take_walk_us() / 1000.0 / pics);
				fprintf(p, "  drawing while idle: %d parts in %d frames, one lately %.1f ms; %d naps of %.2f ms; no time for more %d times, nothing to draw %d\n",
					part.parts, part.frames + part.timed, part_took / 1000, part.tries, part.naps / 1000 / std::max(1, part.tries), part.tight, part.ended);
				double t[model1::PARTS];
				for (int i = 0; i < model1::PARTS; i++) t[i] = m.take_part_us(i) / 1000.0 / pics;
				fprintf(p, "  a picture, all cores together: sorting %.1f, layers enlarged %.1f, layers put %.1f, polygons %.1f, polygons over the 2D %.1f, to the screen %.1f\n",
					t[model1::PART_SORT], t[model1::PART_LAYERS], t[model1::PART_PUT], t[model1::PART_POLYGONS], t[model1::PART_ABOVE], t[model1::PART_OUT]);
				if (const int n = g_gpu ? g_gpu->done.exchange(0) : 0)
					fprintf(p, "  the graphics chip: %d of the pictures; one done %.1f ms after being asked for, the next waited for it %.1f; %d pieces a picture%s%s\n", n,
						g_gpu->took_us.exchange(0) / 1000.0 / n, m.take_gpu_wait_us() / 1000.0 / n, m.take_gpu_quads() / n, g_gpu->bad.empty() ? "" : "; trouble: ", g_gpu->bad.c_str());
				fprintf(p, "  ahead, while the 3D is prepared: %.1f of the 17 bands begun, %.1f ms of the layers put; a picture takes %.1f ms with none, %.1f with 6, %.1f with 17\n",
					m.take_ahead_bands() / pics, t[model1::PART_AHEAD], m.ahead_took_us(0) / 1000.0, m.ahead_took_us(1) / 1000.0, m.ahead_took_us(2) / 1000.0);
				fprintf(p, "  the 3D's objects, shared out: %.1f ms of work (all cores together; how long they take is in `3D prepared` above)\n", t[model1::PART_OBJECTS]);
				if (!demo) {
					fprintf(p, "  the game's core, a picture:");
					std::sort(m1_zones::list, m1_zones::list + m1_zones::count, [](auto &a, auto &b) { return a.time > b.time; });
					for (int i = 0; i < m1_zones::count && i < 14; i++) fprintf(p, "%s %s %.1f", i ? "," : "", m1_zones::list[i].name, m1_zones::list[i].time / 1000.0 / pics);
					fprintf(p, "\n");
					m1_zones::clear();
				}
				fclose(p);
			}
			part = {};
			part_since = now_us();
		}
	}
}

static int app()
{
	scePowerSetArmClockFrequency(444);
	scePowerSetBusClockFrequency(222);
	scePowerSetGpuClockFrequency(222);
	scePowerSetGpuXbarClockFrequency(166);
	setenv("M1_THREADS", "3", 1);
	setenv("M1_G3_NO_VERIFY", "1", 1);
	setenv("M1_IO_STANDIN", "1", 1);      // the I/O board imitated: the same games, without its processor
	sceIoMkdir("ux0:data/model1", 0777);
	freopen("ux0:data/model1/log.txt", "w", stderr);
	setvbuf(stderr, nullptr, _IOLBF, 1024);
	g_out = fopen("ux0:data/model1/bench.txt", "w");
	if (!screen_init()) return 1;
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
	SceIoStat demo_stat;
	const bool demo = sceIoGetstat("ux0:data/model1/demo.txt", &demo_stat) >= 0;
	g_art = std::make_unique<ui::art>();
	g_loading = !demo;
	g_doing = "Comprobando la consola...";
	if (g_loading) show_loading();
	say("Model 1 on PS Vita: benchmark");
	cores();
	start_gpu();
	if (FILE *p = fopen("ux0:data/model1/perf.txt", "a")) { fputs("---- " __DATE__ " " __TIME__ "\n", p); for (const auto &l : g_lines) fprintf(p, "%s\n", l.c_str()); fclose(p); }

	auto there = [](const std::string &name) { SceIoStat st; return sceIoGetstat((DIR + name).c_str(), &st) >= 0; };
	struct title { const char *id, *name; std::vector<int> starts; };       // starts: the frames to measure
	std::vector<title> games;
	for (const title &t : std::initializer_list<title>{ { "swa", "Star Wars Arcade", { 1100, 3250, 4200 } }, { "vr", "Virtua Racing", { 1100, 3600, 4200 } },
		{ "vf", "Virtua Fighter", { 1100, 3000, 4200 } }, { "wingwar", "Wing War", { 1100, 3250, 4200 } }, { "netmerc", "NetMerc", { 2300, 3000, 3900 } } })
		if (there(std::string(t.id) + ".zip")) games.push_back(t);
	std::string game;
	std::vector<int> starts;
	romset::result set;
	// demo.txt: it plays by itself. In it, the game and "native", "wide", "4:3" or "bench" (measure); empty: the first one
	bool open_tests = false;
	uint8_t dips[3] = { 0xff, 0xff, 0xff };
	const auto read_dips = [&](const std::string &id) {
		const auto v = service::read_file(DIR + id + ".dip");
		for (int i = 0; i < 3; i++) dips[i] = v.size() == 3 ? v[i] : 0xff;
	};
	bool measure = false, no_rec = false, simple = false;      // (held in the menu: L the interpreter, R one core)
	int shape = AT_NATIVE;
	char d_game[16] = "", d_how[16] = "";
	char d_more[16] = "";
	if (FILE *d = demo ? fopen("ux0:data/model1/demo.txt", "r") : nullptr) { if (fscanf(d, "%15s %15s %15s", d_game, d_how, d_more) < 0) {} fclose(d); }
	g_probe = !strcmp(d_more, "probe");
	if (!strcmp(d_how, "wide")) shape = AT_WIDE; else if (!strcmp(d_how, "4:3")) shape = AT_43;
	else if (!strcmp(d_how, "interp")) no_rec = true; else if (!strcmp(d_how, "simple")) simple = true;      // (to look for a fault)
	auto load = [&](const title &t) {
		if (g_loading) { g_doing = std::string("Cargando ") + t.name + "..."; show_loading(); }
		say("Loading %s", t.name);
		std::vector<std::string> zips{ std::string(DIR) + t.id + ".zip" };
		for (const char *io : { "model1io.zip", "model1io2.zip" }) if (there(io)) zips.push_back(std::string(DIR) + io);
		set = romset::load(*romset::find(t.id), zips);
		if (set.ok) { game = t.id; starts = t.starts; }
		else say("%s", set.error.c_str());
	};
	if (demo) {
		for (const title &t : games) if (game.empty() && (!*d_game || !strcmp(d_game, t.id))) load(t);
		measure = !strcmp(d_how, "bench");
	} else if (!games.empty()) {
		std::vector<ui::entry> list{ { "Star Wars Arcade", "Sega · 1993", "swa.zip" }, { "Virtua Racing", "Sega · 1992", "vr.zip" }, { "Virtua Fighter", "Sega · 1993", "vf.zip" },
			{ "Wing War", "Sega · 1994", "wingwar.zip" }, { "NetMerc", "Sega · prototipo", "netmerc.zip" } };
		int at = -1, was = ~0, shown = -2;
		for (int i = 0; i < int(list.size()); i++) {
			auto &e = list[i];
			e.there = there(e.zip);
			if (e.there) e.photo = ui::load("foto_" + e.zip.substr(0, e.zip.size() - 4));
			if (e.there && at < 0) at = i;
		}
		screen_size(true);
		while (game.empty()) {
			if (at != shown) { ui::menu(*g_art, list, at, set.error); show_canvas(); flip(); shown = at; }
			sceDisplayWaitVblankStart();
			SceCtrlData p;
			sceCtrlPeekBufferPositive(0, &p, 1);
			const int down = p.buttons & ~was, n = int(list.size());
			was = p.buttons;
			if (down & SCE_CTRL_DOWN) at = (at + 1) % n;
			if (down & SCE_CTRL_UP) at = (at + n - 1) % n;
			if ((down & SCE_CTRL_SQUARE) && list[at].there) {
				const std::string id = list[at].zip.substr(0, list[at].zip.size() - 4), save = DIR + id + ".sav";
				read_dips(id);
				int row = 0, sure = 0;
				for (bool redo = true;;) {
					std::vector<ui::setting> rows{ { "Abrir el menú TEST del juego", "" } };
					std::vector<const service::dip *> which{ nullptr };
					for (const auto &d : service::DIPS) if (id == d.game) { rows.push_back({ d.name, dips[d.bank] >> d.bit & 1 ? "OFF" : "ON" }); which.push_back(&d); }
					rows.push_back({ sure ? "¿Seguro? X otra vez y se borran" : "Borrar ajustes y récords guardados", there(id + ".sav") || there(id + ".dip") ? "" : "nada" });
					if (redo) { ui::settings(*g_art, list[at], rows, row, id == "vr"); show_canvas(); flip(); redo = false; }
					sceDisplayWaitVblankStart();
					sceCtrlPeekBufferPositive(0, &p, 1);
					const int press = p.buttons & ~was, m = int(rows.size());
					was = p.buttons;
					if (press) redo = true;
					if (press & SCE_CTRL_CIRCLE) break;
					if (press & (SCE_CTRL_DOWN | SCE_CTRL_UP)) { row = (row + (press & SCE_CTRL_DOWN ? 1 : m - 1)) % m; sure = 0; }
					if (!(press & SCE_CTRL_CROSS)) continue;
					if (row == 0) { open_tests = true; break; }
					if (row == m - 1) {
						if (rows[row].state == "nada") continue;
						if (!sure) { sure = 1; continue; }
						for (const std::string &name : { save, save + ".new", DIR + id + ".dip", DIR + id + ".dip.new" }) remove(name.c_str());
						read_dips(id);
						sure = 0;
						continue;
					}
					dips[which[row]->bank] ^= 1 << which[row]->bit;
					service::write_file(DIR + id + ".dip", { dips, dips + 3 });
				}
				shown = -2;
				if (open_tests) { for (const title &t : games) if (t.id == id) load(t); if (game.empty()) open_tests = false; }
				continue;
			}
			no_rec = p.buttons & SCE_CTRL_LTRIGGER; simple = p.buttons & SCE_CTRL_RTRIGGER;
			if (list[at].there && (down & SCE_CTRL_CROSS)) {
				for (const title &t : games) if (t.id + std::string(".zip") == list[at].zip) load(t);
				shown = -2;                        // (still here: it couldn't be loaded, and why)
			}
		}
		if (measure) g_loading = false;
	}
	if (game.empty()) {
		g_loading = false;
		const std::string bad = port_tests();
		say("Self-test (sound thread, coroutines, whole board): %s", bad.empty() ? "passed" : bad.c_str());
		{
			model1 m(port_test_board());
			m.enable_sound();
			m.phases.now = now_us;
			m.reset();
			say("An empty board (no game: the V60 in a loop, no polygons):");
			benchmark(m, "swa", { 60 }, false);
		}
		say("No game: put swa.zip, vr.zip, vf.zip, wingwar.zip or netmerc.zip, and model1io.zip, in ux0:data/model1/");
		for (;;) sceKernelDelayThread(1000000);
	}
	auto m = std::make_unique<model1>(std::move(set.regions));
	m->enable_sound();
	m->phases.now = now_us;
	m->reset();
	set_detail(*m, game, false);
	{ const auto u = mallinfo(); step("memory: %u KB used, %u KB free of %u; the game's stack %p + %u KB", unsigned(u.uordblks / 1024), unsigned(u.fordblks / 1024), unsigned(u.arena / 1024), m1_game_stack, unsigned(m1_game_stack_size / 1024)); }
	const bool recompiled = !no_rec && rec::find_game(game);
	if (recompiled) {
		rec::attach(m->cpu(), game);
		m->run_cpu = [](int n) {
			static int times = 0;
			const bool told = times < 3;
			if (told) step("V60: in, slice %d", ++times);
			rec::run(n);
			if (told) step("V60: out");
		};
	}
	say("V60: %s", recompiled ? "recompiled C++" : "interpreter (slower: no recompiled code in this build)");
	if (measure) {
		benchmark(*m, game, starts, true);
		say("Done: ux0:data/model1/bench.txt");
		show_report("START: play");
		for (;;) {
			SceCtrlData p;
			sceCtrlPeekBufferPositive(0, &p, 1);
			if (p.buttons & SCE_CTRL_START) break;
			sceKernelDelayThread(20000);
		}
	}
	g_art.reset(); ui::canvas = {};
	const bool keep = !demo && !measure;      // (what's measured or compared always starts the same)
	service::menu tests;
	if (keep) {
		if (service::load(*m, DIR + game + ".sav")) step("its settings and records read");
		read_dips(game);
		std::copy(dips, dips + 3, m->m_dips);
		if (open_tests) tests.open(service::ready_at(game));
	}
	play(*m, game, demo, shape, simple, keep, tests);
	return 0;
}

// The program on a thread of its own, on core 0, with room for the renderer's and the script's stacks
// and, under them, the recompiled game's (the thread's stack grows down)
static constexpr size_t OWN_STACK = 4 << 20, GAME_STACK = 16 << 20;
static int app_thread(SceSize, void *)
{
	SceKernelThreadInfo i = {};
	i.size = sizeof i;
	if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &i) >= 0 && i.stack && size_t(i.stackSize) >= OWN_STACK + GAME_STACK) {
		m1_game_stack = static_cast<uint8_t *>(i.stack) + 4096;
		m1_game_stack_size = GAME_STACK - 4096;
	}
	std::set_terminate(on_terminate);
	return app();
}
int main()
{
	SceUID t = sceKernelCreateThread("model1", app_thread, 0x10000100, OWN_STACK + GAME_STACK, 0, CORE[0], nullptr);
	if (t < 0) t = sceKernelCreateThread("model1", app_thread, 0x10000100, OWN_STACK, 0, CORE[0], nullptr);
	if (t < 0 || sceKernelStartThread(t, 0, nullptr) < 0) return 1;
	sceKernelWaitThreadEnd(t, nullptr, nullptr);
	sceKernelExitProcess(0);
	return 0;
}
