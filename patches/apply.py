#!/usr/bin/env python3
"""Applies the Vita port's changes to a clean checkout of model1-recomps. Every edit must match exactly once."""
import pathlib, sys
root = pathlib.Path(sys.argv[1])
def edit(path, *pairs):
    p = root / path
    s = p.read_text(encoding='utf-8')
    for old, new in pairs:
        n = s.count(old)
        if n != 1: sys.exit(f'{path}: {n} matches for {old[:70]!r}')
        s = s.replace(old, new)
    p.write_text(s, encoding='utf-8', newline='\n')

edit('src/machine/mame_lite.h', (
 '#elif defined(__ANDROID__)\n\t\tvoid *p = nullptr;',
 '#elif defined(__vita__)\n\t\tvoid *p = memalign(PAGE, std::max<size_t>(bytes(n), PAGE));\n#elif defined(__ANDROID__)\n\t\tvoid *p = nullptr;'),
 ('#include <new>\n', '#include <new>\n#ifdef __vita__\n#include <malloc.h>\n#undef quad   // newlib: #define quad quad_t\n#endif\n'))
edit('src/rt/rec_rt.cpp', ('active->game_stack.assign(256 << 20, 0);',
 '#ifdef __vita__\n\tconstexpr size_t GAME_STACK = 16 << 20;\n#else\n\tconstexpr size_t GAME_STACK = 256 << 20;\n#endif\n\tactive->game_stack.assign(GAME_STACK, 0);'))
edit('src/rt/coro.cpp', ('#else\n#error "coroutines: arm64 and x86-64 only"', '''#elif defined(__arm__)
extern "C" void coro_start();

void coro_init(coro_ctx *ctx, void *stack, size_t size, void (*fn)(void *), void *arg)
{
	// frame, low to high (coro_arm32.S): FPSCR, pad, d8-d15 (64), pad, r4-r11, pc: 112 bytes
	uintptr_t top = (reinterpret_cast<uintptr_t>(stack) + size) & ~uintptr_t(15);
	uint32_t *frame = reinterpret_cast<uint32_t *>(top - 112);
	memset(frame, 0, 112);
	uint32_t fpscr;
	__asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
	frame[0] = fpscr;
	frame[19] = reinterpret_cast<uint32_t>(fn);    // r4
	frame[20] = reinterpret_cast<uint32_t>(arg);   // r5
	frame[27] = reinterpret_cast<uint32_t>(&coro_start);
	ctx->sp = frame;
}
#else
#error "coroutines: arm64, arm32 and x86-64 only"'''))
edit('src/machine/parallel.h',
 ('class row_pool\n{\npublic:\n', '''// A worker thread has started (the Vita puts each on a core): nothing elsewhere.
enum { M1_WORKER_ROWS, M1_WORKER_AUDIO, M1_WORKER_PICTURE };
#ifdef __vita__
extern "C" void m1_worker_started(int kind, int index);
#else
inline void m1_worker_started(int, int) {}
#endif

class row_pool
{
public:
	// at most this many threads in all from now on (1: everything on the caller)
	void set_limit(int n) { m_limit = n; }
'''),
 ('if (n < (few ? 2 : 2 * t) || t == 1 || t_in_pool)', 'if (n < (few ? 2 : 2 * t) || t == 1 || m_limit == 1 || t_in_pool)'),
 ('\tunsigned m_gen = 0;\n', '\tunsigned m_gen = 0;\n\tint m_limit = 0;\n'),
 ('m_workers.emplace_back([this] {\n', 'm_workers.emplace_back([this, i] {\n\t\t\t\tm1_worker_started(M1_WORKER_ROWS, i);\n'))
p = root / 'src/machine/parallel.h'
s = p.read_text(encoding='utf-8')
s = s.replace('std::mutex', 'm1_mutex').replace('std::condition_variable', 'm1_condvar')
s = s.replace('#include <condition_variable>\n', '#include "sync.h"\n').replace('#include <mutex>\n', '')
p.write_text(s, encoding='utf-8', newline='\n')
edit('src/machine/model1.h',
 ('#include "m1audio.h"\n', '#include "m1audio.h"\n#include "audio_async.h"\n#include <climits>\n#include <utility>\n'),
 ('\tstd::vector<int16_t> m_audio_out;\n', '''	std::vector<int16_t> m_audio_out;

	// Where the time goes (the Vita benchmark): microseconds since the last clear. The clock is read
	// a few times a scanline with `lines` on, and around every TGP sync with `tgp` on.
	struct phase_times
	{
		uint64_t (*now)() = nullptr;
		bool lines = false, tgp = false;
		uint64_t v60_us = 0, tgp_us = 0, io_us = 0, sound_us = 0, draw_us = 0, tgp_calls = 0;
		void clear() { v60_us = tgp_us = io_us = sound_us = draw_us = tgp_calls = 0; }
	} phases;
	// The sound board on a thread of its own (audio_async.h). Between frames only.
	void set_sound_thread(bool on);
	uint64_t take_sound_thread_us() { return m_audio_async ? m_audio_async->take_busy_us() : 0; }
'''),
 ('\tint m_gpu3d_verify = 0;\n', '\tint m_gpu3d_verify = 0;\n\tstd::unique_ptr<audio_async> m_audio_async;\n\tbool m_sound_thread = false;\n'))
edit('src/machine/model1.cpp',
 ('\tm_uart_shift_left = m_uart_rx_left = 0;\n\tif (m_audio) m_audio->reset();\n\tif (m_ioboard) {',
  '\tm_uart_shift_left = m_uart_rx_left = 0;\n\tif (m_audio_async) m_audio_async->clear();\n\tif (m_audio) m_audio->reset();\n\tif (m_ioboard) {'),
 ('\tif (run_cpu)\n\t\trun_cpu(cpu_cycles);\n', '\tconst bool timed = phases.lines;\n\tconst uint64_t p0 = timed ? phases.now() : 0;\n\tif (run_cpu)\n\t\trun_cpu(cpu_cycles);\n'),
 ('\ttimer_tick(CYCLES_PER_LINE);\n\tio_board_tick', '\tconst uint64_t p1 = timed ? phases.now() : 0;\n\ttimer_tick(CYCLES_PER_LINE);\n\tio_board_tick'),
 ('\tif (m_audio)\n\t\tm_audio->run(', '\tconst uint64_t p2 = timed ? phases.now() : 0;\n\tif (m_sound_thread)\n\t\tm_audio_async->line();\n\telse if (m_audio)\n\t\tm_audio->run('),
 ('\tif (on_line) on_line(line);\n', '\tif (timed) {\n\t\tphases.v60_us += p1 - p0;\n\t\tphases.io_us += p2 - p1;\n\t\tphases.sound_us += phases.now() - p2;\n\t}\n\tif (on_line) on_line(line);\n'),
 ('\tm_scanline = 0;\n\tif (m_gameplay.frame_end)', '\tm_scanline = 0;\n\tif (m_sound_thread) m_audio_async->end_frame(m_audio_out);\n\tif (m_gameplay.frame_end)'),
 ('\t\tif (m_draw && !m_smooth) capture_arcade_frame();\n', '\t\tconst uint64_t d0 = phases.now ? phases.now() : 0;\n\t\tif (m_draw && !m_smooth) capture_arcade_frame();\n\t\tif (phases.now) phases.draw_us += phases.now() - d0;\n'),
 ('\t\tif (m_audio) m_audio->rx_byte(uint8_t(m_uart_shift));\n', '\t\tif (m_sound_thread) m_audio_async->rx(uint8_t(m_uart_shift));\n\t\telse if (m_audio) m_audio->rx_byte(uint8_t(m_uart_shift));\n'),
 ('\t\t\tm_audio && m_audio->tx_pending() ?', '\t\t\tm_audio_async && m_audio_async->has_reply() ? std::optional<uint8_t>(m_audio_async->reply()) :\n\t\t\tm_audio && !m_sound_thread && m_audio->tx_pending() ?'),
 ('void model1::enable_sound()\n{\n', '''void model1::set_sound_thread(bool on)
{
	if (!m_audio || on == m_sound_thread) return;
	if (on && !m_audio_async) m_audio_async = std::make_unique<audio_async>(*m_audio, CYCLES_PER_LINE * 1e6 / CPU_CLOCK);
	if (!on) m_audio_async->collect(m_audio_out);
	m_sound_thread = on;
}

void model1::enable_sound()
{
	m_sound_thread = false;
	m_audio_async.reset();
'''))
edit('src/machine/model1_video.cpp', ('constexpr int GEOMETRY_QUADS = 1000000;',
 '#ifdef __vita__\nconstexpr int GEOMETRY_QUADS = 65536;   // (a million take 160 MB; a scene has about 7,000)\n#else\nconstexpr int GEOMETRY_QUADS = 1000000;\n#endif'))
edit('src/machine/android_frame_trace.h', ('class android_frame_trace\n{', '''#ifdef M1_ZONES
#include "zones.h"
class android_frame_trace
{
public:
	explicit android_frame_trace(const char *name) : m_on(name && m1_zones::enter(name)) {}
	~android_frame_trace() { if (m_on) m1_zones::leave(); }
	android_frame_trace(const android_frame_trace &) = delete;
	android_frame_trace &operator=(const android_frame_trace &) = delete;
private:
	bool m_on;
};
#else
class android_frame_trace
{'''), ('	bool active;\n#endif\n};', '	bool active;\n#endif\n};\n#endif'))
edit('src/machine/model1.cpp', ('void model1::draw_tiles(bitmap_rgb32 &bitmap, const rectangle &cliprect, int layer, int flags)\n{\n', '''void model1::draw_tiles(bitmap_rgb32 &bitmap, const rectangle &cliprect, int layer, int flags)
{
	static const char *const zone[8] = { "2D layer 0", "2D layer 1", "2D layer 2", "2D layer 3", "2D layer 4", "2D layer 5", "2D layer 6", "2D layer 7" };
	android_frame_trace trace(zone[layer & 7]);
'''))
edit('src/machine/model1_video.cpp', ('void model1::draw_quads(bitmap_rgb32 &bitmap, const rectangle &cliprect)\n{\n', '''void model1::draw_quads(bitmap_rgb32 &bitmap, const rectangle &cliprect)
{
	android_frame_trace trace("M1 3D fill");
'''))
# The split layers (SWA's backdrop) looked at a thread_local for every pixel: a function call each on Vita.
edit('src/machine/s24tile.h', ('''		for (int y = std::max(c.min_y, 0); y <= std::min({c.max_y, 383, bm.height() - 1}); y++)
			for (int x = x0; x <= x1; x++) {
				size_t i = size_t((y + scrolly) & 511) * 512 + ((x + scrollx) & 511);
				if (flags[l][i] == want || (fl & DRAW_OPAQUE)) {
					bm.pix(y, x + m_ox) = m_pens[pix[l][i] & 0x1fff];
					if (m_coord) m_coord[size_t(y) * bm.width() + x + m_ox] = uint32_t(l) << 18 | uint32_t(i);
				}
			}
''', '''		uint32_t *const coord = m_coord;
		const uint32_t *const pens = m_pens;
		const bool opaque = fl & DRAW_OPAQUE;
		for (int y = std::max(c.min_y, 0); y <= std::min({c.max_y, 383, bm.height() - 1}); y++) {
			const size_t row = size_t((y + scrolly) & 511) * 512;
			for (int x = x0; x <= x1;) {
				// up to where the 512-pixel map wraps
				const int from = (x + scrollx) & 511, n = std::min(x1 - x + 1, 512 - from);
				const uint16_t *const src = &pix[l][row + from];
				const uint8_t *const srct = &flags[l][row + from];
				uint32_t *const dst = &bm.pix(y, x + m_ox);
				if (opaque) for (int k = 0; k < n; k++) dst[k] = pens[src[k] & 0x1fff];
				else for (int k = 0; k < n; k++) if (srct[k] == want) dst[k] = pens[src[k] & 0x1fff];
				if (coord) {
					uint32_t *const out = coord + size_t(y) * bm.width() + x + m_ox;
					for (int k = 0; k < n; k++) if (opaque || srct[k] == want) out[k] = uint32_t(l) << 18 | uint32_t(row + from + k);
				}
				x += n;
			}
		}
'''))
# The polygon fill: no thread_local looked at for every row (a function call on Vita, where the ray tracing
# is never on and only the main thread records), and the rows shared among the cores at 1x too.
src = root / 'src/machine/model1_video.cpp'
text = src.read_text()
for name in ('const model1_raytrace::bvh *t_rt_scene', 'const model1_raytrace::receiver *t_rt_receiver', 'const std::vector<model1_raytrace::local_light> *t_rt_local_lights',
             'model1_raytrace::half_light_cache *t_rt_light_cache', 'uint32_t t_rt_flags', 'model1_raytrace::half_reflection_cache *t_rt_reflection_cache',
             'model1_raytrace::half_shadow_cache *t_rt_shadow_cache', 'std::vector<gpu3d_span> *t_sink', 'uint32_t t_sink_poly'):
    assert text.count('static thread_local ' + name) == 1, name
    text = text.replace('static thread_local ' + name, 'static M1_FILL_LOCAL ' + name)
src.write_text(text, newline='\n')
edit('src/machine/model1_video.cpp', ('static M1_FILL_LOCAL const model1_raytrace::bvh *t_rt_scene', '''#ifdef __vita__
#define M1_FILL_LOCAL
#else
#define M1_FILL_LOCAL thread_local
#endif
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
static M1_FILL_LOCAL const model1_raytrace::bvh *t_rt_scene'''),
('''	while(x1 <= x2)
	{
		base[x1] = color;
		x1++;
	}
''', '''#ifdef __ARM_NEON
	const uint32x4_t four = vdupq_n_u32(uint32_t(color));
	for (; x1 + 3 <= x2; x1 += 4) vst1q_u32(base + x1, four);
#endif
	while(x1 <= x2)
	{
		base[x1] = color;
		x1++;
	}
'''),
('	if ((s_hd_raster || scene) && !picking', '	const bool shared_1x = !s_hd_raster && !scene && count >= 48;\n	if ((s_hd_raster || scene || shared_1x) && !picking'),
('''			for (int i = 0; i < count; i++) {
				s_cur_quad = i;
				s_cur_mshadow = depth && model_shadow(*m_quadind[i]);
				draw_quad(&v, *m_quadind[i]);
			}
''', '''			if (shared_1x) for (int i = 0; i < count; i++) {
				// (the owners and shadows' marks are for higher scales); past the band: nothing to work out
				const quad_t &q = *m_quadind[i];
				const int a = q.p[0]->s.y, b = q.p[1]->s.y, c = q.p[2]->s.y, d = q.p[3]->s.y;
				if ((a < v.y1 - 1 && b < v.y1 - 1 && c < v.y1 - 1 && d < v.y1 - 1) ||
					(a > v.y2 + 1 && b > v.y2 + 1 && c > v.y2 + 1 && d > v.y2 + 1)) continue;
				draw_quad(&v, q);
			}
			else for (int i = 0; i < count; i++) {
				s_cur_quad = i;
				s_cur_mshadow = depth && model_shadow(*m_quadind[i]);
				draw_quad(&v, *m_quadind[i]);
			}
'''))
# ...where a band's edge isn't the picture's: the polygon is worked out as for the whole picture
edit('src/machine/model1.h', ('		void set_viewport(float xcenter, float ycenter, float xl, float xr, float yb, float yt);\n',
 '		void set_viewport(float xcenter, float ycenter, float xl, float xr, float yb, float yt);\n		bool band = false;            // y1-y2 is a band of the picture\'s rows, full_y1-full_y2\n		int full_y1 = 0, full_y2 = 0;\n'))
edit('src/machine/model1_video.cpp',
 ('	if (y1 < view->y1)\n	{\n		int delta = view->y1 - y1;\n		x1 += delta * sl1;\n		x2 += delta * sl2;\n		y1 = view->y1;\n	}\n',
  '	const int top = view->band ? view->full_y1 : view->y1;\n	if (y1 < top)\n	{\n		int delta = top - y1;\n		x1 += delta * sl1;\n		x2 += delta * sl2;\n		y1 = top;\n	}\n'),
 ('		nx1 = nx2;\n		nx2 = tp;\n	}\n', '		nx1 = nx2;\n		nx2 = tp;\n	}\n	if (y1 < view->y1)   // (a band: the sides told apart above, where the picture starts)\n	{\n		int delta = view->y1 - y1;\n		x1 += delta * sl1;\n		x2 += delta * sl2;\n		y1 = view->y1;\n	}\n'),
 ('	if(limy <= view->y1)\n	{\n		return;\n	}\n\n	if(limy > view->y2)\n	{\n		limy = view->y2;\n	}\n',
  '	if(limy <= (view->band ? view->full_y1 : view->y1) || limy < view->y1)\n	{\n		return;\n	}\n\n	if(limy > (view->band ? view->full_y2 : view->y2))\n	{\n		limy = view->band ? view->full_y2 : view->y2;\n	}\n'),
 ('			t_banded = true; t_full_clip = full;', '			v.band = true; v.full_y1 = full.min_y; v.full_y2 = full.max_y;\n			t_banded = true; t_full_clip = full;'))
# At 1x a layer's row goes on in one go (nearly always whole colours or KEY, which leaves what's below)
edit('src/machine/model1.cpp', ('		const int xa = rx0 ? rx0[y] : 0, xb = rx0 ? rx1[y] : tmp->width();\n		for (int x = xa; x < xb; x++) {\n',
'''		const int xa = rx0 ? rx0[y] : 0, xb = rx0 ? rx1[y] : tmp->width();
		if (s == 1) put_row(&bitmap.pix(y), src, xa, xb);
		else for (int x = xa; x < xb; x++) {
'''),
('void model1::draw_tiles(bitmap_rgb32 &bitmap, const rectangle &cliprect, int layer, int flags)\n{\n', '''#include "put_row.h"
void model1::draw_tiles(bitmap_rgb32 &bitmap, const rectangle &cliprect, int layer, int flags)
{
'''))
# Widescreen's layers: whole runs at a time (no thread_local a pixel), and the backdrop made again only when changed
edit('src/machine/s24tile.h', ('''			for (int x = -ext; x < 496 + ext; x++, dst++) {
				int mx = std::clamp(x, 0, 495);
				uint16_t m = mask[y * 4 + (mx >> 7)];
				if (win) m = ~m;
				if (m & (0x8000 >> ((mx & 127) >> 3))) continue;
				int i = (h + x) & 511;
				if (srct[i] == tpri || (flags_in & DRAW_OPAQUE)) {
					*dst = m_pens[src[i] & 0x1fff];
					if (m_coord) m_coord[size_t(y) * bitmap.width() + m_ox + x] =
						uint32_t(l) << 18 | uint32_t(sy * 512 + i);
				}
''', '''			for (int x = -ext; x < 496 + ext;) {
				// up to where the window's mask can change or the 512-pixel map wraps
				const int mx = std::clamp(x, 0, 495), i = (h + x) & 511;
				uint16_t m = mask[y * 4 + (mx >> 7)];
				if (win) m = ~m;
				int end = x < 0 ? 0 : x >= 495 ? 496 + ext : std::min(495, m ? (x | 7) + 1 : (x | 127) + 1);
				const int n = std::min(end - x, 512 - i);
				if (!(m & (0x8000 >> ((mx & 127) >> 3)))) {
					const uint16_t *const from = src + i;
					const uint8_t *const fromt = srct + i;
					if (opaque) for (int k = 0; k < n; k++) dst[k] = pens[from[k] & 0x1fff];
					else for (int k = 0; k < n; k++) if (fromt[k] == tpri) dst[k] = pens[from[k] & 0x1fff];
					if (coord) {
						uint32_t *const out = coord + size_t(y) * bitmap.width() + m_ox + x;
						for (int k = 0; k < n; k++) if (opaque || fromt[k] == tpri) out[k] = uint32_t(l) << 18 | uint32_t(sy * 512 + i + k);
					}
				}
				x += n; dst += n;
'''),
('		int win = l & 1;\n		const uint16_t *hscrtb = &tile_ram[0x4000 + 0x200 * l];\n		for (int y = 0; y < 384; y++) {\n			int sy, h;\n',
 '		int win = l & 1;\n		const uint16_t *hscrtb = &tile_ram[0x4000 + 0x200 * l];\n		uint32_t *const coord = m_coord;\n		const uint32_t *const pens = m_pens;\n		const bool opaque = flags_in & DRAW_OPAQUE;\n		for (int y = 0; y < 384; y++) {\n			int sy, h;\n'))
edit('src/machine/model1.h', ('	layer_revision m_layer_revision[8]{};\n', '	layer_revision m_layer_revision[8]{};\n	layer_revision m_l4_revision{};\n	int m_l4_flags = -1;\n'))
edit('src/machine/model1.cpp', ('		if (m_l4_frame != m_frame || m_l4_ext', '''		const layer_revision l4 = current_layer_revision(4);
		// (the high resolution skies look at it every frame)
		const bool unchanged = !sky && !m_l4_coords && m_l4_frame != ~0ull && l4 == m_l4_revision && flags == m_l4_flags;
		if ((m_l4_frame != m_frame && !unchanged) || m_l4_ext'''),
 ('			m_l4_frame = m_frame; m_l4_ext = m_ext;', '			m_l4_revision = l4; m_l4_flags = flags;\n			m_l4_frame = m_frame; m_l4_ext = m_ext;'))
# The picture on threads of its own while the next frame runs (picture_async.inl)
edit('src/machine/parallel.h', ('	void loop()\n	{\n', '	void loop()\n	{\n		m1_worker_started(M1_WORKER_PICTURE, 0);\n'))
edit('src/machine/model1.h',
 ('	void set_sound_thread(bool on);\n', '''	void set_sound_thread(bool on);
	// The picture drawn on threads of its own while the next frame runs (picture_async.inl). It is then
	// frame()'s only after finish_picture(), or in picture_ready, called on that thread with the
	// picture_tag it was made under.
	void set_picture_thread(bool on);
	void finish_picture() { m_pic_job.wait("M1 picture wait"); }
	std::function<void(const bitmap_rgb32 &, int)> picture_ready;
	int picture_tag = 0;
	uint64_t take_picture_thread_us() { finish_picture(); return std::exchange(m_pic_us, 0); }
'''),
 ('	std::unique_ptr<view_t> m_view;\n', '''	std::unique_ptr<view_t> m_view;

	struct picture_op
	{
		enum { FILL, LAYER, BATCH, ABOVE, ABOVE_END, SIDES } what = FILL;
		uint32_t colour = 0;
		const bitmap_rgb32 *src = nullptr;            // LAYER: its image, each row's span and curtains
		const int16_t *x0s = nullptr, *x1s = nullptr;
		const layer_cache *cache = nullptr;
		int x1 = 0, x2 = 0, y1 = 0, y2 = 0;           // BATCH: the view's clip
		int bx1 = 0, bx2 = -1, by1 = 0, by2 = -1;     // where it can draw
		size_t first = 0;
		int count = 0;
	};
	struct noted_quad { const quad_t *q; int16_t y1, y2; };
	static constexpr int PIC_BANDS = 12;
	bool m_pic_async = false, m_pic_rec = false;
	std::vector<picture_op> m_pic_ops;
	std::vector<noted_quad> m_pic_quads;
	std::vector<uint32_t> m_pic_kept;
	view_t m_pic_view[PIC_BANDS];
	uint64_t m_pic_us = 0;
	void begin_picture(bool g3);
	void note_batch(const view_t *view, int count);
	void note_above(size_t begin);
	void draw_noted(int y0, int y1);
	void draw_noted_all();
	void draw_noted_now();
	void end_picture();
'''))
# (the last member: its thread ends before anything it uses goes)
src = root / 'src/machine/model1.h'
text = src.read_text()
end = text.rindex('};')
src.write_text(text[:end] + '	side_job m_pic_job;\n' + text[end:], newline='\n')
src = root / 'src/machine/model1_video.cpp'
src.write_text(src.read_text() + '\n#include "put_row.h"\n#include "picture_async.inl"\n', newline='\n')
edit('src/machine/model1_video.cpp',
 ('	if (m_rec) { if (count > 0) record_quads(view, count); }\n', '	if (m_rec) { if (count > 0) record_quads(view, count); }\n	else if (m_pic_rec) { if (count > 0) note_batch(view, count); }\n'),
 ('	m_rt_triangles.clear();\n	if (m_rec) {\n', '	m_rt_triangles.clear();\n	if (m_rec || m_pic_rec) {\n'))
