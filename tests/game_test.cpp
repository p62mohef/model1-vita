// A real game on the PC, with its scripted play: game_test <game> <roms dir> <mode> <frames> <out dir> [every]
// mode: interp, rec (recompiled V60), recsnd (and the sound on its thread), phases (rec, timed by part, one thread),
// pic / picint (rec / interp, with the sound and the picture on threads of their own). A line a frame: polygons, a
// hash of the picture and one of the RAM the CPU works in; a PNG every `every` frames; the times.
#include "../src/machine/model1.h"
#include "../src/machine/model1_romset.h"
#include "../src/games/script.h"
#include "../src/rt/rec_rt.h"
#include "../src/host/png.h"
#include "../src/machine/zones.h"
#include "../vita/detail.h"
#include "gpu_soft.h"
#include <chrono>
extern uint64_t m1_tgp_interpreted;
int main(int argc, char **argv)
{
	if (argc < 6) return 2;
	const std::string game = argv[1], roms = argv[2], mode = argv[3], out = argv[5];
	const int frames = atoi(argv[4]), every = argc > 6 ? atoi(argv[6]) : 0;
	std::vector<std::string> zips{ roms + "/" + game + ".zip" };
	for (const char *io : { "/model1io.zip", "/model1io2.zip" }) if (FILE *f = fopen((roms + io).c_str(), "rb")) { fclose(f); zips.push_back(roms + io); }
	auto set = romset::load(*romset::find(game), zips);
	if (!set.ok) { fprintf(stderr, "%s\n", set.error.c_str()); return 1; }
	model1 m(std::move(set.regions));
	m.enable_sound();
	m.reset();
	if (getenv("DETAIL")) set_detail(m, game, atoi(getenv("DETAIL")));      // 0: the arcade's, 1: the repo's extras (as without it)
	if (getenv("ASPECT")) m.set_aspect(strtof(getenv("ASPECT"), nullptr));   // the picture's shape (1.7778: 16:9)
	if (mode != "interp" && mode != "picint") { rec::attach(m.cpu(), game); m.run_cpu = [](int n) { rec::run(n); }; }
	const bool pic = mode == "pic" || mode == "picint";
	if (mode == "recsnd" || pic) m.set_sound_thread(true);
	auto mark = [](const bitmap_rgb32 &b) {
		uint64_t h = 14695981039346656037ull;
		for (int i = 0; i < b.width() * b.height(); i++) h = (h ^ b.data()[i]) * 1099511628211ull;
		return h;
	};
	std::vector<uint64_t> marks(frames + 1);
	std::vector<int> pic_quads(frames + 1, -1);       // (a picture's polygons, known when it's done)
	if (pic) {
		m.set_picture_thread(true);
		m.picture_keep = !(getenv("GPU") && atoi(getenv("GPU")) == 1) && !getenv("ROWS");
		if (getenv("FIT") && !m.set_fit(960, 544)) return 1;       // the Vita's own resolution
		static std::vector<uint32_t> rows;                          // ROWS=1: the picture taken in bands, as the Vita's app
		if (getenv("ROWS")) m.picture_rows = [&](const uint32_t *px, int y0, int y1) { std::copy_n(px, size_t(y1 - y0) * m.frame_w(), &rows[size_t(y0) * m.frame_w()]); };
		if (getenv("ROWS")) m.picture_begin = [&] { rows.assign(size_t(m.frame_w()) * m.frame_h(), 0x55); };
		// GPU=1: as the graphics chip would, in code; GPU=2: as the processor does, both kept (every `every` frames, raw) to compare
		static gpu_soft chip;
		if (getenv("GPU") && atoi(getenv("GPU")) == 1) m.picture_gpu = &chip;
		m.picture_ready = [&](const bitmap_rgb32 &b, int f) {
			pic_quads[f] = m.frame_quads();
			if (getenv("GPU") && every && f % every == 0) {
				char n[40];
				snprintf(n, sizeof n, "/%05d.raw", f);
				if (atoi(getenv("GPU")) == 1 && !m.picture_in_gpu) fprintf(stderr, "frame %d: not by the chip\n", f);
				FILE *o = fopen((out + n).c_str(), "wb");
				fwrite(m.picture_in_gpu ? chip.px.data() : b.data(), 4, size_t(b.width()) * b.height(), o);
				fclose(o);
			}
			if (m.picture_in_gpu) { marks[f] = 1; return; }
			if (m.picture_in_rows) { uint64_t h = 14695981039346656037ull; for (uint32_t v : rows) h = (h ^ v) * 1099511628211ull; marks[f] = h; return; }
			marks[f] = mark(b);
			if (every && f % every == 0) { char n[32]; snprintf(n, sizeof n, "/%s_%05d.png", mode.c_str(), f); write_png((out + n).c_str(), b.data(), b.width(), b.height()); }
		};
	}
	// DROP=n: a picture in every n frames only, as when the console is short of time
	if (const int n = getenv("DROP") ? atoi(getenv("DROP")) : 0) m.want_picture = [&m, n](bool) { return (m.picture_tag / 7 + m.picture_tag) % n == 0; };
	struct line { int quads; uint32_t regs; uint64_t audio; };
	std::vector<line> lines;
	const bool phases = mode == "phases";
	if (phases) {
		m.phases.now = [] { return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); };
		m.phases.lines = m.phases.tgp = true;
		row_pool::get().set_limit(1);
		m1_zones::start(m.phases.now);
	}
	const char *const zones = getenv("ZONES");       // ZONES=a-b: where a picture's time goes between those frames, in any mode
	const int z0 = zones ? atoi(zones) : -1, z1 = zones ? atoi(strchr(zones, '-') + 1) : -1;
	const auto ns = [] { return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); };
	auto play = game::make_auto_play(romset::find(game)->title, "", 12345, true);
	struct flight final : game::auto_play       // COINS=1: Wing War played (its own script only looks on)
	{
		game::script_inputs frame(int f) override
		{
			game::script_inputs in;
			in.analog[0] = uint8_t(0x80 + 50 * ((f / 170) % 3 - 1)); in.analog[1] = uint8_t(0x80 + 30 * ((f / 110) % 3 - 1)); in.analog[2] = f % 600 < 400 ? 0xff : 0x60;
			if (f > 700 && f < 1000 && f % 40 < 8) in.pressed[0] |= 0x01;
			if (f > 1000 && f % 60 < 8) in.pressed[0] |= 0x10;
			if (f > 1200 && f % 30 < 15) in.pressed[1] |= 0x10;
			if (f > 1200 && f % 200 < 8) in.pressed[1] |= 0x20;
			return in;
		}
	};
	if (getenv("COINS")) play = std::make_unique<flight>();
	FILE *log = fopen((out + "/" + mode + ".txt").c_str(), "w");
	uint64_t audio = 14695981039346656037ull, loud = 0;
	double total = 0;
	std::string bad;
	for (int f = 1; f <= frames; f++) {
		static const int shift = getenv("SHIFT") ? atoi(getenv("SHIFT")) : 0;      // SHIFT=n: the play's inputs, n frames sooner
		const auto in = play->frame(f + shift, m);
		for (int c = 0; c < 8; c++) if (in.analog[c] >= 0) m.set_analog_input(c, uint8_t(in.analog[c]));
		for (int p = 0; p < 3; p++) m.m_inputs[p] = uint8_t(~in.pressed[p]);
		const auto t0 = std::chrono::steady_clock::now();
		m.picture_tag = f;
		if (f == z0) { m.phases.now = ns; m.finish_picture(); m1_zones::clear(); m1_zones::start(ns); m.phases.clear(); m.take_picture_thread_us(); m.take_walk_us(); m.take_ahead_bands(); for (int i = 0; i < model1::PARTS; i++) m.take_part_us(i); }
		if (f == z1) {
			m.finish_picture(); m1_zones::stop();
			printf("%s: picture %.3f ms, beside %.3f\n", game.c_str(), m.phases.draw_us / 1e6 / (z1 - z0), m.take_picture_thread_us() / 1e6 / (z1 - z0));
			static const char *const PARTS[] = { "sorting", "layers enlarged", "layers put", "polygons", "above the 2D", "out", "ahead", "objects" };
			for (int i = 0; i < model1::PARTS; i++) printf("  %s %.3f", PARTS[i], m.take_part_us(i) / 1e6 / (z1 - z0));
			printf("  walk %.3f, bands ahead %.1f\n", m.take_walk_us() / 1e6 / (z1 - z0), m.take_ahead_bands() / double(z1 - z0));
			for (int i = 0; i < m1_zones::count; i++) if (m1_zones::list[i].time > 5000ull * (z1 - z0)) printf("    %-28s %.3f\n", m1_zones::list[i].name, m1_zones::list[i].time / 1e6 / (z1 - z0));
		}
		if (getenv("BENCH")) {           // as vita/main.cpp's benchmark, its changes of shape and of threads: BENCH=1100,3600
			static std::vector<int> starts = [] { std::vector<int> v; for (const char *p = getenv("BENCH"); p; p = strchr(p, ',') ? strchr(p, ',') + 1 : nullptr) v.push_back(atoi(p)); return v; }();
			int in = -1;
			for (int s0 : starts) if (f > s0 && f <= s0 + 308) in = f - s0 - 1;
			m.set_drawing(in >= 0);
			if (in < 0) { m.set_picture_thread(false); m.set_sound_thread(true); }
			else if (in % 22 == 0) {
				const int c = in / 22 % 7;
				m.set_picture_thread(c == 3 || c == 5 || c == 6);
				m.set_fit(0, 0); m.set_aspect(c == 4 || c == 5 ? 720 / 384.0f : 0);
				if (c == 6) m.set_fit(960, 544);
				m.set_sound_thread(c >= 2);
			}
		}
		if (getenv("SKIP")) { static const int from = atoi(getenv("SKIP")), to = atoi(strchr(getenv("SKIP"), '-') + 1); m.set_drawing(f < from || f >= to); }   // SKIP=a-b: frames not drawn
		m.run_frame();
		for (int k = 0; k < 50 && m.picture_busy(); k++)          // (as the Vita's: this thread draws while it waits)
			if (!row_pool::get().help_once()) std::this_thread::sleep_for(std::chrono::microseconds(20));
		total += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		if (!pic) marks[f] = mark(m.frame());
		for (int16_t v : m.m_audio_out) { audio = (audio ^ uint16_t(v)) * 1099511628211ull; loud += abs(v) > 200; }
		m.m_audio_out.clear();
		uint32_t regs = 0;
		for (int r = 0; r < 32; r++) regs = regs * 31 + m.cpu().reg(r);
		lines.push_back({ m.frame_quads(), regs, audio });
		if (!pic && every && f % every == 0) { char n[32]; snprintf(n, sizeof n, "/%s_%05d.png", mode.c_str(), f); write_png((out + n).c_str(), m.frame().data(), m.frame_w(), m.frame_h()); }
		if (bad.empty()) bad = play->check(f, m);
		if (phases && f % 1000 == 0) {
			const auto &t = m.phases;
			printf("%5d: V60 %.2f  TGP %.2f (%d calls)  I/O %.2f  sound %.2f  picture %.2f ms\n", f, (t.v60_us - t.tgp_us) / 1e9, t.tgp_us / 1e9,
				int(t.tgp_calls / 1000), t.io_us / 1e9, t.sound_us / 1e9, t.draw_us / 1e9);
			for (int i = 0; i < m1_zones::count; i++) if (m1_zones::list[i].time > 20000000) printf("       %-28s %.3f\n", m1_zones::list[i].name, m1_zones::list[i].time / 1e9);
			m1_zones::clear();
			m.phases.clear();
		}
	}
	if (bad.empty()) bad = play->finish();
	m.finish_picture();
	if (pic) for (int f = 1; f <= frames; f++) lines[f - 1].quads = pic_quads[f] >= 0 ? pic_quads[f] : f > 1 ? lines[f - 2].quads : 0;
	for (int f = 1; f <= frames; f++)
		fprintf(log, "%d %d %016llx %08x %016llx\n", f, lines[f - 1].quads, (unsigned long long)marks[f], lines[f - 1].regs, (unsigned long long)lines[f - 1].audio);
	fclose(log);
	fprintf(stderr, "%s: %d frames, %.3f ms each, %zu fallbacks (first %06x), loud samples %llu, TGP interpreted %llu, picture %dx%d, script: %s\n", mode.c_str(), frames, total / frames,
		mode == "interp" ? size_t(0) : rec::fallback_count(), rec::first_fallback_address(), (unsigned long long)loud, (unsigned long long)m1_tgp_interpreted, m.frame_w(), m.frame_h(), bad.empty() ? "ok" : bad.c_str());
}