edit('src/machine/model1.cpp',
 ('	if (m_scale == 1 && m_ext == 0) return;          // (the arcade', '	if (m_scale == 1 && m_ext == 0 && !m_pic_rec) return;          // (the arcade'),
 ('	if (m_scale == 1 && m_ext == 0 && !smooth_slide && !slide_motion &&\n', '	if (m_scale == 1 && m_ext == 0 && !m_pic_rec && !smooth_slide && !slide_motion &&\n'),
 ('	const int s = m_scale;\n	const int out_w = bitmap.width();\n	if (slide_motion) {\n', '''	const int s = m_scale;
	const int out_w = bitmap.width();
	if (m_pic_rec) {
		if (!slide_motion && sky && m_sky_now) {          // the whole panorama: made as a layer of its own
			const int w = SCREEN_W + 2 * m_ext;
			if (m_sky_layer.width() != w) m_sky_layer.allocate(w, SCREEN_H);
			m_sky_layer.fill(KEY);
			draw_sky(m_sky_layer, 0, 0);
			picture_op o;
			o.what = picture_op::LAYER;
			o.src = &m_sky_layer;
			o.layer = 4; o.gen = ++m_sky_layer_gen | 1ull << 62;
			m_pic_ops.push_back(o);
			return;
		}
		if (!slide_motion) {
			picture_op o;
			o.what = picture_op::LAYER;
			o.src = tmp; o.x0s = rx0; o.x1s = rx1;
			o.cache = cache && !sides ? cache : nullptr;
			m_pic_ops.push_back(o);
			return;
		}
		draw_noted_now();
	}
	if (slide_motion) {
'''),
 ('void model1::resize_frame()\n{\n', 'void model1::resize_frame()\n{\n	finish_picture();\n'),
 ('	view_t *view = m_view.get();\n	view->ayyc = cos(view->ayy);\n', '	begin_picture(gpu3d_on());\n	view_t *view = m_view.get();\n	view->ayyc = cos(view->ayy);\n'),
 ('	if (m_parts) parts_begin(bitmap);                // the GPU fills it, and the 3D goes over nothing\n', '	if (m_parts) parts_begin(bitmap);                // the GPU fills it, and the 3D goes over nothing\n	else if (m_pic_rec) { picture_op o; o.colour = m_pens[0]; m_pic_ops.push_back(o); m_bitmap_whole = true; }\n'),
 ('		} else {\n			build_overlay_mask(bitmap, cliprect);\n', '''		} else if (m_pic_rec) {
			const size_t begin = m_pic_ops.size();
			picture_op o;
			o.what = picture_op::ABOVE;
			m_pic_ops.push_back(o);
			tgp_render(bitmap, cliprect, RENDER_ABOVE_HUD);
			note_above(begin);
		} else {
			build_overlay_mask(bitmap, cliprect);
'''),
 ('		for (int y = cliprect.min_y; y <= cliprect.max_y; y++) {\n			uint32_t *p = &bitmap.pix(y);\n			std::fill(p, p + l, 0);\n			std::fill(p + r, p + bitmap.width(), 0);\n		}\n	}\n}\n',
  '		if (m_pic_rec) { picture_op o; o.what = picture_op::SIDES; m_pic_ops.push_back(o); }\n		else for (int y = cliprect.min_y; y <= cliprect.max_y; y++) {\n			uint32_t *p = &bitmap.pix(y);\n			std::fill(p, p + l, 0);\n			std::fill(p + r, p + bitmap.width(), 0);\n		}\n	}\n	end_picture();\n}\n'))
edit('src/machine/model1_tgp_lle.cpp', ('#endif\n\t\trun_until_input();\n\t}\n', '''#endif
		if (m.phases.tgp) {
			const uint64_t t0 = m.phases.now();
			run_until_input();
			m.phases.tgp_us += m.phases.now() - t0;
			m.phases.tgp_calls++;
			return;
		}
		run_until_input();
	}
'''))
# The recompiled code of emit_fast.py: plain memory through a page table (rec_fast.h)
rt = root / 'src/rt/rec_rt.cpp'
rt.write_text(rt.read_text(encoding='utf-8') + '\n#include "rec_fast.inl"\n', encoding='utf-8', newline='\n')
edit('src/rt/rec_rt.cpp',
 ('void call(uint32_t addr)\n{\n	const rec_entry *table = active->table;\n', '''void call(uint32_t addr)
{
	const rec_entry *table = active->table;
	auto &found = g_found[(addr ^ addr >> 9) & 511];
	if (found.addr == addr && found.table == table && found.fn) { found.fn(*cpu); return; }
'''),
 ('	if (e != table + active->table_size && e->addr == addr)\n		e->fn(*cpu);\n', '	if (e != table + active->table_size && e->addr == addr) {\n		found = { addr, table, e->fn };\n		e->fn(*cpu);\n	}\n'),
 ('static context::state default_state;\n', '''// (the last function found at each place of a small table: calls through a register)
static struct { uint32_t addr; const rec_entry *table; void (*fn)(v60_device &); } g_found[512];
static context::state default_state;
'''),
 ('	active->table = t;\n', '	active->table = t;\n	for (auto &f : g_found) f = {};\n'))
edit('src/core/v60_device.cpp',
 ('	_S =  (uint8_t)(PSW & 2);\n	_OV = (uint8_t)(PSW & 4);\n	_CY = (uint8_t)(PSW & 8);\n', '	_S =  (PSW & 2) ? 1 : 0;\n	_OV = (PSW & 4) ? 1 : 0;\n	_CY = (PSW & 8) ? 1 : 0;\n'))
edit('src/games/game.h', ('	std::function<uint32_t(uint32_t, uint32_t, uint32_t)> read32_value;\n', '	std::function<uint32_t(uint32_t, uint32_t, uint32_t)> read32_value;\n	std::vector<uint32_t> read32_pcs;     // the only instructions it changes anything for; empty: any\n'))
edit('src/games/swa/gameplay.cpp', ('	callbacks.read32_watch = OBJECTS_FIRST;\n', '	callbacks.read32_watch = OBJECTS_FIRST;\n	callbacks.read32_pcs = { FLEET_MODEL_READ, FLEET_DATA_READ };\n'))
edit('src/machine/model1.h', ('	uint16_t bus_read16(uint32_t a);\n', '	uint16_t bus_read16(uint32_t a);\n	void map_pages();\n	void lle_sync();\n'))
edit('src/machine/model1.cpp',
 ('	m_display_list0 = m_display_list0_ram.data();\n', '''	// (room for a word read or written at the very end: rec_fast.h doesn't look)
	m_ram_a.reserve(m_ram_a.size() + 8); m_ram_b.reserve(m_ram_b.size() + 8);
	m_display_list0_ram.reserve(m_display_list0_ram.size() + 4); m_display_list1_ram.reserve(m_display_list1_ram.size() + 4);
	m_display_list0 = m_display_list0_ram.data();
'''),
 ('uint16_t model1::bus_read16(uint32_t a)\n{\n', '''// What rec_fast.h reads and writes without coming here: ROM and RAM. The gameplay callbacks look at
// some reads, told by the instruction; emit_fast.py sends those here, and if a game's aren't all among
// them, everything they might want to see is left out of the table.
namespace rec { extern const uint8_t *rd_page[256]; extern uint8_t *wr_page[256]; extern const uint32_t (*watched)[2]; }
void model1::map_pages()
{
	auto watched = [](uint32_t first, uint32_t last) {
		if (rec::watched) for (const uint32_t (*w)[2] = rec::watched; (*w)[0] <= (*w)[1]; w++) if (first >= (*w)[0] && last <= (*w)[1]) return true;
		return false;
	};
	static const bool watching = getenv("M1_WATCHW") != nullptr;
	std::fill(std::begin(rec::rd_page), std::end(rec::rd_page), nullptr);
	std::fill(std::begin(rec::wr_page), std::end(rec::wr_page), nullptr);
	const uint8_t *rom = m_regions.maincpu.data();
	if (m_regions.maincpu.size() >= 0x2000000 && (!m_gameplay.read_value || watched(m_gameplay.read_pc_first, m_gameplay.read_pc_last))) {
		for (int i = 0; i < 0x30; i++) rec::rd_page[i] = rom + (i << 16) + (i >> 4 == 1 ? m_bank_base - 0x100000 : 0);
		for (int i = 0xf8; i < 0x100; i++) rec::rd_page[i] = rom + (i << 16);
		rec::rd_page[0x40] = m_ram_a.data();
		for (int i = 0; i < 4; i++) rec::rd_page[0x50 + i] = &m_ram_b[i << 16];
		rec::rd_page[0x60] = (const uint8_t *)m_display_list0;
		rec::rd_page[0x61] = (const uint8_t *)m_display_list1;
		if (m_gameplay.read32_value) {
			bool all = !m_gameplay.read32_pcs.empty();
			for (uint32_t pc : m_gameplay.read32_pcs) all = all && watched(pc, pc);
			if (!all) for (uint32_t p = m_gameplay.read32_watch >> 16; p <= std::max(m_gameplay.read32_watch, m_gameplay.read32_watch_end) >> 16; p++) rec::rd_page[p & 0xff] = nullptr;
		}
	}
	if (watching) return;
	rec::wr_page[0x40] = m_ram_a.data();
	for (int i = 0; i < 4; i++) rec::wr_page[0x50 + i] = &m_ram_b[i << 16];
	bool all = !m_gameplay.work_ram_pcs.empty();
	for (uint32_t pc : m_gameplay.work_ram_pcs) all = all && watched(pc, pc);
	if (all) return;
	if (m_gameplay.work_ram_written) rec::wr_page[m_gameplay.work_ram_watch >> 16 & 0xff] = nullptr;
	if (m_gameplay.work_ram_written_extra) rec::wr_page[m_gameplay.work_ram_watch_extra >> 16 & 0xff] = nullptr;
}

uint16_t model1::bus_read16(uint32_t a)
{
'''),
 ('	static uint32_t watch_lo = 1, watch_hi = 0;', '#ifndef __vita__\n	static uint32_t watch_lo = 1, watch_hi = 0;'),
 ('(unsigned long long)m_frame, a, v, mask, m_maincpu.pc());\n	auto wr', '(unsigned long long)m_frame, a, v, mask, m_maincpu.pc());\n#endif\n	auto wr'),
 ('		m_bank_base = 0x1000000 + 0x100000 * ((data >> 4) & 0x7);\n', '	{\n		m_bank_base = 0x1000000 + 0x100000 * ((data >> 4) & 0x7);\n		map_pages();\n	}\n'),
 ('	if (!m_scanline) {\n		std::copy_n(m_inputs', '	if (!m_scanline) {\n		map_pages();\n		std::copy_n(m_inputs'),
 ('	m_scanline = 0;\n	if (m_sound_thread)', '	m_scanline = 0;\n	lle_sync();\n	if (m_sound_thread)'),
 ('	m_bank_base = saved.bank_base;\n', '	m_bank_base = saved.bank_base;\n	map_pages();\n'))
edit('src/machine/model1_interp.cpp', ('		m_list_extra[buffer].erase(word);\n		uint32_t at', '		if (!m_list_extra[buffer].empty()) m_list_extra[buffer].erase(word);\n		uint32_t at'))
# The TGP's program recompiled (tgp_rec.py), and run when its results are wanted, not at every word it's sent
edit('src/core/mb86233.h', ('private:\n	mb86233_bus *m_bus;', 'public:   // (tgp_rec.inl works on them)\n	mb86233_bus *m_bus;'))
edit('src/machine/model1_tgp_lle.cpp',
 ('#include "../core/mb86233.h"\n', '#include "../core/mb86233.h"\n#include "word_fifo.h"\n#include <cfenv>\n#if __has_include("gen/tgp_prog.inc")\n#define M1_TGP_REC\n#endif\n\nuint64_t m1_tgp_interpreted = 0;   // instructions of the TGP the recompiled program left to the interpreter\n'),
 ('		std::deque<u32> fifo_in, fifo_out;\n', '		word_fifo fifo_in, fifo_out;\n'),
 ('	u32 ram0[0x100]{}, ram1[0x200]{};    // internal RAM banks at 0x000 and 0x200\n', '	u32 mem[0x400]{};                    // internal RAM banks at 0x000 and 0x200 (0x100-0x1ff stays zero)\n	u32 (&ram0)[0x100] = *reinterpret_cast<u32 (*)[0x100]>(mem), (&ram1)[0x200] = *reinterpret_cast<u32 (*)[0x200]>(mem + 0x200);\n	bool pending = true, recompiled = false;\n'),
 ('	std::deque<u32> fifo_in, fifo_out;\n	tgp_diagnostics diagnostics;\n	mb86233_device cpu', '	word_fifo fifo_in, fifo_out;\n	tgp_diagnostics diagnostics;\n	mb86233_device cpu'),
 ('		memcpy(prog.data(), rom.data(), std::min(rom.size(), size_t(0x2000)));\n', '''		memcpy(prog.data(), rom.data(), std::min(rom.size(), size_t(0x2000)));
#ifdef M1_TGP_REC
		uint64_t h = 14695981039346656037ull;
		for (u32 w : prog) h = (h ^ w) * 1099511628211ull;
		recompiled = find_program(h) && !getenv("M1_TGP_INTERPRET");
#endif
'''),
 ('		cpu.load_state(saved.cpu);\n', '		pending = true;\n		cpu.load_state(saved.cpu);\n'),
 ('		cpu.reset();\n		fifo_in.clear();\n', '		pending = true;\n		cpu.reset();\n		fifo_in.clear();\n'),
 ('	void sync()\n	{\n', '	void sync()\n	{\n		if (!pending) return;\n		pending = false;\n'),
 ('	void run_until_input()\n	{\n', '''	void run_until_input()
	{
#ifdef M1_TGP_REC
		if (recompiled) {
			const int host = fegetround();
			fesetround(cpu.host_rounding());
			for (int guard = 0; guard < 6400000; guard++) {
				const int why = rec_run();
				if (why == REC_WAITS) { cpu.m_stalled = true; fesetround(host); return; }
				if (why == REC_OUT) { guard += 100000; continue; }
				m.m_tgp_cycles += cpu.run(1);
				m1_tgp_interpreted++;
				if (cpu.stalled()) { fesetround(host); return; }
				fesetround(cpu.host_rounding());
			}
			fesetround(host);
		}
#endif
'''),
 ('		return result & 0xffff;\n	}\n};\n', '		return result & 0xffff;\n	}\n#ifdef M1_TGP_REC\n#include "tgp_rec.inl"\n#include "gen/tgp_prog.inc"\n#endif\n};\n'),
 ('void model1::lle_reset() {', 'void model1::lle_sync() { if (m_lle) m_lle->sync(); }\nvoid model1::lle_reset() {'),
 ('			t.diagnostics.input_peak = std::max(t.diagnostics.input_peak, t.fifo_in.size());\n			t.sync();\n', '			t.diagnostics.input_peak = std::max(t.diagnostics.input_peak, t.fifo_in.size());\n			t.pending = true;\n'))
# The picture at the screen's own resolution (picture_fit.inl)
edit('src/machine/model1.h',
 ('	void finish_picture() {', '''	// The picture at w x h, the arcade's rows and columns enlarged to fill it (picture_fit.inl). Only with
	// the picture thread; set_aspect goes back. If a picture turns out to need more than notes, it's undone.
	bool set_fit(int w, int h);
	bool fitted() const { return m_fit_w != 0; }
	void finish_picture() {'''),
 ('		int count = 0;\n	};\n	struct noted_quad', '''		int count = 0;
		bool stretch = false;                         // LAYER: its 496 columns across the whole width
		int layer = 0;                                // LAYER: which, and which making of it
		uint64_t gen = 0;
	};
	struct fit_group { int base; uint8_t a[16], b[16], share[16]; };
	struct fit_place { int16_t from, share, near; };
	struct fit_layer { uint64_t gen = ~0ull; bool stretch = false; std::vector<uint32_t> was, wide; std::vector<int16_t> x0, x1; };
	int m_fit_w = 0, m_fit_h = 0;
	bool m_fit_failed = false;
	std::vector<fit_group> m_fit_groups;
	std::vector<fit_place> m_fit_rows;
	std::vector<int16_t> m_fit_col, m_pic_stretch;
	int m_pic_stretch_ext = -1;
	bitmap_rgb32 m_sky_layer;
	uint64_t m_sky_layer_gen = 0;
	fit_layer m_fit_layers[8];
	void fit_row(const picture_op &o, int y);
	void fit_layers();
	void fit_put(const picture_op &o, int y);
	struct noted_quad'''),
 ('		float scale = 1;                                      // render pixels per arcade pixel\n', '		float scale = 1, scale_y = 1;                         // render pixels per arcade pixel\n		float whole = 0;                                      // (set_fit: what a clip edge may fall short of a pixel)\n'))
edit('src/machine/model1_video.cpp',
 ('	const float edge = hd_raster ? 1.0f : 0.0f;\n', '''	// (set_fit: the original filler, on smaller pixels: into the middle of the last one)
	const float edge = hd_raster ? 1.0f : whole > 0 ? 1 - 0.5f / scale : 0.0f, edge_y = whole > 0 ? 1 - 0.5f / scale_y : edge;
'''),
 ('	a_top    = (-(ly2 + edge) + yc', '	a_top    = (-(ly2 + edge_y) + yc'),
 ('	p->fy = (yc - (p->yy * zoomy + viewy)) * scale;\n', '	p->fy = (yc - (p->yy * zoomy + viewy)) * scale_y;\n'),
 ('	p->fy = (yc - p->yy) * scale;\n', '	p->fy = (yc - p->yy) * scale_y;\n'),
 ('	x1 = int((lx1 + ext) * scale);\n	x2 = int((lx2 + ext + 1) * scale) - 1;\n	y1 = int(ly1 * scale);\n	y2 = int((ly2 + 1) * scale) - 1;\n',
  '	x1 = int((lx1 + ext) * scale + whole);\n	x2 = int((lx2 + ext + 1) * scale + whole) - 1;\n	y1 = int(ly1 * scale_y + whole);\n	y2 = int((ly2 + 1) * scale_y + whole) - 1;\n'))
edit('src/machine/model1.cpp',
 ('	finish_picture();\n	const int w = (SCREEN_W + 2 * m_ext) * m_scale, h = SCREEN_H * m_scale;\n', '	finish_picture();\n	const int w = m_fit_w ? m_fit_w : (SCREEN_W + 2 * m_ext) * m_scale, h = m_fit_w ? m_fit_h : SCREEN_H * m_scale;\n'),
 ('	m_bitmap.allocate((SCREEN_W + 2 * m_ext) * m_scale, SCREEN_H * m_scale);\n', '	m_bitmap.allocate(w, h);\n'),
 ('	v->scale = float(m_scale);\n', '	v->scale = m_fit_w ? float(w) / (SCREEN_W + 2 * m_ext) : float(m_scale);\n	v->scale_y = m_fit_w ? float(h) / SCREEN_H : float(m_scale);\n	v->whole = m_fit_w ? 1 / 64.0f : 0;\n'),
 ('	// Full-width, half-height stacked views', '	finish_picture();\n	m_fit_w = m_fit_h = 0;\n	// Full-width, half-height stacked views'),
 ('			o.cache = cache && !sides ? cache : nullptr;\n', '			o.cache = cache && !sides ? cache : nullptr;\n			if (stretch) {                                // (its columns, picked as below)\n				o.stretch = true;\n				if (int(m_pic_stretch.size()) != out_w || m_pic_stretch_ext != m_ext) {\n					m_pic_stretch.resize(out_w); m_pic_stretch_ext = m_ext;\n					for (int x = 0; x < out_w; x++) m_pic_stretch[x] = int16_t(m_ext + int((x + 0.5f) * SCREEN_W / out_w));\n				}\n			}\n			o.layer = layer & 7; o.gen = cache ? cache->gen : m_l4_gen;\n'),
 ('		map_pages();\n		std::copy_n(m_inputs', '		map_pages();\n		if (m_fit_failed) { finish_picture(); m_fit_failed = false; m_fit_w = m_fit_h = 0; resize_frame(); }\n		std::copy_n(m_inputs'))
# Several games' recompiled code: attach takes the one asked for
edit('src/rt/rec_rt.h', ('extern const size_t rec_table_size;\n', '''extern const size_t rec_table_size;
struct rec_game { const char *name; const rec_entry *table; size_t size; const uint32_t (*watched)[2]; };
extern const rec_game *const rec_games[] __attribute__((weak));      // whose code this build has, then null
namespace rec {
const rec_game *find_game(std::string_view name);
extern const uint32_t (*watched)[2];     // of the attached one: the instructions that never use the pages (emit_fast.py)
}
'''))
edit('src/rt/rec_rt.cpp',
 ('	cycles = 0;\n	c.m_cycles = &cycles;\n	reset_fallbacks();\n', '	cycles = 0;\n	c.m_cycles = &cycles;\n	reset_fallbacks();\n	watched = nullptr;\n	if (const rec_game *g = find_game(game)) { use_table(g->table, g->size); watched = g->watched; }\n'),
 ('void attach(v60_device &c, std::string_view game)\n{', '''const uint32_t (*watched)[2] = nullptr;
const rec_game *find_game(std::string_view name)
{
	if (rec_games) for (const rec_game *const *g = rec_games; *g; g++) if (name == (*g)->name) return *g;
	return nullptr;
}

void attach(v60_device &c, std::string_view game)
{'''))
edit('src/games/game.h', ('	std::function<void(uint16_t)> work_ram_written, work_ram_written_extra;\n', '	std::function<void(uint16_t)> work_ram_written, work_ram_written_extra;\n	std::vector<uint32_t> work_ram_pcs;   // the only instructions they do anything for; empty: any\n'))
edit('src/games/vr/gameplay.cpp',
 ('	callbacks.work_ram_watch_extra = RACE_TIME + 2;\n', '	callbacks.work_ram_watch_extra = RACE_TIME + 2;\n	callbacks.work_ram_pcs = { SCENERY_READY_PC, 0xfe401a, 0xfea426 };\n'),
 ('	callbacks.read32_watch = 0x5011b0;\n', '	callbacks.read32_watch = 0x5011b0;\n	callbacks.read32_pcs = { 0xfe48dc, 0xff5e33, 0xff848a, 0xff84a2 };\n	for (const auto &prop : ANIMATED_PROPS) callbacks.read32_pcs.push_back(prop.handler + 0xf);\n'))
# Without model1io2.zip, Wing War goes with the I/O board's stand-in, its stick and throttle read straight
edit('src/machine/model1_romset.cpp', ('''		if (!z || !z->read(*e, d)) {
			res.error = "Missing or damaged Advanced Model 1 I/O BIOS epr-16891.6 (model1io2.zip).";
			return res;
		}
		res.regions.ioboard2 = d;
		res.has_advanced_ioboard = true;
''', '''		if (z && z->read(*e, d)) {
			res.regions.ioboard2 = d;
			res.has_advanced_ioboard = true;
		}
'''))
edit('src/games/wingwar/profile.cpp', ('	{ 0, 0, 0, 0, 0, 0, 0, 0 },\n	false\n', '	{ 0, 0, 0, 0, 0, 0, 0, 0 },\n	true\n'))
edit('src/machine/model1.h', ('	std::vector<uint8_t> &nvram() { return m_ram_a; }\n', '	std::vector<uint8_t> &nvram() { return m_ram_a; }\n	const std::vector<uint8_t> &program_rom() const { return m_regions.maincpu; }\n'))
# Virtua Racing's cars, their parts put in order: the same order, found sooner. The parts only move if some
# pair is the wrong way round, and only pairs whose columns meet need looking at.
edit('src/machine/model1_video.cpp', ('''		std::vector<std::vector<size_t>> after(faces.size());
		std::vector<int> incoming(faces.size());
		for (size_t i = 0; i < faces.size(); i++) {
			for (size_t j = i + 1; j < faces.size(); j++) {
				if (!overlaps(faces[i], faces[j])) continue;
''', '''		struct outline_axes { glm::vec2 p[4], axis[4]; float lo[4], hi[4]; bool use[4]; };
		std::vector<outline_axes> axes(faces.size());
		std::vector<std::pair<float, uint32_t>> by_left(faces.size());
		bool finite = true;
		for (size_t i = 0; i < faces.size(); i++) {
			outline_axes &x = axes[i];
			for (int k = 0; k < 4; k++) { x.p[k] = screen(faces[i].quad->p[k]); finite &= std::isfinite(x.p[k].x) && std::isfinite(x.p[k].y); }
			for (int edge = 0; edge < 4; edge++) {
				const glm::vec2 d = x.p[(edge + 1) % 4] - x.p[edge];
				x.axis[edge] = glm::vec2(-d.y, d.x);
				x.use[edge] = !(glm::dot(x.axis[edge], x.axis[edge]) < 1e-12f);
				x.lo[edge] = x.hi[edge] = glm::dot(x.axis[edge], x.p[0]);
				for (int k = 1; k < 4; k++) {
					const float v = glm::dot(x.axis[edge], x.p[k]);
					x.lo[edge] = std::min(x.lo[edge], v); x.hi[edge] = std::max(x.hi[edge], v);
				}
			}
			by_left[i] = { faces[i].minimum.x, uint32_t(i) };
		}
		const auto parted = [&](const outline_axes &a, const outline_axes &b) {     // (by one of a's sides)
			for (int edge = 0; edge < 4; edge++) {
				if (!a.use[edge]) continue;
				float lo = glm::dot(a.axis[edge], b.p[0]), hi = lo;
				for (int k = 1; k < 4; k++) { const float v = glm::dot(a.axis[edge], b.p[k]); lo = std::min(lo, v); hi = std::max(hi, v); }
				if (a.hi[edge] <= lo || hi <= a.lo[edge]) return true;
			}
			return false;
		};
		const auto meet = [&](size_t i, size_t j) {
			if (!finite) return overlaps(faces[i], faces[j]);
			return !parted(axes[i], axes[j]) && !parted(axes[j], axes[i]);
		};
		if (finite) std::sort(by_left.begin(), by_left.end());
		// every pair whose boxes meet, till one is what's looked for
		const auto any_pair = [&](const auto &found) {
			for (size_t m = 0; m < faces.size(); m++) {
				const face &a = faces[by_left[m].second];
				for (size_t n = m + 1; n < faces.size(); n++) {
					const face &b = faces[by_left[n].second];
					if (finite) {
						if (b.minimum.x >= a.maximum.x) break;
						if (a.minimum.x >= b.maximum.x || a.minimum.y >= b.maximum.y || b.minimum.y >= a.maximum.y) continue;
					}
					const size_t i = by_left[m].second, j = by_left[n].second;
					if (found(std::min(i, j), std::max(i, j))) return true;
				}
			}
			return false;
		};
		if (!any_pair([&](size_t i, size_t j) {
			if (faces[i].quad->obj == faces[j].quad->obj) return false;
			const int a = side(faces[i], faces[j]);
			if (a > 0) return false;
			const int b = side(faces[j], faces[i]);
			return a != b && (a < 0 || b > 0) && meet(i, j);
		})) continue;
		std::vector<std::vector<size_t>> after(faces.size());
		std::vector<int> incoming(faces.size());
		any_pair([&](size_t i, size_t j) {
			for (bool once = true; once; once = false) {
				if (!meet(i, j)) continue;
'''), ('''				after[i_first ? i : j].push_back(i_first ? j : i);
				incoming[i_first ? j : i]++;
			}
		}
''', '''				after[i_first ? i : j].push_back(i_first ? j : i);
				incoming[i_first ? j : i]++;
			}
			return false;
		});
'''))
# A picture noted whole keeps the points of all its polygons, and Virtua Racing's took more than there was room for
edit('src/machine/model1_video.cpp', ('constexpr int GEOMETRY_POINTS = GEOMETRY_QUADS * 2;', 'constexpr int GEOMETRY_POINTS = GEOMETRY_QUADS * 4;'),
	('constexpr int GEOMETRY_QUADS = 65536;', 'constexpr int GEOMETRY_QUADS = 49152;'))
# NetMerc's view leaves a line free all round: as wide as the screen too
edit('src/machine/model1_video.cpp', ('	if (ext > 0 && xl <= 1 && xr >= SCREEN_W - 2) {', '	if (ext > 0 && xl <= 2 && xr >= SCREEN_W - 4) {'))
# ... and its flash when hit
edit('src/machine/model1_video.cpp', ('		if (left[group[i]] > 0.5f || right[group[i]] < SCREEN_W - 0.5f) continue;', '		if (left[group[i]] > 3.5f || right[group[i]] < SCREEN_W - 3.5f) continue;'),
	('		if (x <= 0.5f) pin_hud_point(&points[i], -m_view->ext);\n		else if (x >= SCREEN_W - 0.5f) pin', '		if (x <= 3.5f) pin_hud_point(&points[i], -m_view->ext);\n		else if (x >= SCREEN_W - 3.5f) pin'))
edit('src/machine/model1.cpp', # games that don't say when a layer needs drawing again (Virtua Fighter, NetMerc): when it changes
	('m_gameplay.tile_cache(layer, m_wide_frame) : game::tile_cache_policy::frame;', 'm_gameplay.tile_cache(layer, m_wide_frame) : game::tile_cache_policy::revision;'))
# On the Vita, more polygons than there is room for (Wing War with the repo's extras): the last models are left out
edit('src/machine/model1_video.cpp', ('	if (effect.hidden) return;\n', '''	if (effect.hidden) return;
#ifdef __vita__
	if (GEOMETRY_QUADS - (m_quadpt - m_quaddb.get()) < 6000 || GEOMETRY_POINTS - (m_pointpt - m_pointdb.get()) < 40000) return;
#endif
'''))
# The backdrop's layer, by every thread: they have nothing else to do while a picture is noted
edit('src/machine/s24tile.h', ('	std::vector<uint16_t> char_ram, tile_ram;\n', '''	bool split(int layer) const { return tile_ram[0x5004 + ((layer >> 1) & 2)] & 0x6000; }
	// Rows y0 to y1 of draw() with DRAW_OPAQUE, not in the split modes
	void draw_backdrop(bitmap_rgb32 &bitmap, int layer, int y0, int y1) const
	{
		const int l = layer >> 1;
		const uint16_t hscr = tile_ram[0x5000 + l], vscr = tile_ram[0x5004 + l];
		if (vscr & 0x8000) return;
		for (int y = y0; y < y1; y++) {
			const uint16_t *const mask = &tile_ram[(layer & 4 ? 0x6800 : 0x6000) + y * 4];
			const uint16_t *const from = &pix[l][size_t((vscr + y) & 0x1ff) * 512];
			const int h = (-(hscr & 0x8000 ? tile_ram[0x4000 + 0x200 * l + y] : hscr)) & 0x1ff;
			uint32_t *const d = &bitmap.pix(y, m_ox);
			for (int x = 0; x < 496;) {
				uint16_t m = mask[x >> 7];
				if (l & 1) m = ~m;
				const int i = (h + x) & 511;
				const int n = std::min({ m ? 8 : std::min(128, 496 - x), 512 - i, (m ? (x | 7) : (x | 127)) + 1 - x });
				if (!(m & (0x8000 >> ((x & 127) >> 3)))) for (int k = 0; k < n; k++) d[x + k] = m_pens[from[i + k] & 0x1fff];
				x += n;
			}
		}
	}
	std::vector<uint16_t> char_ram, tile_ram;
'''))
edit('src/machine/model1.cpp', ('			m_tile_tmp.fill(KEY);\n', '			const bool spread = m_pic_rec && !sky && !extend_backdrops() && !repeat_tile_layer(layer);\n			if (!spread) m_tile_tmp.fill(KEY);\n'),
 ('			else m_tiles.draw(m_tile_tmp, m_tile_tmp.cliprect(), layer, 0, flags);\n', '''			else if (spread) parallel_rows(SCREEN_H, [&](int a, int b) {
				std::fill_n(&m_tile_tmp.pix(a), size_t(b - a) * m_tile_tmp.width(), KEY);
				if (!m_tiles.split(layer)) { m_tiles.draw_backdrop(m_tile_tmp, layer, a, b); return; }
				rectangle rows = m_tile_tmp.cliprect(); rows.min_y = a; rows.max_y = b - 1;
				m_tiles.draw(m_tile_tmp, rows, layer, 0, flags);
			});
			else m_tiles.draw(m_tile_tmp, m_tile_tmp.cliprect(), layer, 0, flags);
'''))
# The next picture's 3D is walked while the last one is still being drawn: it only reads the game's memory,
# and what it notes goes to a second set of points and polygons. The 2D waits for the drawing to end.
edit('src/machine/model1.h', ('	std::vector<uint32_t> m_pic_kept;\n', '''	std::vector<picture_op> m_draw_ops;           // the picture being drawn (the two above: the one being noted)
	std::vector<noted_quad> m_draw_quads;
	std::unique_ptr<point_t[]> m_draw_pointdb;
	std::unique_ptr<quad_t[]> m_draw_quaddb;
	std::vector<picture_op> m_pic_3d, m_pic_above;
	std::vector<uint32_t> m_pic_kept;
'''), ('	void draw_noted_now();\n', '	void note_3d(bitmap_rgb32 &bitmap, const rectangle &cliprect);\n'))
edit('src/machine/model1.cpp',
 ('		draw_noted_now();\n	}\n	if (slide_motion) {', '	}\n	if (slide_motion) {'),
 ('	else if (m_pic_rec) { picture_op o; o.colour = m_pens[0]; m_pic_ops.push_back(o); m_bitmap_whole = true; }\n', '	else if (m_pic_rec) m_bitmap_whole = true;\n'),
 ('	const auto layers = [&] {\n		const uint64_t t0 = trace_ns();\n', '	if (m_pic_rec) note_3d(bitmap, cliprect);\n	const auto layers = [&] {\n		const uint64_t t0 = trace_ns();\n'),
 ('	m_above_hud_seen = false;\n	m_frame_quads = 0;\n', '	if (!m_pic_rec) { m_above_hud_seen = false; m_frame_quads = 0; }\n'),
 ('		if (!no_polys) tgp_render(bitmap, cliprect, RENDER_BELOW_HUD);\n', '		if (m_pic_rec) m_pic_ops.insert(m_pic_ops.end(), m_pic_3d.begin(), m_pic_3d.end());\n		else if (!no_polys) tgp_render(bitmap, cliprect, RENDER_BELOW_HUD);\n'),
 ('''			const size_t begin = m_pic_ops.size();
			picture_op o;
			o.what = picture_op::ABOVE;
			m_pic_ops.push_back(o);
			tgp_render(bitmap, cliprect, RENDER_ABOVE_HUD);
			note_above(begin);
''', '			m_pic_ops.insert(m_pic_ops.end(), m_pic_above.begin(), m_pic_above.end());\n'))
# On the Vita the recompiled game's stack is part of the main thread's own (vita/main.cpp), when it could be had:
# the emulator takes a stack anywhere, the console may not
edit('src/rt/rec_rt.cpp', ('namespace rec {\n\nv60_device *cpu;\n', '''#ifdef __vita__
extern "C" { uint8_t *m1_game_stack = nullptr; size_t m1_game_stack_size = 0; }
#define GAME_STACK_AT(m) (m1_game_stack ? m1_game_stack : (m)->game_stack.data()), (m1_game_stack ? m1_game_stack_size : (m)->game_stack.size())
#else
#define GAME_STACK_AT(m) (m)->game_stack.data(), (m)->game_stack.size()
#endif

namespace rec {

v60_device *cpu;
'''), ('	constexpr size_t GAME_STACK = 16 << 20;\n', '	const size_t GAME_STACK = m1_game_stack ? 16 : 16 << 20;\n'),
 ('	coro_init(&m->game_ctx, m->game_stack.data(), m->game_stack.size(), game_main, nullptr);', '	coro_init(&m->game_ctx, GAME_STACK_AT(m), game_main, nullptr);'),
 ('// deep: tail jumps between functions nest C frames\n	coro_init(&active->game_ctx, active->game_stack.data(), active->game_stack.size(), game_main, nullptr);', '// deep: tail jumps between functions nest C frames\n	coro_init(&active->game_ctx, GAME_STACK_AT(active), game_main, nullptr);'),
 ('		coro_init(&active->game_ctx, active->game_stack.data(), active->game_stack.size(), game_main, nullptr);', '		coro_init(&active->game_ctx, GAME_STACK_AT(active), game_main, nullptr);'))
def swap(path, first, last, new):         # from `first` to just before `last`, each there once
    p = root / path; s = p.read_text(encoding='utf-8')
    for x in (first, last):
        if s.count(x) != 1: sys.exit(f'{path}: {s.count(x)} matches for {x[:70]!r}')
    i, j = s.index(first), s.index(last)
    if j < i: sys.exit(f'{path}: out of order: {first[:70]!r}')
    p.write_text(s[:i] + new + s[j:], encoding='utf-8', newline='\n')

# The pool: a job ends when its parts are done, not when every worker has woken up for it (on the console one
# shares its core with the sound, and could take a whole frame to), and whoever waits for a side_job helps.
swap('src/machine/parallel.h', '		const int t = threads();\n		// inside a band', '\n\nprivate:\n	std::vector<std::thread> m_workers;', """		const int t = threads();
		// inside a band (a worker's, or this thread's mid-run): no pool to hand it to, so here
		if (n < (few ? 2 : 2 * t) || t == 1 || m_limit == 1 || t_in_pool) { f(0, n); return; }
		// one caller at a time (another thread drawing at once would share the counters)
		std::lock_guard<m1_mutex> one(m_run_mu);
		struct in_pool { in_pool() { t_in_pool = true; } ~in_pool() { t_in_pool = false; } } mark;
		{
			std::lock_guard<m1_mutex> l(m_mu);
			m_job = &f;
			m_n = n;
			// (big jobs one by one, and rows in more parts than threads: who gets slowed down, by the sound
			// say, does fewer, instead of the rest waiting for its share)
			m_parts = few ? n : std::min(n, t * std::max(4, per_thread));
			m_next = 0;
		}
		m_cv.notify_all();
		take_bands(f, n);
		std::unique_lock<m1_mutex> l(m_mu);
		if (m_inside != 0) {
			android_frame_trace wait(wait_trace);
			m_done.wait(l, [&] { return m_inside == 0; });
		}
		m_job = nullptr;
	}
	// Waits for `busy` to end, doing parts of whatever job there is meanwhile. Who ends it calls poke().
	void help_while(const std::atomic<bool> &busy)
	{
		std::unique_lock<m1_mutex> l(m_mu);
		for (;;) {
			m_cv.wait(l, [&] { return !busy || open(); });
			if (!busy) return;
			join(l);
		}
	}
	void poke() { { std::lock_guard<m1_mutex> l(m_mu); } m_cv.notify_all(); }
""")
edit('src/machine/parallel.h', ('	int m_n = 0, m_parts = 0, m_next = 0, m_left = 0;\n	unsigned m_gen = 0;\n', """	int m_n = 0, m_parts = 0, m_inside = 0;        // m_inside: threads at the job, besides its caller
	std::atomic<int> m_next{0};
	bool open() const { return m_job && m_next < m_parts; }
	void join(std::unique_lock<m1_mutex> &l)       // (with the job open)
	{
		const auto *job = m_job;
		const int n = m_n;
		m_inside++;
		l.unlock();
		t_in_pool = true;
		take_bands(*job, n);
		t_in_pool = false;
		l.lock();
		if (--m_inside == 0) m_done.notify_one();
	}
"""), ('#include <algorithm>\n', '#include <algorithm>\n#include <atomic>\n'))
swap('src/machine/parallel.h', '			int i, parts;\n', '			auto [b, e] = band(i, n, parts);', '			const int i = m_next++, parts = m_parts;\n			if (i >= parts) return;\n')
swap('src/machine/parallel.h', '				unsigned seen = 0;\n', '			});\n	}\n	~row_pool()', """				std::unique_lock<m1_mutex> l(m_mu);
				for (;;) {
					m_cv.wait(l, [&] { return m_quit || open(); });
					if (m_quit) return;
					join(l);
				}
""")
swap('src/machine/parallel.h', '	void wait(const char *trace = nullptr)\n', '	~side_job()', """	bool busy() const { return m_busy; }
	void wait(const char *trace = nullptr)
	{
		if (!m_busy) return;
		android_frame_trace t(trace);
		row_pool::get().help_while(m_busy);
	}
""")
edit('src/machine/parallel.h', ('	bool m_busy = false, m_quit = false;\n', '	std::atomic<bool> m_busy{false};\n	bool m_quit = false;\n'),
 ('			m_busy = false;\n			m_done.notify_all();\n', '			m_busy = false;\n			l.unlock();\n			row_pool::get().poke();\n			l.lock();\n'),
 ('	m1_condvar m_cv, m_done;\n	std::function<void()> m_job;', '	m1_condvar m_cv;\n	std::function<void()> m_job;'))

# A bitmap that is somebody else's rows
edit('src/machine/mame_lite.h', ('	void allocate(int w, int h) { m_w = w; m_h = h; m_pix.assign(size_t(w) * h, 0); }\n', """	bitmap_rgb32() = default;
	bitmap_rgb32(const bitmap_rgb32 &o) : m_w(o.m_w), m_h(o.m_h), m_pix(o.m_pix), m_at(m_pix.data()) {}
	bitmap_rgb32(bitmap_rgb32 &&o) noexcept : m_w(o.m_w), m_h(o.m_h), m_pix(std::move(o.m_pix)), m_at(m_pix.data()) { o.none(); }
	bitmap_rgb32 &operator=(const bitmap_rgb32 &o) { m_w = o.m_w; m_h = o.m_h; m_pix = o.m_pix; m_at = m_pix.data(); return *this; }
	bitmap_rgb32 &operator=(bitmap_rgb32 &&o) noexcept { if (this != &o) { m_w = o.m_w; m_h = o.m_h; m_pix = std::move(o.m_pix); m_at = m_pix.data(); o.none(); } return *this; }
	void allocate(int w, int h) { m_w = w; m_h = h; m_pix.assign(size_t(w) * h, 0); m_at = m_pix.data(); }
	// only rows from y0 on, for as many as there is room at `rows`: pix() alone, and only of those
	void borrow(uint32_t *rows, int y0, int w, int h) { m_w = w; m_h = h; m_at = reinterpret_cast<uint32_t *>(uintptr_t(rows) - uintptr_t(y0) * w * 4); }
"""), ('{ return m_pix[size_t(y) * m_w + x]; }\n	const', '{ return m_at[size_t(y) * m_w + x]; }\n	const'),
 ('x = 0) const { return m_pix[size_t(y) * m_w + x]; }', 'x = 0) const { return m_at[size_t(y) * m_w + x]; }'),
 ('	std::vector<uint32_t, page_allocator<uint32_t>> m_pix;\n', '	std::vector<uint32_t, page_allocator<uint32_t>> m_pix;\n	uint32_t *m_at = nullptr;\n	void none() { m_w = m_h = 0; m_pix.clear(); m_at = nullptr; }\n'))

# The picture drawn band by band, each in a few rows of the thread's own and handed over while still in the cache
edit('src/machine/model1.h', ('	void draw_noted(int y0, int y1);\n', '	void draw_noted(bitmap_rgb32 &bitmap, uint32_t *kept, int y0, int y1);     // kept: as the bitmap, its rows from 0 on\n	bool m_draw_keep = true;\n'), ('	void fit_put(const picture_op &o, int y);\n', '	void fit_put(bitmap_rgb32 &bitmap, const picture_op &o, int y);\n'),
 ('	static constexpr int PIC_BANDS = 12;\n', '	static constexpr int PIC_BANDS = 17;           // (544 rows: 32 each)\n'),
 ('	uint64_t m_pic_us = 0;\n', '	std::atomic<uint64_t> m_pic_us{0}, m_walk_us{0};\n'),
 ('	void finish_picture() { m_pic_job.wait("M1 picture wait"); }\n', """	void finish_picture()
	{
		if (!m_pic_job.busy()) return;
		const uint64_t t0 = phases.now ? phases.now() : 0;
		m_pic_job.wait("M1 picture wait");
		if (phases.now) phases.picture_wait_us += phases.now() - t0;
	}
	// With picture_rows, a picture comes in bands of rows, from several threads at once, between picture_begin
	// and picture_ready (on its own thread), and frame() is left as it was unless picture_keep. A picture that
	// can't come that way: only picture_ready, with picture_in_rows off.
	std::function<void()> picture_begin;
	std::function<void(const uint32_t *pixels, int y0, int y1)> picture_rows;
	bool picture_keep = false, picture_in_rows = false;
	// Asked when a frame's picture is due (whether the last one is still being drawn): false skips it
	std::function<bool(bool busy)> want_picture;
	uint64_t take_picture_us() { return m_pic_us.exchange(0); }                // (without waiting for it)
	uint64_t take_walk_us() { return m_walk_us.exchange(0); }                  // its part preparing the 3D
	std::atomic<uint64_t> picture_started{0};                                  // when it began on its thread
"""), ('finish_picture(); return std::exchange(m_pic_us, 0); }', 'finish_picture(); return m_pic_us.exchange(0); }'),
 ('sound_us = 0, draw_us = 0, tgp_calls = 0;\n', 'sound_us = 0, draw_us = 0, tgp_calls = 0;\n		uint64_t picture_wait_us = 0, sound_wait_us = 0;          // this thread waiting for the others\n'),
 ('sound_us = draw_us = tgp_calls = 0; }', 'sound_us = draw_us = tgp_calls = picture_wait_us = sound_wait_us = 0; }'))
edit('src/machine/model1.cpp', ('	if (m_draw || m_scene_recording) {\n', '	const bool draw = m_draw && (!want_picture || want_picture(m_pic_job.busy()));\n	if (draw || m_scene_recording) {\n'),
 ('record_frame(m_draw && m_smooth);', 'record_frame(draw && m_smooth);'), ('		if (m_draw && !m_smooth) capture_arcade_frame();', '		if (draw && !m_smooth) capture_arcade_frame();'),
 ('	if (m_sound_thread) m_audio_async->end_frame(m_audio_out);\n', """	if (m_sound_thread) {
		const uint64_t s0 = phases.now ? phases.now() : 0;
		m_audio_async->end_frame(m_audio_out);
		if (phases.now) phases.sound_wait_us += phases.now() - s0;
	}
"""), ('	m_sound_thread = on;\n', '	m_sound_thread = on;\n	m_audio->set_batched(on);\n'),
# The I/O board's stand-in passes on the sticks and pedals of every game when it's in place of a real one
 ('		return profile.standin_analog && !profile', '		static const bool forced = getenv("M1_IO_STANDIN") != nullptr;\n		return (forced || profile.standin_analog) && !profile'),
 ('(m_ioboard || m_ioboard2 || profile.standin_analog);', '(m_ioboard || m_ioboard2 || profile.standin_analog || getenv("M1_IO_STANDIN"));'))

# The sound in batches: the chips run when something is written to them and at the end of the frame, not every
# scanline, and the mix is made at the end, sample for sample the same
edit('src/machine/multipcm.h', ('	std::function<uint8_t(uint32_t)> read_byte;\n', """	std::function<uint8_t(uint32_t)> read_byte;
	const uint8_t *page[4] = {};           // read_byte's four megabytes, where they are plain memory
	uint8_t rom(uint32_t a) const { const uint8_t *p = page[a >> 20 & 3]; return p ? p[a & 0xfffff] : read_byte(a); }
"""), ('	// internal state\n	std::unique_ptr<slot_t[]> m_slots;\n', '	void add_slot(slot_t &slot, int samples);\n	std::vector<int32_t> m_sum;\n	// internal state\n	std::unique_ptr<slot_t[]> m_slots;\n'))
edit('src/machine/multipcm.cpp', ('	int16_t *effects_l, int16_t *effects_r, uint32_t effects_mask)\n{\n', """	int16_t *effects_l, int16_t *effects_r, uint32_t effects_mask)
{
	if (!effects_l) {                      // a voice at a time: they don't depend on each other
		m_sum.assign(size_t(samples) * 2, 0);
		for (uint32_t sl = 0; sl < m_voices; ++sl) if (m_slots[sl].m_playing) add_slot(m_slots[sl], samples);
		for (int i = 0; i < samples; ++i) {
			outl[i] = int16_t(std::clamp(m_sum[i * 2], -32768, 32767));
			outr[i] = int16_t(std::clamp(m_sum[i * 2 + 1], -32768, 32767));
		}
		return;
	}
"""), ('//-------------------------------------------------\n//  sound_stream_update - handle a stream update\n', """// The loop of generate, below, for one voice
void gew_pcm_device::add_slot(slot_t &slot, int samples)
{
	int32_t *out = m_sum.data();
	uint32_t offset = slot.m_offset, total_level = slot.m_total_level, at = ~0u;
	int32_t prev = slot.m_prev_sample, csample = 0;
	const uint32_t end = slot.m_sample.m_end << TL_SHIFT, pan = slot.m_pan << 7;
	const int32_t *const left = m_left_pan_table.get(), *const right = m_right_pan_table.get();
	envelope_gen_t &eg = slot.m_envelope_gen;
	const bool lfo = slot.m_vibrato || slot.m_tremolo;
	for (int i = 0; i < samples && slot.m_playing; ++i, out += 2) {
		const uint32_t vol = (total_level >> TL_SHIFT) | pan;
		uint32_t spos = offset >> TL_SHIFT;
		uint32_t step = slot.m_step;
		if (slot.m_reverse) spos = slot.m_sample.m_end - spos - 1;
		if (spos != at) {
			at = spos;
			if (slot.m_sample.m_format & 4) {  // 12-bit linear
				const uint32_t adr = slot.m_sample.m_start + (spos >> 1) * 3;
				if (!(spos & 1)) csample = s16(rom(adr) << 8 | ((rom(adr + 1) & 0xf) << 4));
				else csample = s16((rom(adr + 2) << 8) | (rom(adr + 1) & 0xf0));
			} else csample = int16_t(rom(slot.m_sample.m_start + spos) << 8);
		}
		const int32_t fpart = offset & ((1 << TL_SHIFT) - 1);
		int32_t sample = (csample * fpart + prev * ((1 << TL_SHIFT) - fpart)) >> TL_SHIFT;
		if (lfo && slot.m_vibrato) { step = step * pitch_lfo_step(slot.m_pitch_lfo); step >>= TL_SHIFT; }
		offset += step;
		if (spos ^ (offset >> TL_SHIFT)) prev = csample;
		if (offset >= end) {
			offset -= (slot.m_sample.m_end - slot.m_sample.m_loop) << TL_SHIFT;
			slot.m_reverse = false;
		}
		if ((total_level >> TL_SHIFT) != slot.m_dest_total_level) total_level += slot.m_total_level_step;
		if (lfo && slot.m_tremolo) { sample = sample * amplitude_lfo_step(slot.m_amplitude_lfo); sample >>= TL_SHIFT; }
		// (the usual: held where it is)
		const int32_t gain = eg.m_state == state_t::DECAY2 && !eg.m_decay2_rate && !eg.m_reverb && eg.m_volume > 0 ?
			m_linear_to_exp_volume[eg.m_volume >> EG_SHIFT] : envelope_generator_update(slot);
		sample = (sample * gain) >> 10;
		out[0] += (left[vol] * sample) >> TL_SHIFT;
		out[1] += (right[vol] * sample) >> TL_SHIFT;
	}
	slot.m_offset = offset; slot.m_total_level = total_level; slot.m_prev_sample = prev;
}

//-------------------------------------------------
//  sound_stream_update - handle a stream update
"""))
edit('src/machine/m1audio.h', ('	bool tx_pending() const {', """	// Batched (the board on its own thread): run() only runs the processors, and finish(), at the end of
	// the frame, makes all its samples. The effects recording isn't kept up meanwhile.
	void set_batched(bool on) { m_batched = on; }
	void finish(std::vector<int16_t> &out);
	bool tx_pending() const {"""), ('	struct ym_glue;\n', """	struct ym_glue;
	struct slice { uint16_t pcm, ym, dsb, out; };      // what each run() owes
	std::vector<slice> m_slices;
	std::vector<int16_t> m_made[4];                    // the MultiPCMs' left and right
	std::vector<int32_t> m_ym_made;
	int m_owed[3] = {};                                // samples the chips are behind: the MultiPCMs, the YM
	bool m_batched = false, m_loops_new = true;
	void catch_up(int chip);
	void map_pcm();
"""))
edit('src/machine/m1audio.cpp', ('#include <stdexcept>\n', '#include <stdexcept>\n#include <utility>\n'), ('	int64_t timer[2] = { -1, -1 };\n', '	int64_t timer[2] = { -1, -1 };\n	m1audio *board = nullptr;\n'),
 ('				timer[t] = -1;\n', '				timer[t] = -1;\n				board->catch_up(2);\n'),
 ('	m_pcm1.start();\n', '	m_ym->board = this;\n	map_pcm();\n	m_pcm1.start();\n'),
 ('m1audio::~m1audio()', """// Where the MultiPCMs' samples are read from: the first megabyte, and the bank three times
void m1audio::map_pcm()
{
	auto at = [](const std::vector<uint8_t> &rom, uint32_t bank) { return (size_t(bank) + 1) << 20 <= rom.size() ? rom.data() + (size_t(bank) << 20) : nullptr; };
	for (int i = 0; i < 4; i++) { m_pcm1.page[i] = at(m_pcm1_rom, i ? m_bank1 : 0); m_pcm2.page[i] = at(m_pcm2_rom, i ? m_bank2 : 0); }
}

// A chip run up to now: before anything changes it
void m1audio::catch_up(int chip)
{
	const int n = std::exchange(m_owed[chip], 0);
	if (!n) return;
	if (chip == 2) {
		static_assert(sizeof(ymfm::ym3438::output_data) == 8);
		const size_t was = m_ym_made.size();
		m_ym_made.resize(was + size_t(n) * 2);
		m_ym->chip.generate(reinterpret_cast<ymfm::ym3438::output_data *>(&m_ym_made[was]), uint32_t(n));
		return;
	}
	auto &l = m_made[chip * 2], &r = m_made[chip * 2 + 1];
	const size_t was = l.size();
	l.resize(was + n); r.resize(was + n);
	(chip ? m_pcm2 : m_pcm1).generate(&l[was], &r[was], n);
}

// The mix of run(), below, for all the slices since the last time
void m1audio::finish(std::vector<int16_t> &out)
{
	for (int c = 0; c < 3; c++) catch_up(c);
	const double pstep = double(m_pcm1.sample_rate()) / OUT_RATE, ystep = m_ym->chip.sample_rate(uint32_t(YM_HZ)) / double(OUT_RATE), dstep = double(dsbz80::RATE) / OUT_RATE;
	struct reader
	{
		src_buf &b;
		double step;
		size_t from = 0, have;                 // the samples used up, and the ones made by this slice
		void take(int k, float &l, float &r) const
		{
			const size_t size = have - from;
			if (!size) { l = r = 0; return; }
			const double p = b.pos + step * k;
			size_t i = size_t(p);
			const float f = float(p - i);
			const size_t i1 = from + std::min(i + 1, size - 1);
			i = from + std::min(i, size - 1);
			l = b.l[i] + (b.l[i1] - b.l[i]) * f;
			r = b.r[i] + (b.r[i1] - b.r[i]) * f;
		}
		void consume(int k)
		{
			b.pos += step * k;
			size_t drop = b.pos >= 1 ? size_t(b.pos) : 0;
			drop = std::min(drop, have > from ? have - from - 1 : 0);
			from += drop;
			b.pos -= drop;
		}
		void end() { b.l.erase(b.l.begin(), b.l.begin() + from); b.r.erase(b.r.begin(), b.r.begin() + from); }
	};
	size_t dsb = m_dsb_buf.l.size();
	for (const slice &s : m_slices) dsb -= s.dsb;
	reader pcm{ m_pcm_buf, pstep, 0, m_pcm_buf.l.size() }, ym{ m_ym_buf, ystep, 0, m_ym_buf.l.size() }, mpeg{ m_dsb_buf, dstep, 0, dsb };
	for (size_t i = 0; i < m_made[0].size(); i++) {
		m_pcm_buf.l.push_back(0.5f * (m_music * m_made[0][i] + m_effects * m_made[2][i]));
		m_pcm_buf.r.push_back(0.5f * (m_music * m_made[1][i] + m_effects * m_made[3][i]));
	}
	for (size_t i = 0; i < m_ym_made.size(); i += 2) {
		m_ym_buf.l.push_back(0.30f * m_music * m_ym_made[i]);
		m_ym_buf.r.push_back(0.30f * m_music * m_ym_made[i + 1]);
	}
	for (const slice &s : m_slices) {
		pcm.have += s.pcm; ym.have += s.ym; mpeg.have += s.dsb;
		for (int k = 0; k < s.out; k++) {
			float pl, pr, yl, yr, dl = 0, dr = 0;
			pcm.take(k, pl, pr);
			ym.take(k, yl, yr);
			if (m_dsb) mpeg.take(k, dl, dr);
			out.push_back(int16_t(std::clamp(pl + yl + dl, -32768.0f, 32767.0f)));
			out.push_back(int16_t(std::clamp(pr + yr + dr, -32768.0f, 32767.0f)));
		}
		pcm.consume(s.out); ym.consume(s.out);
		if (m_dsb) mpeg.consume(s.out);
	}
	pcm.end(); ym.end();
	if (m_dsb) mpeg.end();
	m_slices.clear();
	for (auto &m : m_made) m.clear();
	m_ym_made.clear();
}

m1audio::~m1audio()"""),
 ('	m_bank1 = m_bank2 = 0;\n', '	m_bank1 = m_bank2 = 0;\n	map_pcm();\n	m_slices.clear(); m_ym_made.clear();\n	for (auto &m : m_made) m.clear();\n	std::fill(std::begin(m_owed), std::end(m_owed), 0);\n'),
 ('	m_loops.clear();\n', '	m_loops.clear();\n	m_loops_new = true;\n'),
 ('	static std::vector<uint32_t> watched;   // (the boards of linked cabinets take turns)\n', '	static std::vector<uint32_t> watched;   // (the boards of linked cabinets take turns)\n	static const m1audio *whose = nullptr;\n	static bool on = false;\n	if (whose == this && on == m_idle_skip && !m_loops_new) return;\n	whose = this; on = m_idle_skip; m_loops_new = false;\n'),
 ('		if (m_effects_router) m_effects_router->ram_written(a + 1, m_ram);\n', '		if (m_effects_router && !m_batched) m_effects_router->ram_written(a + 1, m_ram);\n'),
 ('		if (m_effects_router) m_effects_router->ram_written(a, m_ram);\n', '		if (m_effects_router && !m_batched) m_effects_router->ram_written(a, m_ram);\n'),
 ('	if (a == 0xc50000) { m_bank1 = v & 3; return; }\n	if (a == 0xc70000) { m_bank2 = v & 3; return; }\n', '	if (a == 0xc50000) { catch_up(0); m_bank1 = v & 3; map_pcm(); return; }\n	if (a == 0xc70000) { catch_up(1); m_bank2 = v & 3; map_pcm(); return; }\n'),
 ('{ if (a & 1) m_bank1 = v & 3; return; }', '{ if (a & 1) { catch_up(0); m_bank1 = v & 3; map_pcm(); } return; }'),
 ('{ if (a & 1) m_bank2 = v & 3; return; }', '{ if (a & 1) { catch_up(1); m_bank2 = v & 3; map_pcm(); } return; }'),
 ('{ m_pcm1.write((a >> 1) & 3, v); return; }', '{ catch_up(0); m_pcm1.write((a >> 1) & 3, v); return; }'),
 ('{ m_pcm2.write((a >> 1) & 3, v); return; }', '{ catch_up(1); m_pcm2.write((a >> 1) & 3, v); return; }'),
 ('{ m_ym->chip.write((a >> 1) & 3, v); return; }', '{ catch_up(2); m_ym->chip.write((a >> 1) & 3, v); return; }'),
 ('	m_ym_phase -= nym;\n', """	m_ym_phase -= nym;
	if (m_batched && !effects_out) {
		m_owed[0] += npcm; m_owed[1] += npcm;
		const int64_t clocks = int64_t(YM_HZ / ym_rate);
		for (int i = 0; i < nym; i++) { m_owed[2]++; m_ym->advance(clocks); }
		const size_t n0 = m_dsb_buf.l.size();
		if (m_dsb) {
			m_dsb->run(usec, m_dsb_buf.l, m_dsb_buf.r);
			for (size_t i = n0; i < m_dsb_buf.l.size(); i++) { m_dsb_buf.l[i] *= m_music; m_dsb_buf.r[i] *= m_music; }
		}
		m_out_phase += usec * OUT_RATE / 1e6;
		const int nout = int(m_out_phase);
		m_out_phase -= nout;
		m_slices.push_back({ uint16_t(npcm), uint16_t(nym), uint16_t(m_dsb_buf.l.size() - n0), uint16_t(nout) });
		return;
	}
"""))
# An FM channel at rest (its operators released and all the way down) stays as it is until a key
edit('third_party/ymfm/ymfm_fm.h', ('	// simple getters for debugging\n	envelope_state debug_eg_state()', """	// nothing to clock: silent, and the next key starts its phase again
	bool at_rest() const { return m_env_state == EG_RELEASE && m_env_attenuation == 0x3ff && !m_key_state && !m_ssg_inverted && !m_regs.op_ssg_eg_enable(m_opoffs); }

	// simple getters for debugging
	envelope_state debug_eg_state()"""), ('	// specific 2-operator and 4-operator output handlers\n', """	// after prepare()
	void rest(bool active)
	{
		m_resting = !active;
		for (auto *op : m_op) if (op != nullptr && !op->at_rest()) m_resting = false;
		if (m_resting) m_feedback[0] = m_feedback[1] = m_feedback_in;
	}
	bool resting() const { return m_resting; }
	bool m_resting = false;

	// specific 2-operator and 4-operator output handlers
"""))
edit('third_party/ymfm/ymfm_fm.ipp', ("""				if (m_channel[chnum]->prepare())
					m_active_channels |= 1 << chnum;
""", """			{
				const bool active = m_channel[chnum]->prepare();
				if (active)
					m_active_channels |= 1 << chnum;
				m_channel[chnum]->rest(active);
			}
"""), ('		if (bitfield(chanmask, chnum))\n			m_channel[chnum]->clock(m_env_counter, lfo_raw_pm);\n', '		if (bitfield(chanmask, chnum) && !m_channel[chnum]->resting())\n			m_channel[chnum]->clock(m_env_counter, lfo_raw_pm);\n'))
# A band's sides are followed as the whole picture's are, also past the band: some polygons turn back upwards
swap('src/machine/model1_video.cpp', '	if(y1 > view->y2)\n	{\n		return;\n	}\n\n	if (y2 <= view->y1)\n', 'void model1::fill_line(', """	const int top = view->band ? view->full_y1 : view->y1, bottom = view->band ? view->full_y2 : view->y2;
	if (y1 > bottom) return;
	if (y2 <= top) { *nx1 = x1 + (y2 - y1) * sl1; *nx2 = x2 + (y2 - y1) * sl2; return; }
	if (y2 > bottom) y2 = bottom + 1;
	if (y1 < top) { x1 += (top - y1) * sl1; x2 += (top - y1) * sl2; y1 = top; }
	if (x1 > x2 || (x1 == x2 && sl1 > sl2)) { std::swap(x1, x2); std::swap(sl1, sl2); std::swap(nx1, nx2); }
	const int rows = std::max(0, y2 - y1);
	*nx1 = x1 + rows * sl1;
	*nx2 = x2 + rows * sl2;
	if (y1 < view->y1) { x1 += (view->y1 - y1) * sl1; x2 += (view->y1 - y1) * sl2; y1 = view->y1; }
	for (y2 = std::min(y2, view->y2 + 1); y1 < y2; y1++, x1 += sl1, x2 += sl2) {
		const int xx1 = x1 >> FRAC_SHIFT, xx2 = x2 >> FRAC_SHIFT;
		if (xx1 > view->x2 && xx2 < view->x1) continue;
		if (color & MOIRE) draw_hline_moired(bitmap, std::max(xx1, view->x1), std::min(xx2, view->x2), y1, color);
		else draw_hline(bitmap, std::max(xx1, view->x1), std::min(xx2, view->x2), y1, color);
	}
}

""")
# The V60 writes these two the most, by far: the 3D coprocessor's queue and the display lists
edit('src/machine/model1.cpp', ('void model1::write32(uint32_t a, uint32_t v) { ', """void model1::write32(uint32_t a, uint32_t v)
{
	if (!(a & 3)) {
		if (a >= 0xd80000 && a < 0xda0000 && m_lle && lle_v60_w32(v)) return;
		if (a >= 0x600000 && a < 0x620000) {
			const int buffer = a >> 16 & 1;
			const uint32_t word = (a & 0xffff) >> 1;
			uint16_t *const list = buffer ? m_display_list1 : m_display_list0;
			m_list_written[buffer] = m_frame;
			list[word] = uint16_t(v);
			list_written(buffer, word);
			list[word + 1] = uint16_t(v >> 16);
			list_written(buffer, word + 1);
			return;
		}
	}
	"""), ('write16(a, uint16_t(v)); write16(a + 2, uint16_t(v >> 16)); }', 'write16(a, uint16_t(v)); write16(a + 2, uint16_t(v >> 16));\n}'))
edit('src/machine/model1.h', ('	void lle_v60_w(uint32_t a, uint16_t data, uint16_t mem_mask);\n', '	void lle_v60_w(uint32_t a, uint16_t data, uint16_t mem_mask);\n	bool lle_v60_w32(uint32_t v);                  // both halves of the queue\'s word\n'))
edit('src/machine/model1_tgp_lle.cpp', ('void model1::lle_v60_w(', """bool model1::lle_v60_w32(uint32_t v)
{
	tgp_lle &t = *m_lle;
	m_v60_copro_fifo_w = m_gameplay.copro_write ? m_gameplay.copro_write(m_maincpu.pc(), v) : v;
	t.fifo_in.push_back(m_v60_copro_fifo_w);
	t.diagnostics.input_written++;
	t.diagnostics.input_peak = std::max(t.diagnostics.input_peak, t.fifo_in.size());
	t.pending = true;
	return true;
}

void model1::lle_v60_w("""))
# Sorting a picture's polygons: with what to sort passed in, so that the picture's thread can (picture_async.inl)
vid = root/'src/machine/model1_video.cpp'
s = vid.read_text()
a = s.index('void model1::sort_quads() const'); b = s.index('void model1::unsort_quads() const')
part = s[a:b]
part = part.replace('void model1::sort_quads() const', 'void model1::sort_quads(quad_t *base, int count, quad_t **ind, std::vector<sort_item> *tmp) const')
part = part.replace('	const int count = m_quadpt - m_quadbase;\n', '', 1).replace('	const int count = int(m_quadpt - m_quadbase);\n', '', 1)
part = part.replace('void model1::order_object_parts() const', 'void model1::order_object_parts(int count, quad_t **ind) const').replace('order_object_parts();', 'order_object_parts(count, ind);')
part = part.replace('i < m_quadpt - m_quadbase;', 'i < count;').replace('m_quadind.get()', 'ind').replace('m_quadind[', 'ind[').replace('m_quadbase[', 'base[').replace('m_quadsort[', 'tmp[')
assert 'm_quad' not in part.replace('//', '')
s = s[:a] + part + s[b:]
old = '		sort_quads();\n		draw_quads(bitmap, cliprect);\n'
assert s.count(old) == 1
s = s.replace(old, '		if (!m_pic_rec) sort_quads();\n		m_note_sort = true;\n		draw_quads(bitmap, cliprect);\n		m_note_sort = false;\n')
old = '	unsort_quads();\n	draw_quads(bitmap, cliprect);\n'
assert s.count(old) == 1
s = s.replace(old, '	if (!m_pic_rec) unsort_quads();\n	draw_quads(bitmap, cliprect);\n')
vid.write_text(s, newline='\n')
edit('src/machine/model1.h', ('	void        sort_quads() const;\n	void        order_object_parts() const;\n', '	void        sort_quads(quad_t *base, int count, quad_t **ind, std::vector<sort_item> *tmp) const;\n	void        sort_quads() { sort_quads(m_quadbase, int(m_quadpt - m_quadbase), m_quadind.get(), m_quadsort); }\n	void        order_object_parts(int count, quad_t **ind) const;\n	bool        m_note_sort = false;                 // (the batch being noted is one to sort)\n'),
 ('	struct sort_item { uint32_t key, index; };       // (sort_quads: a quad\'s depth key and place, foreground in index\'s top bit)\n	mutable std::vector<sort_item> m_quadsort[2];\n', '	struct sort_item { uint32_t key, index; };       // (sort_quads: a quad\'s depth key and place, foreground in index\'s top bit)\n	std::vector<sort_item> m_quadsort[2];\n'),
 ('		size_t first = 0;\n		int count = 0;\n', '		size_t first = 0;\n		int count = 0;\n		quad_t *sort = nullptr;                       // BATCH: its quads, if they\'re still to be sorted\n'))

# The sky's place is worked out from the scroll itself, not from a note of where each pixel came from; and with the
# whole panorama to be put there, the layer under it isn't drawn (picture_async.inl)
edit('src/machine/s24tile.h', ('	bool split(int layer) const {', """	// Where pixel x, y of draw() with DRAW_OPAQUE comes from, as m_coord has it (~0: nowhere)
	uint32_t coord_at(int layer, int x, int y) const
	{
		const int l = layer >> 1;
		const uint16_t hscr = tile_ram[0x5000 + l], vscr = tile_ram[0x5004 + l];
		if (vscr & 0x8000) return ~0u;
		if (const uint16_t mode = tile_ram[0x5004 + (l & 2)] & 0x6000) {
			if (l & 1) return ~0u;
			const int hs = hscr & 0x8000 ? tile_ram[0x4000 + 0x200 * l + y] : hscr, back = -int(vscr);
			const bool first = mode == 0x2000 ? !(back & 0x200) != (y >= (back & 0x1ff)) : !(hs & 0x200) != (x >= (hs & 0x1ff));
			return uint32_t(l ^ first) << 18 | uint32_t(((y + vscr) & 511) * 512 + ((x - hs) & 511));
		}
		uint16_t m = tile_ram[(layer & 4 ? 0x6800 : 0x6000) + y * 4 + (x >> 7)];
		if (l & 1) m = ~m;
		if (m & (0x8000 >> ((x & 127) >> 3))) return ~0u;
		const int h = (-(hscr & 0x8000 ? tile_ram[0x4000 + 0x200 * l + y] : hscr)) & 0x1ff;
		return uint32_t(l) << 18 | uint32_t(((vscr + y) & 0x1ff) * 512 + ((h + x) & 511));
	}
	bool split(int layer) const {"""))
edit('src/machine/model1.h', ('	void find_sky();\n', """	void find_sky();
	bool m_sky_direct = false;                       // (m_tile_coord not made: asked of the tiles)
	uint32_t sky_coord(int x, int y) const { return m_sky_direct ? m_tiles.coord_at(4, x, y) : m_tile_coord[size_t(y) * m_tile_tmp.width() + m_ext + x]; }
"""), ('		uint64_t pen_sig = 0, pending_sig = 0;', '		uint64_t made_pens = ~0ull, made_chars = ~0ull;  // the revisions of both when its signature last matched\n		uint64_t pen_sig = 0, pending_sig = 0;'))
edit('src/machine/model1_sky.cpp',
 ('	const int tw = m_tile_tmp.width();\n	const uint32_t c0 = m_tile_coord[size_t(SCREEN_H / 2) * tw + m_ext];\n', '	const uint32_t c0 = sky_coord(0, SCREEN_H / 2);\n'),
 ('	for (sky_art &a : m_skies) {\n		std::unordered_map<int, int> votes;\n', '	uint64_t hashes[64];                             // (the columns\' identities, the same for skies as tall)\n	int hashed = 0;\n	for (sky_art &a : m_skies) {\n		if (a.rows != hashed) {\n			hashed = a.rows;\n			for (int t = 0; t < 64; t++) {\n				if (((t * 8 - tx0) & 511) > SCREEN_W - 8) continue;\n				uint16_t col[48];\n				for (int r = 0; r < a.rows; r++) col[r] = m_tiles.tile_r((m_video->sky_tile_map << 12) | ((m_video->sky_first_row + r) * 64 + t));\n				hashes[t] = column_hash(col, 1, a.rows);\n			}\n		}\n		std::unordered_map<int, int> votes;\n'),
 ("""			uint16_t col[48];
			for (int r = 0; r < a.rows; r++) col[r] = m_tiles.tile_r((m_video->sky_tile_map << 12) | ((m_video->sky_first_row + r) * 64 + t));
			auto it = a.unique.find(column_hash(col, 1, a.rows));
""", '			auto it = a.unique.find(hashes[t]);\n'),
 ('	uint64_t sig = 1469598103934665603ull;\n', '	if (a.made_pens == m_tile_palette_revision && a.made_chars == m_tiles.char_gen && !a.px.empty()) return true;\n	uint64_t sig = 1469598103934665603ull;\n'),
 ('	if (sig == a.pen_sig && !a.px.empty()) return true;\n', '	if (sig == a.pen_sig && !a.px.empty()) { a.made_pens = m_tile_palette_revision; a.made_chars = m_tiles.char_gen; return true; }\n'),
 (', out_w = bitmap.width(), tw = m_tile_tmp.width();\n	if (m_sky_scaled_for', ', out_w = bitmap.width();\n	if (m_sky_scaled_for'),
 ('		const uint32_t c = m_tile_coord[size_t(y) * tw + m_ext + SCREEN_W / 2];\n', '		const uint32_t c = sky_coord(SCREEN_W / 2, y);\n'),
 ('			if (m_tile_coord[size_t(ly) * tw + m_ext + SCREEN_W / 2] == ~0u) continue;', '			if (sky_coord(SCREEN_W / 2, ly) == ~0u) continue;'))
edit('src/machine/model1.cpp',
 ('			const bool spread = m_pic_rec && !sky && !extend_backdrops() && !repeat_tile_layer(layer);\n', '			const bool spread = m_pic_rec && (!sky || m_sky_direct) && !extend_backdrops() && !repeat_tile_layer(layer);\n'),
 ('			if (sky) {\n				m_tile_coord.assign(', '			if (sky && !m_sky_direct) {\n				m_tile_coord.assign('),
 ('		if ((m_l4_frame != m_frame && !unchanged) || m_l4_ext', """		m_sky_direct = sky && m_pic_rec;
		if (m_sky_direct) find_sky();
		if (m_sky_direct && m_sky_now && !slide_motion) m_l4_frame = ~0ull;      // (the panorama goes there: drawn if it's asked for again)
		else if ((m_l4_frame != m_frame && !unchanged) || m_l4_ext"""),
 ('		if (sky) find_sky();\n', '		if (sky && !m_sky_direct) find_sky();\n'),
 ('			m_sky_layer.fill(KEY);\n', '			parallel_rows(SCREEN_H, [&](int a, int b) { std::fill_n(&m_sky_layer.pix(a), size_t(b - a) * w, KEY); });\n'))

# The 3D's list walked on the picture's thread too (picture_async.inl). The machine's thread goes over it only to
# ask the game's own hooks about each object, which read its memory, and leaves a copy of all else the walk reads.
p = root / 'src/machine/model1_video.cpp'
s = p.read_text(encoding='utf-8')
def part(first, last, *pairs):             # edits between two places; a number after a pair: that many of them
    global s
    if s.count(first) != 1: sys.exit(f'part: {s.count(first)} of {first!r}')
    a = s.index(first); b = s.index(last, a); t = s[a:b]
    for old, new, *n in pairs:
        if t.count(old) != (n[0] if n else 1): sys.exit(f'part {first[:40]!r}: {t.count(old)} of {old[:70]!r}')
        t = t.replace(old, new)
    s = s[:a] + t + s[b:]
COLOURS = """	const uint16_t *const pens3 = m_walk == WALK_APART ? m_walk_pens.data() : m_paletteram16 + 0x1000;
	const uint16_t *const xlat = m_walk == WALK_APART ? m_walk_xlat.data() : m_color_xlat;
"""
part('void model1::push_object(', '\nint model1::push_direct(',
 ('	const bool foreground = std::find(', """	walk_object *known = nullptr;                    // (what the hooks said, in the walk apart)
	size_t asked = 0;
	if (m_walk == WALK_APART) {
		if (m_walk_object >= m_walk_objects.size()) return;
		known = &m_walk_objects[m_walk_object++];
	} else if (m_walk == WALK_ASK) { asked = m_walk_objects.size(); m_walk_objects.emplace_back(); }
""" + COLOURS + '	const bool foreground = std::find('),
 ("""	if (world && m_gameplay.object_parts)
		add_parts(m_gameplay.object_parts(owner, poly_adr));
	if (world && m_gameplay.object_visible && !m_gameplay.object_visible(owner, poly_adr)) {
		return;
	}
""", """	if (known) add_parts(known->parts);
	else if (world && m_gameplay.object_parts) {
		auto parts = m_gameplay.object_parts(owner, poly_adr);
		if (m_walk == WALK_ASK) m_walk_objects[asked].parts = parts;
		add_parts(parts);
	}
	if (known ? !known->visible : world && m_gameplay.object_visible && !m_gameplay.object_visible(owner, poly_adr)) {
		if (m_walk == WALK_ASK) m_walk_objects[asked].visible = false;
		return;
	}
"""),
 ('	if (m_gameplay.object_model) m_gameplay.object_model(owner, tex_adr, poly_adr, size);\n', """	if (known) { tex_adr = known->texture; poly_adr = known->polygon; size = known->size; }
	else if (m_gameplay.object_model) m_gameplay.object_model(owner, tex_adr, poly_adr, size);
	if (m_walk == WALK_ASK) { walk_object &o = m_walk_objects[asked]; o.texture = tex_adr; o.polygon = poly_adr; o.size = size; }
"""),
 ('	auto invalid = [&](const char *reason, uint32_t polygon) {\n', '	auto invalid = [&](const char *reason, uint32_t polygon) {\n		if (m_walk == WALK_ASK) return;                  // (the walk says it)\n'),
 ('			reason, (unsigned long long)m_frame, object_texture', '			reason, (unsigned long long)m_picture_frame, object_texture'),
 ('	if (m_gameplay.object && !m_probing) effect = m_gameplay.object(owner, tex_adr, poly_adr, size, poly_data);\n', """	if (known) effect = std::move(known->effect);
	else if (m_gameplay.object && !m_probing) effect = m_gameplay.object(owner, tex_adr, poly_adr, size, poly_data);
	if (m_walk == WALK_ASK) { m_walk_objects[asked].effect = std::move(effect); return; }
"""),
 ('m_paletteram16[0x1000 | ', 'pens3[', 2),
 ('(m_screen->frame_number() & 1)', '(m_walk == WALK_APART ? m_walk_odd : m_screen->frame_number() & 1)'),
 ('(m_color_xlat[', '(xlat[', 3))
part('int model1::push_direct(', '\n// Each point\'s group',
 ('	uint32_t tex_adr = readi(list_offset + 2);\n', COLOURS + '	uint32_t tex_adr = readi(list_offset + 2);\n'),
 ('m_paletteram16[0x1000 | ', 'pens3['),
 ('(m_color_xlat[', '(xlat[', 3),
 ('(m_palette->pen(0) & 0xffffff)', '((m_walk == WALK_APART ? m_walk_pen0 : uint32_t(m_palette->pen(0))) & 0xffffff)'))
part('void model1::draw_objects(', 'int model1::draw_direct(', ('	if (m_probing) {\n', '	if (m_walk == WALK_ASK) return;\n	if (m_probing) {\n'))
part('void model1::set_current_render_list()', '// The list to show',
 ('void model1::set_current_render_list()\n{\n', 'const uint16_t *model1::selected_list()\n{\n'),
 ('	m_display_list_current = m_listctl[0] & 0x40 ? m_display_list1 : m_display_list0;\n}\n', '	return m_listctl[0] & 0x40 ? m_display_list1 : m_display_list0;\n}\n\nvoid model1::set_current_render_list() { m_display_list_current = const_cast<uint16_t *>(selected_list()); }\n'))
part('void model1::tgp_render(', '\nvoid model1::tgp_scan()',
 ('	m_render_done = 1;\n	if (m_replaying || (m_listctl[1] & 0x1f) == 0x1f)\n', """	const bool shown = m_walk == WALK_APART ? m_walk_shown : m_replaying || (m_listctl[1] & 0x1f) == 0x1f;
	if (m_walk == WALK_ASK) m_walk_shown = shown;
	if (m_walk != WALK_APART) m_render_done = 1;
	if (shown)
"""),
 ('		else set_current_render_list();\n', '		else if (m_walk != WALK_APART) set_current_render_list();   // (there, the copy of it)\n'),
 ('		if (m_gameplay.render_begin && !m_probing) m_gameplay.render_begin();\n', '		const bool quiet = m_probing || m_walk == WALK_APART;\n		if (m_gameplay.render_begin && !quiet) m_gameplay.render_begin();\n'),
 ('scope{m_gameplay.render_end, m_probing};', 'scope{m_gameplay.render_end, quiet};'),
 ('			m_view->set_zoom(x * 4, y * 4);\n', '			if (m_walk == WALK_ASK) { m_view->zoomx = x * 4; m_view->zoomy = y * 4; }     // (a hook asks for it; put back after)\n			else m_view->set_zoom(x * 4, y * 4);\n'),
 ('				if (pass == RENDER_BELOW_HUD &&\n					!(m_regions.replay', '				if (pass == RENDER_BELOW_HUD && m_walk != WALK_ASK &&\n					!(m_regions.replay'),
 ('				m_view->set_viewport(xc + offset, yc, x1 + offset, x2 + offset, y1, y2);\n', '				if (m_walk != WALK_ASK) m_view->set_viewport(xc + offset, yc, x1 + offset, x2 + offset, y1, y2);\n'),
 ('i < len && !m_replaying; i++)', 'i < len && !m_replaying && m_walk != WALK_ASK; i++)', 2),
 ('				for (int i = 0; i < len; i++)\n', '				for (int i = 0; i < len && m_walk != WALK_ASK; i++)\n'),
 ('				m_view->spec_enable = BIT(', '				if (m_walk != WALK_ASK) m_view->spec_enable = BIT('),
 ('				m_view->set_light_direction(readf(list_offset + 2)', '				if (m_walk != WALK_ASK) m_view->set_light_direction(readf(list_offset + 2)'),
 ('					m_view->set_view_translation(x + hud', '					if (m_walk != WALK_ASK) m_view->set_view_translation(x + hud'),
 ("""				} else {
					const int buffer = m_display_list_current == m_display_list1 ? 1 : 0;
					if (!m_list_owner""", """				} else if (m_walk == WALK_APART) owner = m_walk_matrices[m_walk_matrix].owner;
				else {
					const int buffer = m_display_list_current == m_display_list1 ? 1 : 0;
					if (!m_list_owner"""),
 ('				if (pass == RENDER_BELOW_HUD) {\n					const std::vector<game::render_object> *extra = nullptr;\n', """				if (m_walk == WALK_ASK) {
					if (m_walk_matrix == m_walk_matrices.size()) m_walk_matrices.emplace_back();
					m_walk_matrices[m_walk_matrix].owner = owner;
					m_walk_matrices[m_walk_matrix].extra.clear();
				}
				if (pass == RENDER_BELOW_HUD) {
					const std::vector<game::render_object> *extra = nullptr;
"""),
 ("""					} else {
						const int buffer = m_display_list_current == m_display_list1 ? 1 : 0;
						if (auto it = m_list_extra[buffer].find(list_offset); it != m_list_extra[buffer].end()) extra = &it->second;
					}
""", """					} else if (m_walk == WALK_APART) extra = &m_walk_matrices[m_walk_matrix].extra;
					else {
						const int buffer = m_display_list_current == m_display_list1 ? 1 : 0;
						if (auto it = m_list_extra[buffer].find(list_offset); it != m_list_extra[buffer].end()) extra = &it->second;
						if (extra && m_walk == WALK_ASK) m_walk_matrices[m_walk_matrix].extra = *extra;
					}
"""),
 ('				list_offset += 26;\n', '				m_walk_matrix++;\n				list_offset += 26;\n'),
 ('	end:\n		draw_objects(bitmap, cliprect);\n', '	end:\n		if (m_walk == WALK_ASK) m_walk_words = std::max(m_walk_words, size_t(list_offset) + 2);\n		draw_objects(bitmap, cliprect);\n'))
part('int model1::skip_direct(', '// The objects in the list tgp_render',
 ('int model1::skip_direct(int list_offset) const\n{\n', 'int model1::skip_direct(int list_offset, const uint16_t *list)\n{\n'),
 ('readi(list_offset + 2)', '(list[(list_offset + 2) & 0x7fff] | uint32_t(list[(list_offset + 3) & 0x7fff]) << 16)'))
part('void model1::tgp_scan()', '\nvoid model1::video_start()',
 ('		set_current_render_list();\n', """		// (a list of its own: the walk apart may still be reading its copy, and what the uploads change)
		const uint16_t *const list = selected_list();
		const auto readi = [list](int adr) { return uint32_t(list[adr & 0x7fff] | list[(adr + 1) & 0x7fff] << 16); };
		const auto readi16 = [list](int adr) { return int16_t(list[adr & 0x7fff]); };
"""),
 ('skip_direct(list_offset)', 'skip_direct(list_offset, list)'),
 ('				case 4:\n				{\n', '				case 4:\n				{\n					finish_walk();\n'),
 ('				case 5:\n				{\n', '				case 5:\n				{\n					finish_walk();\n'),
 ('				case 6:\n				{\n', '				case 6:\n				{\n					finish_walk();\n'))
p.write_text(s, encoding='utf-8', newline='\n')
edit('src/machine/model1.h',
 ('	int skip_direct(int list_offset) const;\n', '	static int skip_direct(int list_offset, const uint16_t *list);\n	int skip_direct(int list_offset) const { return skip_direct(list_offset, m_display_list_current); }\n'),
 ('	void set_current_render_list();\n', '	void set_current_render_list();\n	const uint16_t *selected_list();\n'),
 ('	int m_frame_quads = 0, m_last_quads = 0;\n', '	int m_frame_quads = 0;\n	std::atomic<int> m_last_quads{0};               // (with the picture\'s thread, set by it: maybe the last picture\'s yet)\n'),
 ('		enum { FILL, LAYER, BATCH, ABOVE, ABOVE_END, SIDES } what = FILL;\n', '		enum { FILL, LAYER, BATCH, ABOVE, ABOVE_END, SIDES, WALK, WALK_ABOVE } what = FILL;   // (WALK: the 3D goes here)\n'),
 ('	std::unique_ptr<point_t[]> m_draw_pointdb;\n	std::unique_ptr<quad_t[]> m_draw_quaddb;\n	std::vector<picture_op> m_pic_3d, m_pic_above;\n', """	// The 3D's list, walked on the picture's thread: ASK, the machine's thread going over it first
	enum { WALK_LIVE, WALK_ASK, WALK_APART } m_walk = WALK_LIVE;
	struct walk_object { bool visible = true; uint32_t texture = 0, polygon = 0, size = 0; game::object_effects effect; std::vector<game::render_object> parts; };
	struct walk_matrix { uint32_t owner = 0; std::vector<game::render_object> extra; };
	std::vector<walk_object> m_walk_objects;      // in the order the walk meets them
	std::vector<walk_matrix> m_walk_matrices;
	size_t m_walk_object = 0, m_walk_matrix = 0, m_walk_words = 0;
	std::vector<uint16_t> m_walk_list, m_walk_pens, m_walk_xlat;       // copies, as the machine had them
	bool m_walk_shown = false, m_walk_odd = false, m_walk_pinned = false, m_xlat_changed = true;
	uint32_t m_walk_pen0 = 0;
	std::atomic<bool> m_walk_busy{false};
	void ask_3d(bitmap_rgb32 &bitmap, const rectangle &cliprect);
	void walk_3d();
	void finish_walk() { if (m_walk_busy) row_pool::get().help_while(m_walk_busy); }     // (before changing the 3D's memory)
"""),
 ('	void note_3d(bitmap_rgb32 &bitmap, const rectangle &cliprect);\n', ''))
edit('src/machine/model1.cpp',
 ('	if (!m_video || !m_video->pin_hud_edges || !m_ext || !m_wide_frame) return false;\n', '	if (m_walk == WALK_APART) return m_walk_pinned;\n	if (!m_video || !m_video->pin_hud_edges || !m_ext || !m_wide_frame) return false;\n'),
 ('{ combine(m_color_xlat[(a - 0x910000) >> 1]); return; }', '{ combine(m_color_xlat[(a - 0x910000) >> 1]); m_xlat_changed = true; return; }'),
 ('void model1::reset()\n{\n', 'void model1::reset()\n{\n	finish_picture();\n'),
 ('	if ((m_comm && !include_link) || m_ioboard2) return false;\n	saved.cpu', '	if ((m_comm && !include_link) || m_ioboard2) return false;\n	const_cast<model1 *>(this)->finish_picture();\n	saved.cpu'),
 ('	std::copy(saved.display_list0.begin()', '	finish_picture();\n	m_xlat_changed = true;\n	std::copy(saved.display_list0.begin()'),
 ('	if (m_pic_rec) note_3d(bitmap, cliprect);\n', '	if (m_pic_rec) ask_3d(bitmap, cliprect);\n'),
 ('		if (m_pic_rec) m_pic_ops.insert(m_pic_ops.end(), m_pic_3d.begin(), m_pic_3d.end());\n', '		if (m_pic_rec) { picture_op o; o.what = picture_op::WALK; if (!no_polys) m_pic_ops.push_back(o); }\n'),
 ('			m_pic_ops.insert(m_pic_ops.end(), m_pic_above.begin(), m_pic_above.end());\n', '			picture_op o; o.what = picture_op::WALK_ABOVE; m_pic_ops.push_back(o);\n'),
 ('	if (!released) m_last_quads = m_frame_quads;\n', '	if (!released && !m_pic_rec) m_last_quads = m_frame_quads;\n'))
# What's empty in the 2D layers isn't gone over: they are kept as pictures of a megabyte each, mostly of nothing, and
# the console reads memory at some 150 MB/s. The tile maps know which tiles hold something; from there on, each row of
# a layer says which of its 8-pixel cells may (cell_row), and clearing it, drawing it, looking for its ends, comparing
# it, enlarging it and putting it on (picture_fit.inl) go only there. The same pictures, bit by bit.
def edit_all(path, old, new, times):
    p = root / path
    s = p.read_text(encoding='utf-8')
    if s.count(old) != times: sys.exit(f'{path}: {s.count(old)} matches, not {times}, for {old[:70]!r}')
    p.write_text(s.replace(old, new), encoding='utf-8', newline='\n')
edit_all('src/machine/s24tile.h', 'draw_rect(layer, bitmap, mask, tpri, flags_in, win, ', 'draw_rect(coord, cells, layer, bitmap, mask, tpri, flags_in, win, ', 12)
edit_all('src/machine/s24tile.h', 'draw_scrolled(bitmap, ', 'draw_scrolled(coord, cells, bitmap, ', 5)
edit_all('src/machine/s24tile.h', 'draw_rect(0, bitmap, mask, 1, 0, 0, ', 'draw_rect(nullptr, nullptr, 0, bitmap, mask, 1, 0, 0, ', 2)
edit('src/machine/s24tile.h',
 ('class segas24_tile\n{\n', '''// The 8-pixel cells of a layer's row (up to 1024 across) that may hold something; everywhere else it's KEY
struct cell_row
{
	uint64_t b[2]{};
	void add(int x, int n) { for (int c = x >> 3, z = (x + n - 1) >> 3; c <= z; c++) b[c >> 6] |= 1ull << (c & 63); }
	bool none() const { return !(b[0] | b[1]); }
	bool any(int x, int n) const { cell_row o; if (n > 0) o.add(x, n); return meets(o); }
	bool meets(const cell_row &o) const { return (b[0] & o.b[0]) | (b[1] & o.b[1]); }
	void join(const cell_row &o) { b[0] |= o.b[0]; b[1] |= o.b[1]; }
	// f(from, to) for every stretch of them, in pixels, no further than width
	template <class F> void runs(int width, F f) const
	{
		for (int c = 0; c < 128;) {
			uint64_t rest = b[c >> 6] >> (c & 63);
			if (!rest) { c = (c | 63) + 1; continue; }
			c += __builtin_ctzll(rest);
			int z = c;
			while (z < 128 && b[z >> 6] >> (z & 63) & 1) z++;
			if (c * 8 >= width) return;
			f(c * 8, z * 8 < width ? z * 8 : width);
			c = z;
		}
	}
};

class segas24_tile
{
'''),
 ('		uint16_t tpri = layer & 1;\n		layer >>= 1;\n', '		uint16_t tpri = layer & 1;\n		layer >>= 1;\n		uint32_t *const coord = m_coord;\n		cell_row *const cells = m_cells;\n'),
 # the maps' tiles with something of each of the two priorities
 ('	std::vector<uint8_t> flags[4];\n', '	std::vector<uint8_t> flags[4];\n	uint64_t m_occupied[4][2][64]{};            // (map, priority, row of tiles: a bit a tile)\n'),
 ('		uint8_t *fm = flags[l].data();\n', '		uint8_t *fm = flags[l].data();\n		bool some = false;\n'),
 ('				fm[base + x] = p && !m_hidden_entries[e] ? uint8_t(0x10 | cat) : 0;\n			}\n		}\n', '''				fm[base + x] = p && !m_hidden_entries[e] ? uint8_t(0x10 | cat) : 0;
				some |= fm[base + x] != 0;
			}
		}
		for (int c = 0; c < 2; c++) {
			uint64_t &o = m_occupied[l][c][ty];
			o = (o & ~(1ull << tx)) | uint64_t(some && c == cat) << tx;
		}
'''),
 ('	static inline thread_local uint32_t *m_coord = nullptr;\n', '''	static inline thread_local uint32_t *m_coord = nullptr;
	// When set (a layer's rows), draw() and draw_wide() note the cells they draw something in
	static inline thread_local cell_row *m_cells = nullptr;
'''),
 ('	void draw_scrolled(bitmap_rgb32 &bm, ', '''	// Pixels from..from+count of a map's row (src, srct: its start) that have the priority wanted, to dst (at x = at of
	// the row `cells`): the tiles with none aren't looked at
	void put_run(uint32_t *dst, int at, cell_row *cells, const uint16_t *src, const uint8_t *srct, int from, int count, uint64_t occupied, uint8_t want, uint32_t *coord, uint32_t place) const
	{
		const uint32_t *const pens = m_pens;
		for (int x = 0; x < count;) {
			int c = (from + x) >> 3;
			const uint64_t rest = c < 64 ? occupied >> c : 0;
			if (!rest) return;
			if (!(rest & 1)) { x = (c + __builtin_ctzll(rest)) * 8 - from; continue; }
			while (c < 64 && occupied >> c & 1) c++;
			const int end = c * 8 - from < count ? c * 8 - from : count;
			if (cells) cells->add(at + x, end - x);
			if (coord) { for (; x < end; x++) if (srct[from + x] == want) { dst[x] = pens[src[from + x] & 0x1fff]; coord[x] = place + from + x; } }
			else for (; x < end; x++) if (srct[from + x] == want) dst[x] = pens[src[from + x] & 0x1fff];
		}
	}
	void draw_scrolled(uint32_t *coord, cell_row *cells, bitmap_rgb32 &bm, '''),
 ('''		uint32_t *const coord = m_coord;
		const uint32_t *const pens = m_pens;
		const bool opaque = fl & DRAW_OPAQUE;
		for (int y = std::max(c.min_y, 0); y <= std::min({c.max_y, 383, bm.height() - 1}); y++) {
			const size_t row = size_t((y + scrolly) & 511) * 512;
''', '''		const uint32_t *const pens = m_pens;
		const bool opaque = fl & DRAW_OPAQUE;
		for (int y = std::max(c.min_y, 0); y <= std::min({c.max_y, 383, bm.height() - 1}); y++) {
			const size_t row = size_t((y + scrolly) & 511) * 512;
			const uint64_t occupied = m_occupied[l][want & 1][row >> 12];
			if (!opaque && !occupied) continue;
'''),
 ('''				if (opaque) for (int k = 0; k < n; k++) dst[k] = pens[src[k] & 0x1fff];
				else for (int k = 0; k < n; k++) if (srct[k] == want) dst[k] = pens[src[k] & 0x1fff];
				if (coord) {
					uint32_t *const out = coord + size_t(y) * bm.width() + x + m_ox;
					for (int k = 0; k < n; k++) if (opaque || srct[k] == want) out[k] = uint32_t(l) << 18 | uint32_t(row + from + k);
				}
''', '''				uint32_t *const out = coord ? coord + size_t(y) * bm.width() + x + m_ox : nullptr;
				if (!opaque) put_run(dst, x + m_ox, cells ? cells + y : nullptr, src - from, srct - from, from, n, occupied, want, out, uint32_t(l) << 18 | uint32_t(row));
				else {
					for (int k = 0; k < n;) {
						__builtin_prefetch(src + k + 64);
						for (const int e = std::min(n, k + 16); k < e; k++) dst[k] = pens[src[k] & 0x1fff];
					}
					if (out) for (int k = 0; k < n; k++) out[k] = uint32_t(l) << 18 | uint32_t(row + from + k);
				}
'''),
 ('	void draw_rect(int l, bitmap_rgb32 &dm, ', '	void draw_rect(uint32_t *coord, cell_row *cells, int l, bitmap_rgb32 &dm, '),
 ('''			const uint16_t *src = &pix[l][size_t((sy + y) & 511) * 512 + sx];
			const uint8_t *srct = &flags[l][size_t((sy + y) & 511) * 512 + sx];
''', '''			const size_t row = size_t((sy + y) & 511) * 512;
			const uint64_t occupied = m_occupied[l][tpri & 1][row >> 12];
			if (!opaque && !occupied) continue;
			const uint16_t *src = &pix[l][row + sx];
			const uint8_t *srct = &flags[l][row + sx];
'''),
 ('			uint32_t *crd = m_coord ? m_coord + size_t(dy) * dm.width() + dst_x + m_ox : nullptr;\n', '			uint32_t *crd = coord ? coord + size_t(dy) * dm.width() + dst_x + m_ox : nullptr;\n			int at = dst_x + m_ox, from = sx;\n'),
 ('''						if (crd) {
							const uint32_t coord = uint32_t(l) << 18 | uint32_t(src - pixels);
''', '''						if (!opaque) put_run(dst, at, cells ? cells + dy : nullptr, src - from, srct - from, from, count, occupied, uint8_t(tpri), crd, uint32_t(l) << 18 | uint32_t(row));
						else if (crd) {
							const uint32_t coord = uint32_t(l) << 18 | uint32_t(src - pixels);
'''),
 ('''						} else if (opaque) {
							for (int x = 0; x < count; x++) dst[x] = m_pens[src[x] & 0x1fff];
						} else {
							for (int x = 0; x < count; x++)
								if (srct[x] == tpri) dst[x] = m_pens[src[x] & 0x1fff];
						}
''', '''						} else for (int x = 0; x < count; x++) dst[x] = m_pens[src[x] & 0x1fff];
'''),
 ('					src += count; srct += count; dst += count;\n', '					src += count; srct += count; dst += count; at += count; from += count;\n'),
 ('				if (!(m & (0x8000 >> ((x & 127) >> 3)))) for (int k = 0; k < n; k++) d[x + k] = m_pens[from[i + k] & 0x1fff];\n', '''				if (!(m & (0x8000 >> ((x & 127) >> 3)))) for (int k = 0; k < n;) {
					__builtin_prefetch(from + i + k + 64);
					for (const int e = std::min(n, k + 16); k < e; k++) d[x + k] = m_pens[from[i + k] & 0x1fff];
				}
'''),
 # sides: only what's beyond the arcade's columns
 ('''				   const float *slide_rows = nullptr)
	{
		uint16_t hscr = tile_ram[0x5000 + (layer >> 1)];
''', '''				   const float *slide_rows = nullptr, bool sides = false)
	{
		uint16_t hscr = tile_ram[0x5000 + (layer >> 1)];
'''),
 ('ext, slide_distance, slide_rows); return; }\n', 'ext, slide_distance, slide_rows, sides); return; }\n'),
 ('		uint32_t *const coord = m_coord;\n		const uint32_t *const pens = m_pens;\n		const bool opaque = flags_in & DRAW_OPAQUE;\n		for (int y = 0; y < 384; y++) {\n', '		uint32_t *const coord = m_coord;\n		cell_row *const cells = m_cells;\n		const uint32_t *const pens = m_pens;\n		const bool opaque = flags_in & DRAW_OPAQUE;\n		for (int y = 0; y < 384; y++) {\n'),
 ('			uint32_t *dst = &bitmap.pix(y, m_ox - ext);\n			for (int x = -ext; x < 496 + ext;) {\n', '''			const uint64_t occupied = m_occupied[l][tpri & 1][sy >> 3];
			if (!opaque && !occupied) continue;
			uint32_t *dst = &bitmap.pix(y, m_ox - ext);
			for (int x = -ext; x < 496 + ext;) {
				if (sides && x == 0) { x = 496; dst += 496; continue; }
'''),
 ('''					if (opaque) for (int k = 0; k < n; k++) dst[k] = pens[from[k] & 0x1fff];
					else for (int k = 0; k < n; k++) if (fromt[k] == tpri) dst[k] = pens[from[k] & 0x1fff];
					if (coord) {
						uint32_t *const out = coord + size_t(y) * bitmap.width() + m_ox + x;
						for (int k = 0; k < n; k++) if (opaque || fromt[k] == tpri) out[k] = uint32_t(l) << 18 | uint32_t(sy * 512 + i + k);
					}
''', '''					uint32_t *const out = coord ? coord + size_t(y) * bitmap.width() + m_ox + x : nullptr;
					if (!opaque) put_run(dst, m_ox + x, cells ? cells + y : nullptr, src, srct, i, n, occupied, tpri, out, uint32_t(l) << 18 | uint32_t(sy * 512));
					else {
						for (int k = 0; k < n; k++) dst[k] = pens[from[k] & 0x1fff];
						if (out) for (int k = 0; k < n; k++) out[k] = uint32_t(l) << 18 | uint32_t(sy * 512 + i + k);
					}
'''),
 ('''						 const float *slide_rows = nullptr)
	{
		if (l & 1) return;
''', '''						 const float *slide_rows = nullptr, bool sides = false)
	{
		if (l & 1) return;
		cell_row *const cells = m_cells;
'''),
 ('				// A sliding overlay is one copy of the artwork, not a repeating panorama.\n', '				if (sides && x == 0) { x = 496; dst += 496; }\n				// A sliding overlay is one copy of the artwork, not a repeating panorama.\n'),
 ('''				if (flags[m][i] == want || (flags_in & DRAW_OPAQUE))
					*dst = m_pens[pix[m][i] & 0x1fff];
''', '''				if (flags_in & DRAW_OPAQUE) *dst = m_pens[pix[m][i] & 0x1fff];
				else if (m_occupied[m][want & 1][row >> 12] >> ((i & 511) >> 3) & 1 && flags[m][i] == want) {
					*dst = m_pens[pix[m][i] & 0x1fff];
					if (cells) cells[y].add(m_ox + x, 1);
				}
'''))
edit('src/machine/model1.h',
 ('class model1 : public v60_bus\n', 'struct model1_fit_group { int base; uint8_t a[16], b[16], share[16]; };\nclass model1 : public v60_bus\n'),
 ('struct layer_cache { uint64_t frame = ~0ull;', 'struct layer_cache { std::vector<cell_row> cells;       // (a layer over others: where each row may hold something)\n		uint64_t frame = ~0ull;'),
 ('	void pin_hud_tiles(bitmap_rgb32 &pixels, int layer, hud_plan *plan = nullptr) const;\n', '	void pin_hud_tiles(bitmap_rgb32 &pixels, int layer, hud_plan *plan = nullptr, cell_row *cells = nullptr) const;\n'),
 ('	void clip_scrolling_sides(bitmap_rgb32 &pixels, int layer, int flags);\n', '	void clip_scrolling_sides(bitmap_rgb32 &pixels, int layer, int flags, const cell_row *cells = nullptr);\n'),
 ('		const layer_cache *cache = nullptr;\n', '		const layer_cache *cache = nullptr;\n		const cell_row *cells = nullptr;              // LAYER: where each row may hold something (none: anywhere)\n'),
 ('std::vector<uint32_t> was, wide; std::vector<int16_t> x0, x1; };\n', """bool kept = false, anew = false; std::vector<uint32_t> was, wide;
		std::vector<cell_row> cells;                  // was: where it may hold something
		std::vector<uint64_t> some, whole; };         // wide: the stretches of 16 with something, and with nothing to see through
	std::vector<cell_row> m_fit_from;             // the layer's cells each stretch of 16 is made from
	std::vector<const picture_op *> m_fit_over;   // the layers noted that may hide what's under them
	uint64_t fit_hidden(const picture_op &o, int y) const;
"""),
 ('	uint64_t take_walk_us() { return m_walk_us.exchange(0); }                  // its part preparing the 3D\n', '''	uint64_t take_walk_us() { return m_walk_us.exchange(0); }                  // its part preparing the 3D
	enum { PART_SORT, PART_LAYERS, PART_PUT, PART_POLYGONS, PART_ABOVE, PART_OUT, PARTS };   // what it goes in, all threads together
	uint64_t take_part_us(int part) { return m_part_us[part].exchange(0); }
'''),
 ('	std::atomic<uint64_t> m_pic_us{0}, m_walk_us{0};\n', '	std::atomic<uint64_t> m_pic_us{0}, m_walk_us{0}, m_part_us[PARTS]{};\n'),
 ('	struct fit_group { int base; uint8_t a[16], b[16], share[16]; };\n', '	using fit_group = model1_fit_group;\n'),
 ('	void fit_put(bitmap_rgb32 &bitmap, const picture_op &o, int y);\n', '	void fit_put(bitmap_rgb32 &bitmap, const picture_op &o, int y, uint64_t hidden);\n'))
edit('src/machine/model1.cpp',
 ('model1::layer_cache &model1::cached_layer(int layer, int flags)\n{\n', '''// The same, looking only at the row's cells (up to them the outer ones are left out, if they hold nothing)
static void scan_layer_cells(const bitmap_rgb32 &px, int y, cell_row &cells, int16_t &x0, int16_t &x1)
{
	constexpr uint32_t KEY = 0xff000000;
	const uint32_t *const r = &px.pix(y);
	const int tw = px.width();
	x0 = x1 = 0;
	int a = -1;
	for (int w = 0; w < 2 && a < 0; w++)
		while (cells.b[w] && a < 0) {
			const int c = __builtin_ctzll(cells.b[w]), from = (w * 64 + c) * 8;
			for (int x = from; x < std::min(from + 8, tw) && a < 0; x++) if (r[x] != KEY) a = x;
			if (a < 0) cells.b[w] &= cells.b[w] - 1;
		}
	if (a < 0) return;
	for (int w = 1; w >= 0; w--)
		while (cells.b[w]) {
			const int c = 63 - __builtin_clzll(cells.b[w]), from = (w * 64 + c) * 8;
			for (int x = std::min(from + 8, tw) - 1; x >= from; x--) if (r[x] != KEY) { x0 = int16_t(a); x1 = int16_t(x + 1); return; }
			cells.b[w] &= ~(1ull << c);
		}
}

model1::layer_cache &model1::cached_layer(int layer, int flags)
{
'''),
 ('''		if (c.px.width() != tw) {
			c.px.allocate(tw, SCREEN_H);
			c.px.fill(KEY);
		} else if (m_video''', '''		const bool tracked = tw <= 1024 && !(flags & segas24_tile::DRAW_OPAQUE);
		if (c.px.width() != tw) {
			c.px.allocate(tw, SCREEN_H);
			c.px.fill(KEY);
		} else if (!c.cells.empty()) {
			for (int y = 0; y < SCREEN_H; y++) c.cells[y].runs(tw, [&](int a, int b) { std::fill_n(&c.px.pix(y, a), b - a, KEY); });
		} else if (m_video'''),
 ('		if (!m_layers_together) m_tiles.m_ox = m_ext;     // (else set for them all)\n', '''		if (tracked) c.cells.assign(SCREEN_H, {}); else c.cells.clear();
		cell_row *const cells = tracked ? c.cells.data() : nullptr;
		if (!m_layers_together) m_tiles.m_ox = m_ext;     // (else set for them all)
'''),
 ('			android_frame_trace draw(layer == 1 ? "M1 layer 1 tile drawing" : nullptr);\n', '			android_frame_trace draw(layer == 1 ? "M1 layer 1 tile drawing" : nullptr);\n			segas24_tile::m_cells = cells;\n'),
 ('''				segas24_tile::m_coord = nullptr;
			}
		}
''', '''				segas24_tile::m_coord = nullptr;
			}
			segas24_tile::m_cells = nullptr;
		}
'''),
 ('		pin_hud_tiles(c.px, layer, plan);\n', '		pin_hud_tiles(c.px, layer, plan, cells);\n'),
 ('''			m_gameplay.layer_sides(layer, &c.px.pix(0), tw, SCREEN_H, m_ext));
		clip_scrolling_sides(c.px, layer, flags);
''', '''			m_gameplay.layer_sides(layer, &c.px.pix(0), tw, SCREEN_H, m_ext));
		if (cells && c.sides && !sliding && !repeating)             // (the game's own, there)
			for (int y = 0; y < SCREEN_H; y++) { cells[y].add(0, m_ext); cells[y].add(m_ext + SCREEN_W, tw - m_ext - SCREEN_W); }
		clip_scrolling_sides(c.px, layer, flags, cells);
'''),
 ('			for (int y = 0; y < SCREEN_H; y++) scan_layer_row(c.px, y, c.x0[y], c.x1[y]);\n', '''			for (int y = 0; y < SCREEN_H; y++)
				if (cells) scan_layer_cells(c.px, y, cells[y], c.x0[y], c.x1[y]);
				else scan_layer_row(c.px, y, c.x0[y], c.x1[y]);
'''),
 ('		const uint32_t *src = &c.px.pix(y);\n		if (!extend_tile_row(layer, y) || src[m_ext]', '		const uint32_t *src = &c.px.pix(y);\n		if (!c.cells.empty() && !(c.cells[y].any(m_ext, 1) && c.cells[y].any(m_ext + SCREEN_W - 1, 1))) continue;\n		if (!extend_tile_row(layer, y) || src[m_ext]'),
 ('			for (int y = y0; y < y1; y++) { c.x0[y] = 0; c.x1[y] = int16_t(tw); }\n', '			for (int y = y0; y < y1; y++) { c.x0[y] = 0; c.x1[y] = int16_t(tw); if (!c.cells.empty()) c.cells[y].add(0, tw); }\n'),
 # the HUD's groups moved to the screen's edges: only the cells moved are copied
 ('void model1::pin_hud_tiles(bitmap_rgb32 &pixels, int layer, hud_plan *plan) const\n', 'void model1::pin_hud_tiles(bitmap_rgb32 &pixels, int layer, hud_plan *plan, cell_row *cells) const\n'),
 ('				const size_t tag = hud_cell(pixels, cx, cy, map_row, scroll);\n', '''				bool some = !cells;
				for (int row = cy * 8; row < (cy + 1) * 8 && !some; row++) some = cells[row].any(m_ext + cx * 8, 8);
				const size_t tag = some ? hud_cell(pixels, cx, cy, map_row, scroll) : 0;
'''),
 ('	const int first_y = first_row * 8;\n', ''),
 ('''		// Freeze the source before the first move; later groups can overlap moved pixels.
		if (source.empty()) {
			source.reserve(size_t(SCREEN_H - first_y) * SCREEN_W);
			for (int y = first_y; y < SCREEN_H; y++) {
				const uint32_t *row = &pixels.pix(y, m_ext);
				source.insert(source.end(), row, row + SCREEN_W);
			}
		}
		for (int part : group)
			for (int y = (part / COLS) * 8; y < (part / COLS + 1) * 8; y++)
				for (int x = (part % COLS) * 8; x < (part % COLS + 1) * 8; x++) {
					const uint32_t value = source[size_t(y - first_y) * SCREEN_W + x];
					if (value != KEY) pixels.pix(y, m_ext + x) = KEY;
				}
''', '''		// (nothing is drawn until all are taken: each cell is still as it was)
		for (int part : group)
			for (int y = (part / COLS) * 8; y < (part / COLS + 1) * 8; y++) {
				uint32_t *const row = &pixels.pix(y, m_ext + (part % COLS) * 8);
				source.insert(source.end(), row, row + 8);
				std::fill_n(row, 8, KEY);
			}
'''),
 ('''	for (const auto &[part, offset] : moved)
		for (int y = (part / COLS) * 8; y < (part / COLS + 1) * 8; y++)
			for (int x = (part % COLS) * 8; x < (part % COLS + 1) * 8; x++) {
				const uint32_t value = source[size_t(y - first_y) * SCREEN_W + x];
				if (value != KEY) pixels.pix(y, m_ext + x + offset) = value;
			}
''', '''	const uint32_t *from = source.data();
	for (const auto &[part, offset] : moved)
		for (int y = (part / COLS) * 8; y < (part / COLS + 1) * 8; y++, from += 8) {
			const int x = m_ext + (part % COLS) * 8 + offset;
			for (int k = 0; k < 8; k++) if (from[k] != KEY) pixels.pix(y, x + k) = from[k];
			if (cells) cells[y].add(x, 8);
		}
'''),
 ('void model1::clip_scrolling_sides(bitmap_rgb32 &pixels, int layer, int flags)\n', 'void model1::clip_scrolling_sides(bitmap_rgb32 &pixels, int layer, int flags, const cell_row *cells)\n'),
 ('		if (!extend_tile_row(layer, y)) {\n', '		if (!extend_tile_row(layer, y) && (!cells || cells[y].any(0, m_ext) || cells[y].any(m_ext + SCREEN_W, pixels.width() - m_ext - SCREEN_W))) {\n'),
 # a backdrop's colour: whether one has 99% of the pixels
 ('''			const uint32_t *row = &pixels.pix(y);
			for (int x = x0; x < x1; x++) {
				if (row[x] == candidate) {
					if (++matches >= required) return true;
				} else if (++misses > total - required) return false;
			}
''', '''			const int n = count_pixels(&pixels.pix(y, x0), x1 - x0, candidate);
			matches += n; misses += x1 - x0 - n;
			if (matches >= required) return true;
			if (misses > total - required) return false;
'''),
 ('	int balance = 0;\n	for (int y = 0; y < SCREEN_H; y++) {\n', '''	// (So much of one that it also has most of any rows twice as many as the pixels it may lack.)
	int balance = 0;
	for (int y = 0; y < SCREEN_H && y * (x1 - x0) <= 2 * (total - required); y++) {
'''),
 ('std::optional<uint32_t> model1::backdrop_colour(', '''#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
static int count_pixels(const uint32_t *p, int n, uint32_t colour)
{
	int count = 0, x = 0;
#ifdef __ARM_NEON
	const uint32x4_t c = vdupq_n_u32(colour);
	uint32x4_t sum = vdupq_n_u32(0);
	for (; x + 8 <= n; x += 8) {
		__builtin_prefetch(p + x + 32);
		sum = vsubq_u32(vsubq_u32(sum, vceqq_u32(vld1q_u32(p + x), c)), vceqq_u32(vld1q_u32(p + x + 4), c));
	}
	const uint32x2_t s = vadd_u32(vget_low_u32(sum), vget_high_u32(sum));
	count = int(vget_lane_u32(vpadd_u32(s, s), 0));
#endif
	for (; x < n; x++) count += p[x] == colour;
	return count;
}

std::optional<uint32_t> model1::backdrop_colour('''),
 ('			m_wrap_tmp.fill(KEY);\n', '			for (int y = 0; y < SCREEN_H; y++) { std::fill_n(&m_wrap_tmp.pix(y), m_ext, KEY); std::fill(&m_wrap_tmp.pix(y, m_ext + SCREEN_W), &m_wrap_tmp.pix(y) + m_wrap_tmp.width(), KEY); }\n'),
 ('			m_tiles.draw_wide(m_wrap_tmp, layer, flags, m_ext);\n', '			m_tiles.draw_wide(m_wrap_tmp, layer, flags, m_ext, 0, nullptr, true);     // (its sides: all that\'s looked at)\n'),
 ('				m_tiles.draw(m_tile_tmp, rows, layer, 0, flags);\n			});\n', '				m_tiles.draw(m_tile_tmp, rows, layer, 0, flags);\n			}, 16);\n'),
 ('			o.src = tmp; o.x0s = rx0; o.x1s = rx1;\n', '			o.src = tmp; o.x0s = rx0; o.x1s = rx1;\n			o.cells = cache && !cache->cells.empty() ? cache->cells.data() : nullptr;\n'))
edit('src/games/netmerc/netmerc.cpp', ('			if (!std::equal(row + first + PERIOD, row + last, row + first)) continue;\n', '''			// (starting with nothing, the pattern could only be nothing: the sides have that already)
			if (std::all_of(row + first, row + first + PERIOD, [](uint32_t c) { return c == 0xff000000; })) continue;
			if (!std::equal(row + first + PERIOD, row + last, row + first)) continue;
'''))

# The opaque layers behind it all (a starfield that moves with every picture) aren't kept as images at all: where
# each of their rows comes from is noted (backdrop_plan), and whoever draws some rows of the picture makes them as
# it goes, in its own cache (picture_fit.inl). A tile of a single pen isn't even read.
edit('src/machine/s24tile.h',
 ('	uint64_t m_occupied[4][2][64]{};', """	tile_row m_tile_rows[4][64]{};
	uint64_t m_occupied[4][2][64]{};"""),
 ('		bool some = false;\n', '		bool some = false, same = true;\n'),
 ('			const size_t base = size_t(ty * 8 + y) * 512 + tx * 8;\n', '			const size_t base = size_t(ty * 8 + y) * 512 + tx * 8;\n			same &= row == (c[0] & 0xfu) * 0x11111111u;\n'),
 ('		for (int c = 0; c < 2; c++) {\n			uint64_t &o', '		tile_row &tiles = m_tile_rows[l][ty];\n		tiles.solid[tx] = same ? pm[size_t(ty) * 8 * 512 + tx * 8] : uint16_t(0xffff);\n		tiles.plain &= ~(1ull << tx);\n		if (same && !tiles.plain) tiles.pen = tiles.solid[tx];\n		if (same && tiles.solid[tx] == tiles.pen) tiles.plain |= 1ull << tx;\n		for (int c = 0; c < 2; c++) {\n			uint64_t &o'),
 ('	bool split(int layer) const {', """	// A map's row of tiles: each one's only pen (or 0xffff), and which of them have the pen `pen`
	struct tile_row { uint64_t plain = 0; uint16_t pen = 0xffff, solid[64]; };
	// n pixels of a row from x on: a map's row from its column i on, or colours, or one colour
	struct row_piece { int16_t x, n, i; const uint16_t *pens; const tile_row *tiles; const uint32_t *rgb; uint32_t colour; };
	// Row y of draw() with DRAW_OPAQUE between the columns x0 and x1, as pieces: beyond the arcade's 496, as draw_wide()
	template <class F> void opaque_row(int layer, int y, int x0, int x1, F f) const
	{
		const int l = layer >> 1;
		const uint16_t hscr = tile_ram[0x5000 + l], vscr = tile_ram[0x5004 + l];
		if (vscr & 0x8000) return;
		const int hs = (hscr & 0x8000 ? tile_ram[0x4000 + 0x200 * l + y] : hscr) & 0x3ff, sy = (vscr + y) & 511;
		auto put = [&](int x, int n, int map, int i) { f(row_piece{ int16_t(x), int16_t(n), int16_t(i), &pix[map][size_t(sy) * 512], &m_tile_rows[map][sy >> 3], nullptr, 0 }); };
		if (const uint16_t mode = tile_ram[0x5004 + (l & 2)] & 0x6000) {
			if (l & 1) return;
			const int back = -int(vscr);
			const bool first = mode == 0x2000 ? !(back & 0x200) != (y >= (back & 0x1ff)) : !(hs & 0x200);
			for (int x = x0; x < x1;) {
				const int i = (x - hs) & 511, n = std::min(x1 - x, 512 - i);
				put(x, n, l ^ int(mode == 0x2000 ? first : first != (((x - (hs & 511)) & 1023) < 512)), i);
				x += n;
			}
			return;
		}
		const uint16_t *const mask = &tile_ram[(layer & 4 ? 0x6800 : 0x6000) + y * 4];
		for (int x = x0; x < x1;) {
			const int mx = std::clamp(x, 0, 495), i = (x - hs) & 511;
			uint16_t m = mask[mx >> 7];
			if (l & 1) m = ~m;
			// (each bit of the mask is 8 columns: as far as they go on the same)
			const int cell = (mx & 127) >> 3;
			const bool out = m & (0x8000 >> cell);
			const uint32_t rest = uint32_t(uint16_t((out ? ~m : m) << cell)) << 16;
			const int end = x < 0 ? 0 : x >= 495 ? x1 : std::min(496, (x & ~127) + (rest ? cell + __builtin_clz(rest) : 16) * 8), n = std::min({ end - x, x1 - x, 512 - i });
			if (!out) put(x, n, l, i);
			x += n;
		}
	}
	bool split(int layer) const {"""))
edit('src/machine/model1.h',
 ('	std::vector<cell_row> m_fit_from;', """	// An opaque layer as where its rows come from, in the layer's columns (one a picture, not kept)
	struct backdrop_plan
	{
		std::vector<segas24_tile::row_piece> pieces;      // row y's: from first[y] to first[y + 1], from left to right
		std::array<int, SCREEN_H + 1> first{};
		std::array<uint32_t, SCREEN_H> side[2];           // the sides' colour where there are no pieces (KEY: nothing)
		std::array<uint64_t, SCREEN_H> some, whole;       // as fit_layer's
		bool kept = false, stretch = false, wide = false, empty = false;      // it's still what it was: the same as the last picture's
		layer_revision revision;
	};
	backdrop_plan m_plans[2], *m_sky_plan = nullptr;      // (layers 4 and 6; m_sky_plan: what draw_sky fills in instead)
	std::vector<uint32_t> m_plan_pens;                    // the colours, as they were
	std::vector<cell_row> m_stretch_from;                 // m_fit_from with the layer's columns stretched
	uint64_t m_fit_middle = 0;                            // the stretches of 16 made from the arcade's columns alone
	bool m_sky_opaque = false;
	bool plan_fits(int layer) const;
	void note_backdrop(int layer);
	void note_sky();
	void make_row(const backdrop_plan &p, int y, bool stretch, uint32_t *d, uint64_t &plain, uint32_t &colour) const;
	void put_backdrop(bitmap_rgb32 &bitmap, const picture_op &o, int y0, int y1);
	std::vector<cell_row> m_fit_from;"""),
 ('		const cell_row *cells = nullptr;              // LAYER:', '		const struct backdrop_plan *plan = nullptr;   // LAYER: made as it\'s put on, there is no image\n		const cell_row *cells = nullptr;              // LAYER:'),
 ('	struct picture_op\n', '	struct backdrop_plan;\n	struct picture_op\n'))
edit('src/machine/model1.cpp',
 ('		if (m_sky_direct) find_sky();\n', '		if (m_sky_direct) find_sky();\n		if (!(sky && m_sky_now) && plan_fits(layer)) { m_l4_frame = ~0ull; note_backdrop(layer); return; }\n'),
 ('		layer_cache &c = cached_layer(layer, flags);\n		tmp = &c.px;', '		if (layer == 6 && plan_fits(layer)) { note_backdrop(layer); return; }\n		layer_cache &c = cached_layer(layer, flags);\n		tmp = &c.px;'),
 ('		if (!slide_motion && sky && m_sky_now) {          // the whole panorama: made as a layer of its own\n', '		if (!slide_motion && sky && m_sky_now) {          // the whole panorama: made as a layer of its own\n			if (m_fit_w && !sky_stretched()) { note_sky(); return; }\n'),
 ('		const int flags = l == 6 ? segas24_tile::DRAW_OPAQUE : 0;\n		std::array<float, SCREEN_H> slide_rows;\n', '		if (l == 6 && plan_fits(l)) continue;\n		const int flags = l == 6 ? segas24_tile::DRAW_OPAQUE : 0;\n		std::array<float, SCREEN_H> slide_rows;\n'))
edit('src/machine/model1_sky.cpp',
 ('		m_sky_edges_for = &m_sky_scaled;', '		m_sky_opaque = std::all_of(m_sky_scaled.begin(), m_sky_scaled.begin() + size_t(W) * H, [](uint32_t c) { return !(c >> 24); });\n		m_sky_edges_for = &m_sky_scaled;'),
 ('	parallel_rows(SCREEN_H * s, [&](int Y0, int Y1) {\n		for (int Yo = Y0; Yo < Y1; Yo++) {\n			const int ly', """	if (m_sky_plan) {                                         // (where the rows come from, only: at 1x, not stretched)
		for (int y = 0; y < SCREEN_H; y++) {
			m_sky_plan->first[y] = int(m_sky_plan->pieces.size());
			if (sky_coord(SCREEN_W / 2, std::clamp(y + oy, 0, SCREEN_H - 1)) == ~0u) continue;
			const int Y = y_base + y;
			if (Y < 0 || Y >= H) { m_sky_plan->pieces.push_back({ 0, int16_t(out_w), 0, nullptr, nullptr, nullptr, Y < 0 ? m_sky_top_colour : m_sky_bottom_colour }); continue; }
			for (int X = 0, x = x_off; X < out_w;) {
				const int n = std::min(out_w - X, W - x);
				m_sky_plan->pieces.push_back({ int16_t(X), int16_t(n), 0, nullptr, nullptr, &m_sky_scaled[size_t(Y) * W + x], 0 });
				X += n;
				x = 0;
			}
		}
		return;
	}
	parallel_rows(SCREEN_H * s, [&](int Y0, int Y1) {
		for (int Yo = Y0; Yo < Y1; Yo++) {
			const int ly"""))
# Wing War's curtains: the notes of where each pixel came from, wiped only where there were any, and the pens' room
# made only for rows that are looked at
edit('src/machine/model1.cpp',
 ('b - a, KEY); });\n', """b - a, KEY); });
			if (c.coord.size() == size_t(tw) * SCREEN_H && !m_video->pin_hud_edges) {
				for (int y = 0; y < SCREEN_H; y++) c.cells[y].runs(tw, [&](int a, int b) { std::fill_n(&c.coord[size_t(y) * tw + a], b - a, ~0u); });
				wiped = true;
			}
"""),
 ('		const bool tracked = tw <= 1024 &&', '		bool wiped = false;\n		const bool tracked = tw <= 1024 &&'),
 ('				if (pens) c.coord.assign(', '				if (pens && wiped) ;\n				else if (pens) c.coord.assign('),
 ('	std::vector<uint8_t> pens(repeat ? size_t(SCREEN_H) * SCREEN_W : 0);\n', '	std::vector<uint8_t> pens;\n'),
 ('		uint8_t *pen = &pens[size_t(y) * SCREEN_W];\n', '		if (pens.empty()) pens.resize(size_t(SCREEN_H) * SCREEN_W);\n		uint8_t *pen = &pens[size_t(y) * SCREEN_W];\n'))

# A colour that changes only has the layers made again that use it: the palette's banks of 16, and which ones each map's tiles have
edit('src/machine/s24tile.h',
 ('	uint64_t m_occupied[4][2][64]{};', """	uint16_t m_bank_uses[4][3][256]{};          // (map; tiles with something of priority 0, of 1, or all of them; bank)
	uint64_t m_banks[4][3][4]{};                // the banks with any
	uint8_t m_entry_bank[0x4000]{}, m_entry_kind[0x4000]{};      // what each entry counts for: 1 all, 2 priority 0, 4 priority 1
	void count_bank(int l, int e, int bank, int kind)
	{
		auto add = [&](int k, int b, int n) {
			uint16_t &uses = m_bank_uses[l][k][b];
			uses = uint16_t(uses + n);
			if (uses) m_banks[l][k][b >> 6] |= 1ull << (b & 63); else m_banks[l][k][b >> 6] &= ~(1ull << (b & 63));
		};
		for (int k = 0; k < 3; k++) {
			const int bit = k == 2 ? 1 : 2 << k;
			if (m_entry_kind[e] & bit) add(k, m_entry_bank[e], -1);
			if (kind & bit) add(k, bank, 1);
		}
		m_entry_bank[e] = uint8_t(bank); m_entry_kind[e] = uint8_t(kind);
	}
	uint64_t m_occupied[4][2][64]{};"""),
 ('		tile_row &tiles = m_tile_rows[l][ty];\n', '		count_bank(l, e, color, 1 | (some ? 2 << cat : 0));\n		tile_row &tiles = m_tile_rows[l][ty];\n'),
 ('	uint64_t layer_revision(int layer) const\n', """	// The newest change (of[bank]) of the colours a layer has
	uint64_t palette_revision(int layer, bool opaque, const uint64_t *of) const
	{
		const int map = layer >> 1, k = opaque ? 2 : layer & 1;
		const bool pair = tile_ram[0x5004 + (map & 2)] & 0x6000;
		uint64_t newest = 0;
		for (int w = 0; w < 4; w++)
			for (uint64_t b = m_banks[map][k][w] | (pair ? m_banks[map ^ 1][k][w] : 0); b; b &= b - 1) newest = std::max(newest, of[w * 64 + __builtin_ctzll(b)]);
		return newest;
	}
	uint64_t layer_revision(int layer) const
"""))
edit('src/machine/model1.h',
 ('	uint64_t m_tile_palette_revision = 0;\n', '	uint64_t m_tile_palette_revision = 0;\n	std::array<uint64_t, 256> m_tile_bank_revision{};    // when each bank of 16 last changed\n'),
 ('			if (i < 0x1000 && m.m_pens[i] != colour) ++m.m_tile_palette_revision;\n', '			if (i < 0x1000 && m.m_pens[i] != colour) m.m_tile_bank_revision[i >> 4] = ++m.m_tile_palette_revision;\n'))
edit('src/machine/model1_interp.cpp',
 ('	if (!std::equal(tile_pens.begin(), tile_pens.end(), m_pens)) ++m_tile_palette_revision;\n', '	if (!std::equal(tile_pens.begin(), tile_pens.end(), m_pens)) m_tile_bank_revision.fill(++m_tile_palette_revision);\n'))
edit('src/machine/model1.cpp',
 ('	return {m_tiles.layer_revision(layer), m_tile_palette_revision, m_ram_b[0x1138],\n', '	return {m_tiles.layer_revision(layer), m_tiles.palette_revision(layer, layer == 4 || layer == 6, m_tile_bank_revision.data()), m_ram_b[0x1138],\n'))

# (the test's layer had no tile with the colour that changes: now that isn't a reason, and with one it is)
edit('tests/model1_video_test.cpp',
 ("""		m.m_palette->set_pen_color(0, 1, 2, 3);
		assert(generation(1) == first + 3);
		m.tile_write(0x6000, 0x8000);
		assert(generation(1) == first + 4);
""", """		const auto below = generation(0);
		m.m_palette->set_pen_color(0, 1, 2, 3);
		assert(generation(1) == first + 2 && generation(0) == below + 1);
		m.tile_write(0, 0x8001);
		m.m_tiles.update(m.m_pens);
		assert(generation(1) == first + 3);
		m.m_palette->set_pen_color(16, 1, 2, 3);
		assert(generation(1) == first + 3);
		m.m_palette->set_pen_color(0, 4, 5, 6);
		assert(generation(1) == first + 4);
		m.tile_write(0x6000, 0x8000);
		assert(generation(1) == first + 5);
"""))

# (and these two have the tile in the layer looked at, so that its colour is one of the layer's)
edit('tests/model1_video_test.cpp',
 ("""		m.tile_write(0, 1);
		m.m_tiles.update(m.m_pens);
		assert(generation(1) == first + 1);
		m.char_write(16, 0x1111);
		m.m_tiles.update(m.m_pens);
		assert(generation(1) == first + 2);
		m.tile_write(0x5000, 1);
""", """		m.tile_write(0, 0x8001);
		m.m_tiles.update(m.m_pens);
		assert(generation(1) == first + 1);
		m.char_write(16, 0x1111);
		m.m_tiles.update(m.m_pens);
		assert(generation(1) == first + 2);
		m.tile_write(0x5000, 1);
"""),
 ("""		m.tile_write(0, 1);
		m.m_tiles.update(m.m_pens);
		assert(generation(1) == first + 1);
		assert(generation(5) == other);
""", """		m.tile_write(0, 0x8001);
		m.m_tiles.update(m.m_pens);
		assert(generation(1) == first + 1);
		assert(generation(5) == other);
"""),
 ("		assert(generation(5) == other + 1);\n", "		assert(generation(5) == other);\n"))

# A thread with a while to spare (the game's, until its next frame) does one part of the picture at a time
edit('src/machine/parallel.h', ('	void poke() { {', """	// One part of the job there is now, if there is one
	bool help_once()
	{
		std::unique_lock<m1_mutex> l(m_mu);
		if (m_limit == 1 || t_in_pool || !open()) return false;
		const int i = m_next++, parts = m_parts, n = m_n;
		if (i >= parts) return false;
		const auto *job = m_job;
		m_inside++;
		l.unlock();
		t_in_pool = true;
		const auto [b, e] = band(i, n, parts);
		(*job)(b, e);
		t_in_pool = false;
		l.lock();
		if (--m_inside == 0) m_done.notify_one();
		return true;
	}
	void poke() { {"""))
edit('src/machine/model1.h', ('	bool fitted() const { return m_fit_w != 0; }\n', '	bool fitted() const { return m_fit_w != 0; }\n	bool picture_busy() const { return m_pic_job.busy(); }\n'))

# Work done ahead while the picture's thread walks the 3D's list (picture_async.inl): a second place in the pool,
# taken a part at a time by whoever finds no job open. Unlike run()'s, its caller goes on with something else.
edit('src/machine/parallel.h', ('	void poke() { {', """	// Parts 0 to n for whoever is free, until spare_end(); those from `first` on once the ones before are all done
	void spare(int n, int first, std::function<void(int)> f)
	{
		{
			std::unique_lock<m1_mutex> l(m_mu);
			m_spare_done.wait(l, [&] { return m_spare_inside == 0; });
			m_spare = std::move(f);
			m_spare_n = n; m_spare_first = first; m_spare_next = m_spare_ready = 0;
			m_spare_open = true;
		}
		m_cv.notify_all();
	}
	// No more are given out. Those before `first` are done by now (all of them, with `all`); others may still be being
	// done: spare_wait()
	void spare_end(bool all = false)
	{
		std::unique_lock<m1_mutex> l(m_mu);
		const int upto = all ? m_spare_n : m_spare_first;
		while (m_spare_next < upto) {
			if (m_spare_next == m_spare_first) m_spare_done.wait(l, [&] { return m_spare_ready == m_spare_first; });
			if (m_spare_next < upto) spare_one(l);
		}
		m_spare_done.wait(l, [&] { return m_spare_ready == m_spare_first; });
		m_spare_open = false;
	}
	void spare_wait() { std::unique_lock<m1_mutex> l(m_mu); m_spare_done.wait(l, [&] { return m_spare_inside == 0; }); }
	void poke() { {"""),
 ('	bool open() const { return m_job && m_next < m_parts; }\n', """	bool open() const { return m_job && m_next < m_parts; }
	// (all of this with m_mu held)
	std::function<void(int)> m_spare;
	int m_spare_n = 0, m_spare_first = 0, m_spare_next = 0, m_spare_ready = 0, m_spare_inside = 0;   // ready: done, of the first
	bool m_spare_open = false;
	m1_condvar m_spare_done;
	bool spare_open() const { return m_spare_open && m_limit != 1 && m_spare_next < m_spare_n && (m_spare_next < m_spare_first || m_spare_ready == m_spare_first); }
	void spare_one(std::unique_lock<m1_mutex> &l)
	{
		const int i = m_spare_next++;
		m_spare_inside++;
		l.unlock();
		const bool was = t_in_pool;
		t_in_pool = true;
		m_spare(i);
		t_in_pool = was;
		l.lock();
		if (i < m_spare_first && ++m_spare_ready == m_spare_first) { m_cv.notify_all(); m_spare_done.notify_all(); }
		if (--m_spare_inside == 0) m_spare_done.notify_all();
	}
"""),
 ('	void join(std::unique_lock<m1_mutex> &l)       // (with the job open)\n	{\n', """	void join(std::unique_lock<m1_mutex> &l)       // (with the job open, or the spare one)
	{
		if (!open()) { if (spare_open()) spare_one(l); return; }       // (the job's parts may have run out since)
"""),
 ('			m_cv.wait(l, [&] { return !busy || open(); });\n', '			m_cv.wait(l, [&] { return !busy || open() || spare_open(); });\n'),
 ('m_cv.wait(l, [&] { return m_quit || open(); });', 'm_cv.wait(l, [&] { return m_quit || open() || spare_open(); });'),
 ('		if (m_limit == 1 || t_in_pool || !open()) return false;\n', """		if (m_limit == 1 || t_in_pool) return false;
		if (!open() && spare_open()) { spare_one(l); return true; }
		if (!open()) return false;
"""))
edit('src/machine/model1.h', ('		int layer = 0;                                // LAYER: which, and which making of it\n', """		int layer = 0;                                // LAYER: which, and which making of it
		int order = 0;                                // its place in the picture as noted
"""),
 ('PART_ABOVE, PART_OUT, PARTS };', 'PART_ABOVE, PART_OUT, PART_AHEAD, PARTS };'),
 ('\tstatic constexpr int PIC_BANDS = 17;           // (544 rows: 32 each)\n', '\tstatic constexpr int PIC_BANDS = 17;           // (544 rows: 32 each)\n' + """	// What's under the 3D, put on while its list is walked: the bands' rows, up to where the walk's polygons go
	std::vector<picture_op> m_ahead_ops;          // the picture as noted (the walk changes m_draw_ops)
	int m_ahead_under = 0;                        // those before the 3D (none: nothing is done ahead)
	enum { AHEAD_NO, AHEAD_DOING, AHEAD_DONE };
	std::atomic<int> m_ahead_state[PIC_BANDS]{};
	std::vector<uint32_t> m_ahead_rows[PIC_BANDS];
	std::atomic<int> m_ahead_bands{0};            // (for the report)
	void start_ahead();
	// How many bands to begin ahead: their rows go out to memory and back, which pays or not by what's under the 3D.
	// Each way is tried now and then, one picture in eight, and the quickest of late is what the others use
	static constexpr int AHEAD_WAYS[3] = { 0, 6, PIC_BANDS };
	int m_ahead_way = -1, m_ahead_best = 0;       // this picture's (-1: there's nothing to choose)
	unsigned m_ahead_turn = 0;
	double m_ahead_took[3]{};                     // microseconds a picture, a running average
	std::atomic<int> m_ahead_told[3]{};           // the same, for the report
	void ahead_took(double us);
"""),
 ('	void fit_layers();\n', """	struct fit_job { const picture_op *o; int y; };
	std::vector<fit_job> m_fit_jobs;
	void fit_begin();                             // what there is to enlarge; each fit_do() a part of it; and once all are done
	void fit_do(int job);
	void fit_end();
"""),
 ('	void draw_noted_all();\n', '	void draw_noted_all();\npublic:\n	int take_ahead_bands() { return m_ahead_bands.exchange(0); }\n	int ahead_took_us(int way) const { return m_ahead_told[way]; }     // a picture with 0, 6 or 17 bands begun ahead\nprivate:\n'),
 ('	void draw_noted(bitmap_rgb32 &bitmap, uint32_t *kept, int y0, int y1);', '	void draw_noted(bitmap_rgb32 &bitmap, uint32_t *kept, int y0, int y1, const picture_op *from, const picture_op *to);'))

# The 3D's objects prepared by every thread (walk_apart.inl)
edit('src/machine/model1.h', ('	struct noted_quad { const quad_t *q; int16_t y1, y2; };\n', """	// What the filler reads of a polygon; quad: with what order_object_parts needs, where there is any
	struct solid_point { float x, y, z, fx, fy; };
	struct solid_quad { solid_point *p[4]; int col; uint32_t obj, place; uint16_t occlusion_group; bool foreground; };
	struct walk_face { spoint_t s[4]; int col; solid_quad *quad; };
	struct noted_quad { walk_face *f; float z; int16_t y1, y2; bool front, before; };
	// An object of the 3D's list, with the view as it was there, and what comes out of it (walk_apart.inl)
	struct walk_task
	{
		uint32_t texture = 0, polygon = 0, size = 0, obj = 0;
		const float *data = nullptr;
		size_t words = 0;
		const game::object_effects *effect = nullptr;
		const lightparam_t *lights = nullptr;
		quad_t *before = nullptr;                 // the direct polygons noted before it
		int unset_pen = 0, from = 0;              // from: the object whose last depth it goes on from, plus 1
		uint16_t group = 0;
		bool foreground = false, front = false, outside = false, shine = false;
		float fade = 1, m[12]{};
		glm::vec3 light{0};
		int xc = 0, yc = 0;
		float ext = 0, scale = 1, scale_y = 1, zoomx = 0, zoomy = 0, viewx = 0, viewy = 0, a_bottom = 0, a_top = 0, a_left = 0, a_right = 0;
		float vxx = 0, vyy = 0, vzz = 0, ayyc = 0, ayys = 0;
		noted_quad *out = nullptr;
		int count = 0, before_count = 0;          // before_count: up to the last that goes on with the depth before
		float z = 0;
		bool z_set = false, far_out = false;
		int bx1 = 0, bx2 = 0, by1 = 0, by2 = 0;
	};
	struct walk_batch { size_t task, task_end; quad_t *quad, *quad_end; };
	struct walk_lights { lightparam_t p[256]; };
	struct walk_arena;
	struct walk_worker;
	static constexpr int WALK_ARENAS = 72;
	std::shared_ptr<walk_arena> m_walk_arenas[WALK_ARENAS];      // one a thread, for a picture
	std::atomic<int> m_walk_arenas_used{0};
	unsigned m_walk_turn = 0;
	std::vector<walk_task> m_walk_tasks;
	size_t m_walk_done = 0, m_walk_batch = 0;     // the tasks done, and where the batch being noted begins
	std::vector<walk_batch> m_walk_batches;
	std::vector<std::unique_ptr<walk_lights>> m_walk_lights;
	size_t m_walk_lights_used = 0;
	bool m_walk_lights_changed = true;
	walk_arena &my_arena();
	void begin_walk();
	void defer_object(uint32_t tex_adr, uint32_t poly_adr, uint32_t size, float &old_z, uint32_t owner, const float *data, size_t words,
		int unset_pen, bool foreground, const game::object_effects &effect, bool outside);
	void do_objects();
	void do_object(walk_task &t);
	float settled_z(float link);
	float linked_z(float z);
	void settle_walk();
	void sort_noted(noted_quad *q, int count) const;
	void fill_face(bitmap_rgb32 &bitmap, view_t *view, const spoint_t *s, int color) const;
"""),
 ('PART_OUT, PART_AHEAD, PARTS };', 'PART_OUT, PART_AHEAD, PART_OBJECTS, PARTS };'))
s = (root / 'src/machine/model1.h').read_text()
import re
s, n = re.subn(r'\n(\s*)quad_t \*sort = nullptr;', r'\n\1bool sort = false;', s); assert n == 1, n
(root / 'src/machine/model1.h').write_text(s, newline='\n')
edit('src/machine/model1_video.cpp',
 ('	if (s_hd_raster)\n	{\n		fill_quad_hd(bitmap, view, q, color);\n		return;\n	}\n', """	if (s_hd_raster)
	{
		fill_quad_hd(bitmap, view, q, color);
		return;
	}
	const spoint_t s[4] = { q.p[0]->s, q.p[1]->s, q.p[2]->s, q.p[3]->s };
	fill_corners(bitmap, view, s, color);
}

// (fill_quad, for a polygon noted)
void model1::fill_face(bitmap_rgb32 &bitmap, view_t *view, const spoint_t *s, int color) const
{
	if (color < 0) color = -1 - color;
	int b = 0;                                 // the first corner elsewhere, and whether there's a third place
	bool three = false;
	for (int i = 1; i < 4 && !three; i++) {
		if (s[i].x == s[0].x && s[i].y == s[0].y) continue;
		if (!b) b = i;
		else three = s[i].x != s[b].x || s[i].y != s[b].y;
	}
	if (b && !three) {
		draw_wireframe_line(bitmap, t_banded ? t_full_clip : rectangle(view->x1, view->x2, view->y1, view->y2), s[0].x, s[0].y, s[b].x, s[b].y, color & ~MOIRE, (color & MOIRE) != 0);
		return;
	}
	fill_corners(bitmap, view, s, color);
}

void model1::fill_corners(bitmap_rgb32 &bitmap, view_t *view, const spoint_t *s, int color) const
{
	spoint_t p[8];
"""),
 ('		p[i].x = p[i+4].x = q.p[i]->s.x << FRAC_SHIFT;\n		p[i].y = p[i+4].y = q.p[i]->s.y;\n', '		p[i].x = p[i+4].x = s[i].x << FRAC_SHIFT;\n		p[i].y = p[i+4].y = s[i].y;\n'),
 ('	spoint_t p[8];\n	int color = q.col;\n', '	int color = q.col;\n'),
 ('else if (m_pic_rec) { if (count > 0) note_batch(view, count); }', 'else if (m_pic_rec) note_batch(view, count);'),
 ('	if (effect.hidden) return;\n', """	if (effect.hidden) return;
	// (a picture noted: later, by any thread; but not what a game may keep count of as it colours)
	struct z_link { model1 &m; float &z; bool on; ~z_link() { if (on) z = m.linked_z(z); } } link_{ *this, old_z, false };
	if (m_walk == WALK_APART) {
		if (!effect.colour) {
			const bool out = bounds && !rear && !effect.point && m_view->outside(*bounds);
			known->effect = std::move(effect);
			defer_object(tex_adr, poly_adr, size, old_z, owner, poly_data, polygon_words, unset_pen, foreground, known->effect, out);
			return;
		}
		old_z = settled_z(old_z);
		link_.on = true;
	}
"""),
 ('						quad_t *from;\n						uint32_t adr;\n						bool hud;\n						~stamp_t() {\n', """						quad_t *from;
						uint32_t adr;
						bool hud;
						size_t task;
						~stamp_t() {
							for (size_t i = task; i < m->m_walk_tasks.size(); i++) { m->m_walk_tasks[i].obj = adr; m->m_walk_tasks[i].front |= hud; }
"""),
 ('readi(list_offset + 4), hud_view && hud_edge_pinning_active() };\n', 'readi(list_offset + 4), hud_view && hud_edge_pinning_active(), m_walk_tasks.size() };\n'),
 ('							quad_t *first = m_quadpt;\n							m_object_fade = object.fade;\n', '							quad_t *first = m_quadpt;\n							const size_t first_task = m_walk_tasks.size();\n							m_object_fade = object.fade;\n'),
 ('							m_object_fade = 1;\n', """							m_object_fade = 1;
							for (size_t i = first_task; i < m_walk_tasks.size(); i++) { m_walk_tasks[i].obj = object.polygon; m_walk_tasks[i].front |= hud_view && hud_edge_pinning_active(); }
"""),
 ('	if (m_quadpt != m_quadbase)\n	{\n		M1_LOG(LOG_TGP, "VIDEO: sort&draw\\n");\n', '	if (m_quadpt != m_quadbase || (m_walk == WALK_APART && m_walk_tasks.size() != m_walk_batch))\n	{\n		M1_LOG(LOG_TGP, "VIDEO: sort&draw\\n");\n'),
 ('				for (int i = 0; i < len && !m_replaying && m_walk != WALK_ASK; i++)   // (a kept copy\'s: made already, at its vblank)\n				{\n					m_tgp_ram[adr - 0x40000 + i] = readi16(list_offset + 6 + 2 * i);\n', """				for (int i = 0; i < len && !m_replaying && m_walk != WALK_ASK; i++)   // (a kept copy's: made already, at its vblank)
				{
					if (m_walk == WALK_APART) {          // (the objects before it read what was there)
						if (uint16_t(m_tgp_ram[adr - 0x40000 + i]) == uint16_t(readi16(list_offset + 6 + 2 * i))) continue;
						do_objects();
					}
					m_tgp_ram[adr - 0x40000 + i] = readi16(list_offset + 6 + 2 * i);
"""),
 ('				for (int i = 0; i < len && !m_replaying && m_walk != WALK_ASK; i++)   // (a kept copy\'s: made already, at its vblank)\n				{\n					m_poly_ram[adr - 0x800000 + i] = readi(list_offset + 2 * i + 6);\n', """				for (int i = 0; i < len && !m_replaying && m_walk != WALK_ASK; i++)   // (a kept copy's: made already, at its vblank)
				{
					if (m_walk == WALK_APART) {
						if (m_poly_ram[adr - 0x800000 + i] == readi(list_offset + 2 * i + 6)) continue;
						do_objects();
					}
					m_poly_ram[adr - 0x800000 + i] = readi(list_offset + 2 * i + 6);
"""),
 ('					m_view->set_lightparam(i + adr, diffuse, ambient, specular, power);\n', """					if (m_walk == WALK_APART) {
						const lightparam_t &p = m_view->lightparams[i + adr];
						if (p.d == diffuse && p.a == ambient && p.s == specular && p.p == power) continue;
						m_walk_lights_changed = true;
					}
					m_view->set_lightparam(i + adr, diffuse, ambient, specular, power);
"""))
edit('src/machine/model1.h', ('	void fill_face(', '	void fill_corners(bitmap_rgb32 &bitmap, view_t *view, const spoint_t *s, int color) const;\n	void fill_face('))

# order_object_parts: for the noted polygons' small records too, and a car's parts compared by every thread
f = root / 'src/machine/model1_video.cpp'
s = f.read_text(encoding='utf-8')
a, b = s.index('void model1::order_object_parts(int count, quad_t **ind) const'), s.index('void model1::unsort_quads() const')
o = s[a:b].replace('void model1::order_object_parts(int count, quad_t **ind) const', 'template <class Q> void model1::order_object_parts(int count, Q **ind) const')
o = re.sub(r'\bquad_t\b', 'Q', o)
o = o.replace('const point_t *p', 'const auto *p')
def once(t, old, new):
    if t.count(old) != 1: sys.exit(f'order_object_parts: {t.count(old)} matches for {old[:70]!r}')
    return t.replace(old, new)
o = once(o, '''		// every pair whose boxes meet, till one is what's looked for
		const auto any_pair = [&](const auto &found) {
			for (size_t m = 0; m < faces.size(); m++) {
''', '''		// every pair whose boxes meet, till one is what's looked for: with many, shared out by the first of the two
		static constexpr int SHARES = 12;
		const int shares = faces.size() < 48 ? 1 : SHARES;
		const auto pairs = [&](int share, const std::atomic<bool> *stop, const auto &found) {
			for (size_t m = share; m < faces.size(); m += shares) {
				if (stop && *stop) return false;
''')
o = once(o, '''		if (!any_pair([&](size_t i, size_t j) {
''', '''		std::atomic<bool> any{false};
		const auto wrong = [&](size_t i, size_t j) {
''')
o = once(o, '''			return a != b && (a < 0 || b > 0) && meet(i, j);
		})) continue;
		std::vector<std::vector<size_t>> after(faces.size());
		std::vector<int> incoming(faces.size());
		any_pair([&](size_t i, size_t j) {
''', '''			return a != b && (a < 0 || b > 0) && meet(i, j);
		};
		parallel_jobs(shares, [&](int share) { if (pairs(share, &any, wrong)) any = true; });
		if (!any) continue;
		// (which goes before which: in whatever order they're found, the same comes out)
		using edge_list = std::vector<std::pair<uint32_t, uint32_t>>;
		static thread_local edge_list mine[SHARES];
		edge_list *const edges = mine;
		parallel_jobs(shares, [&](int share) { edges[share].clear(); pairs(share, nullptr, [&](size_t i, size_t j) {
''')
o = once(o, '''					after[i].push_back(j);
					incoming[j]++;
					continue;
''', '''					edges[share].push_back({ uint32_t(i), uint32_t(j) });
					continue;
''')
o = once(o, '''				after[i_first ? i : j].push_back(i_first ? j : i);
				incoming[i_first ? j : i]++;
			}
			return false;
		});
''', '''				edges[share].push_back(i_first ? std::pair(uint32_t(i), uint32_t(j)) : std::pair(uint32_t(j), uint32_t(i)));
			}
			return false;
		}); });
		std::vector<int> incoming(faces.size());
		std::vector<uint32_t> begin(faces.size() + 1), after;
		for (int k = 0; k < shares; k++) for (const auto &e : edges[k]) { begin[e.first + 1]++; incoming[e.second]++; }
		for (size_t i = 0; i < faces.size(); i++) begin[i + 1] += begin[i];
		after.resize(begin.back());
		{
			std::vector<uint32_t> at(begin.begin(), begin.end() - 1);
			for (int k = 0; k < shares; k++) for (const auto &e : edges[k]) after[at[e.first]++] = e.second;
		}
''')
o = once(o, '			for (size_t j : after[i]) if (!--incoming[j]) ready.push(j);\n', '			for (uint32_t k = begin[i]; k < begin[i + 1]; k++) if (!--incoming[after[k]]) ready.push(after[k]);\n')
# (each polygon's extent at hand, not worked out from its points every time a surface goes past it)
o = once(o, '''	// Screen overlap needs only the outline, not the face's plane.
''', '''	static thread_local std::vector<bounds> extents;
	extents.resize(count);
	bounds *const extent_of = extents.data();
	for (int i = first; i < count; i++) if (ind[i]->p[0]) extent_of[i] = bounds_of(ind[i]);
	// Screen overlap needs only the outline, not the face's plane.
''')
o = once(o, 'const bounds extent = bounds_of(q);', 'const bounds extent = extent_of[j];')
o = once(o, 'const bounds b = bounds_of(other);', 'const bounds b = extent_of[to - 1];')
o = once(o, '		std::rotate(ind + to, ind + j, ind + j + 1);\n', '		std::rotate(ind + to, ind + j, ind + j + 1);\n		std::rotate(extent_of + to, extent_of + j, extent_of + j + 1);\n')
# (the first part of a car each surface may cover looked for by every thread: the cars' parts keep their order among
# themselves whatever is moved, and those before a surface stay so; then the surfaces moved, one after the other)
i, j = o.index('	std::array<plane, 4> planes;\n'), o.index('		int to = j;\n')
o = o[:i] + '''	using plane_set = std::array<plane, 4>;
	const auto planes_of = [&](const Q *q, plane_set &planes) {
		int plane_count = 0;
		bool through_camera = false;
		for (int corner = 0; corner < 4; corner++) {
			const glm::vec3 a = position(q->p[corner]), b = position(q->p[(corner + 1) % 4]),
				d = position(q->p[(corner + 3) % 4]);
			glm::vec3 normal = glm::cross(b - a, d - a);
			const float length = glm::length(normal);
			if (!std::isfinite(length) || length <= 1e-6f) continue;
			normal /= length;
			float distance = glm::dot(normal, a);
			if (distance < 0) { normal = -normal; distance = -distance; }
			through_camera |= distance <= 1e-6f;
			planes[plane_count++] = {normal, distance, 1e-4f * std::max(1.0f, distance)};
		}
		return through_camera ? 0 : plane_count;
	};
	const auto in_front = [&](const plane_set &planes, int plane_count, const Q *part) {
		for (int k = 0; k < plane_count; k++)
			for (const auto *p : part->p)
				if (glm::dot(planes[k].normal, position(p)) - planes[k].distance > planes[k].epsilon) return false;
		return true;
	};
	struct match { const car *c; uint32_t k; };
	static thread_local std::vector<match> matches;
	matches.assign(count, match{ nullptr, 0 });
	match *const found = matches.data();
	const int rows = count - first - 1, blocks = rows < 200 ? 1 : 24;
	if (rows > 0) parallel_jobs(blocks, [&](int block) {
		plane_set planes;
		for (int j = first + 1 + rows * block / blocks; j < first + 1 + rows * (block + 1) / blocks; j++) {
			Q *const q = ind[j];
			if (q->occlusion_group || q->foreground || !q->p[0]) continue;
			const bounds extent = extent_of[j];
			if (apart(extent, all)) continue;
			const face surface = outline(q, extent);
			int plane_count = -1, covered = j;
			for (const auto &[group, c] : cars) {
				if (apart(extent, c.extent)) continue;
				for (size_t k = 0; k < c.faces.size() && c.faces[k] < covered; k++) {
					if (apart(extent, c.face_bounds[k])) continue;
					if (plane_count < 0) plane_count = planes_of(q, planes);
					if (!plane_count) break;
					Q *const part = ind[c.faces[k]];
					if (overlaps(outline(part, c.face_bounds[k]), surface) && in_front(planes, plane_count, part)) { covered = c.faces[k]; found[j] = { &c, uint32_t(k) }; break; }
				}
				if (!plane_count) break;
			}
		}
	});
	plane_set planes;
	int plane_count = 0;
	const auto not_behind = [&](const Q *part) { return in_front(planes, plane_count, part); };
	for (int j = first + 1; j < count; j++) {
		if (!found[j].c) continue;
		Q *const q = ind[j];
		const bounds extent = extent_of[j];
		const face surface = outline(q, extent);
		plane_count = planes_of(q, planes);
		const int covered = found[j].c->faces[found[j].k];
''' + o[j:]
s = s[:a] + o + s[b:]
f.write_text(s, encoding='utf-8', newline='\n')
edit('src/machine/model1.h', ('	void        order_object_parts(int count, quad_t **ind) const;\n', '	template <class Q> void order_object_parts(int count, Q **ind) const;\n'))

# Virtua Racing worked out its replay's cameras, every car's, each time it wrote a list: only when there's a replay
edit('src/machine/model1_interp.cpp', ('m_list_replay_camera_rigs[buffer] = m_gameplay.replay_camera_rigs ?', 'm_list_replay_camera_rigs[buffer] = m_gameplay.replay_camera_rigs && (m_smooth || m_scene_recording || m_replay_camera) ?'))

# The I/O board's DIP switches (vita/service.h), where the games read them
edit('src/machine/model1.h', ('	uint8_t m_inputs[3] = { 0xff, 0xff, 0xff };\n', '	uint8_t m_inputs[3] = { 0xff, 0xff, 0xff };\n	uint8_t m_dips[3] = { 0xff, 0xff, 0xff };\n	const auto &tile_words() const { return m_tiles.tile_ram; }\n'))
edit('src/machine/model1.cpp', ('	if (index < 0x10) return index == 0x0f ? m_lamps : 0xff;\n', '	if (index < 0x0e) return m_dips[index - 0x0b];\n	if (index < 0x10) return index == 0x0f ? m_lamps : 0xff;\n'))

print('patched')

# ---- The picture drawn by the graphics chip (vita/gpu_out.h, gpu_picture.inl) ----
edit('src/machine/model1.h', ('#include "audio_async.h"\n', '#include "audio_async.h"\n#include "gpu_out.h"\n'),
 ('	std::function<bool(bool busy)> want_picture;\n', """	std::function<bool(bool busy)> want_picture;
	// With it, and the picture at its size, the chip draws it: picture_ready comes with picture_in_gpu on
	model1_gpu_out *picture_gpu = nullptr;        // (changed after finish_picture)
	bool picture_in_gpu = false;
	uint64_t take_gpu_wait_us() { return m_gpu_wait_us.exchange(0); }
	int take_gpu_quads() { return m_gpu_quads.exchange(0); }
"""),
 ('std::vector<uint32_t> was, wide;\n', 'std::vector<uint32_t> was, wide;\n		uint32_t *px = nullptr, *chip = nullptr;      // where `wide` is: there, or in the graphics chip\'s memory\n'),
 ('		layer_revision revision;\n	};\n	backdrop_plan m_plans[2]', '		bool made = false, made_as = false;               // its image for the graphics chip is as it is now\n		layer_revision revision;\n	};\n	backdrop_plan m_plans[2]'),
 ('	void draw_noted_all();\n', """	void draw_noted_all();
	struct gpu_part { int op, from, to, above; };       // some of a batch's polygons; above: the ABOVE they're in, or -1
	struct gpu_run { int first, count; bool see; };     // what came out: its corners' place, see-through or not
	std::vector<gpu_part> m_gpu_parts;
	std::vector<std::vector<gpu_run>> m_gpu_runs;
	std::vector<fit_job> m_gpu_plan_jobs;
	std::vector<float> m_gpu_v;
	bool m_gpu_now = false;
	std::atomic<uint64_t> m_gpu_wait_us{0};
	std::atomic<int> m_gpu_quads{0};
	bool start_gpu();
	void gpu_free(const picture_op &o, int y0, int y1, bool checker);
	void draw_gpu();
"""))
# ... and the backdrops that scroll, from the maps it keeps
edit('src/machine/model1.h',
 ('		bool made = false, made_as = false;               // its image', '		const uint32_t *sky = nullptr;                    // a panorama (2048 across): it, its rows and its making\n		int sky_rows = 0;\n		uint64_t sky_gen = 0;\n		bool strips = false;                              // drawn from the chip\'s maps\n		bool made = false, made_as = false;               // its image'),
 ('	void draw_gpu();\n', """	void draw_gpu();
	struct gpu_map_job { int map, y0, y1; const uint32_t *sky; };
	std::vector<gpu_map_job> m_gpu_map_jobs;
	std::pair<uint64_t, uint64_t> m_gpu_map_rows[4][64]{};     // each row of tiles there: which making of it, and of its colours
	uint64_t m_gpu_sky_gen = ~0ull;
	bool strips_do(const backdrop_plan &p, bool stretch) const;
	void note_strips(const backdrop_plan &p);
	void make_map(const gpu_map_job &j);
	template <class BOX> int draw_strips(const picture_op &o, int first, BOX box);
"""))
edit('src/machine/s24tile.h',
 ('		tile_row &tiles = m_tile_rows[l][ty];\n', '		tile_row &tiles = m_tile_rows[l][ty];\n		m_row_changes[l][ty]++;\n'),
 ('	tile_row m_tile_rows[4][64]{};\n', '	tile_row m_tile_rows[4][64]{};\n	uint32_t m_row_changes[4][64]{};\n'),
 ('	bool split(int layer) const {', """	// A row of tiles' map and place in it, how many times it has changed, and a map's rows of pens
	std::pair<int, int> place(const tile_row *t) const { const int i = int(t - &m_tile_rows[0][0]); return { i >> 6, i & 63 }; }
	uint32_t row_changes(int map, int ty) const { return m_row_changes[map][ty]; }
	const uint16_t *map_row(int map, int y) const { return &pix[map][size_t(y) * 512]; }
	bool split(int layer) const {"""))

# Each car's faces ordered on a thread of its own: a car's order looks at nothing of the others'
edit('src/machine/model1_video.cpp',
 ('	for (const auto &[group, indices] : groups) {\n		if (indices.size() < 2) continue;\n', """	std::vector<const std::pair<const uint16_t, std::vector<int>> *> to_order;
	for (const auto &g : groups) if (g.second.size() >= 2) to_order.push_back(&g);
	const bool alone = to_order.size() < 2;
	const auto order_group = [&](int which) {
		const uint16_t group = to_order[which]->first;
		const std::vector<int> &indices = to_order[which]->second;
"""),
 ('		const int shares = faces.size() < 48 ? 1 : SHARES;\n', '		const int shares = !alone || faces.size() < 48 ? 1 : SHARES;\n'),
 ('if (pairs(share, &any, wrong)) any = true; });\n		if (!any) continue;\n', 'if (pairs(share, &any, wrong)) any = true; });\n		if (!any) return;\n'),
 ('cyclic part ordering for group %u\\n", unsigned(group));\n			continue;\n', 'cyclic part ordering for group %u\\n", unsigned(group));\n			return;\n'),
 ('		for (size_t i = 0; i < indices.size(); i++) ind[indices[i]] = ordered[i];\n	}\n', """		for (size_t i = 0; i < indices.size(); i++) ind[indices[i]] = ordered[i];
	};
	if (alone) { if (!to_order.empty()) order_group(0); }
	else parallel_jobs(int(to_order.size()), order_group);
"""))
