// The picture on threads of its own (included at the end of model1_video.cpp). screen_update reads the
// game's state on the machine's thread as always, but with m_pic_rec on it only notes what to draw: fills,
// layers (kept images), and where the 3D goes. The 3D's list is copied, and the game's hooks asked about
// its objects (ask_3d). Then, while the next frame runs, the picture's thread walks that copy (walk_3d),
// noting batches of polygons, and every thread carries out all the steps for its own rows.
// The walk also makes the list's uploads to the 3D's memory: the machine's thread waits for its end before
// touching that memory (finish_walk), and for the picture's (finish_picture) before the next one.

void model1::set_picture_thread(bool on)
{
	finish_picture();
	m_pic_async = on;
}

#include "picture_fit.inl"
#include "walk_apart.inl"

void model1::begin_picture(bool g3)
{
	finish_picture();                     // (first: its walk uses all of this)
	m_pic_rec = false;
	if (!m_pic_async) return;
	m_quadpt = m_quadbase = m_quaddb.get();
	m_pointpt = m_pointbase = m_pointdb.get();
	if (g3 || m_tile_slide_interpolating || m_parts || m_smooth || m_scale != 1 || m_edge_aa || m_free_cam || m_replay_camera_active || m_regions.replay_presentation ||
		m_rear_view || !m_screens.empty() || rt_shadows_enabled() || rt_reflections_enabled() || m_gameplay.wireframe) { m_xlat_changed = true; m_fit_failed = m_fit_w != 0; return; }
	m_pic_ops.clear();
	m_pic_rec = true;
}

// Both passes over the 3D's list on the machine's thread, drawing nothing: the game's hooks asked about each
// object (they read its memory), and all else the walk needs copied
void model1::ask_3d(bitmap_rgb32 &bitmap, const rectangle &cliprect)
{
	static const bool no_polys = getenv("M1_NO_POLYS") != nullptr;
	m_above_hud_seen = false;
	picture_op fill;
	fill.colour = m_pens[0];
	m_pic_ops.push_back(fill);
	if (no_polys) return;
	m_walk = WALK_ASK;
	m_walk_objects.clear();
	m_walk_matrix = m_walk_words = 0;
	const float zoomx = m_view->zoomx, zoomy = m_view->zoomy;
	tgp_render(bitmap, cliprect, RENDER_BELOW_HUD);
	if (m_above_hud_seen) tgp_render(bitmap, cliprect, RENDER_ABOVE_HUD);
	m_walk = WALK_LIVE;
	m_view->zoomx = zoomx; m_view->zoomy = zoomy;
	m_walk_list.resize(0x8000);
	if (m_walk_shown) std::copy_n(m_display_list_current, std::min<size_t>(m_walk_words, 0x8000), m_walk_list.data());
	m_walk_pens.assign(m_paletteram16 + 0x1000, m_paletteram16 + 0x1400);
	if (m_xlat_changed) m_walk_xlat.assign(m_color_xlat, m_color_xlat + 0x6000);
	m_xlat_changed = false;
	m_walk_odd = m_screen->frame_number() & 1;
	m_walk_pen0 = m_palette->pen(0);
	m_walk_pinned = hud_edge_pinning_active();
}

// On the picture's thread: the 3D's batches noted where the picture has its WALKs
void model1::walk_3d()
{
	const rectangle clip = m_bitmap.cliprect();
	m_walk = WALK_APART;
	m_pic_rec = true;
	m_display_list_current = m_walk_list.data();
	m_walk_object = m_walk_matrix = 0;
	m_frame_quads = 0;
	m_pic_ops.clear();
	begin_walk();
	for (const picture_op &o : m_draw_ops) {
		if (o.what == picture_op::WALK) tgp_render(m_bitmap, clip, RENDER_BELOW_HUD);
		else if (o.what == picture_op::WALK_ABOVE) {
			picture_op a;
			a.what = picture_op::ABOVE;
			m_pic_ops.push_back(a);
			tgp_render(m_bitmap, clip, RENDER_ABOVE_HUD);
			a.what = picture_op::ABOVE_END;
			m_pic_ops.push_back(a);
		} else m_pic_ops.push_back(o);
	}
	settle_walk();
	for (size_t i = 0; i < m_pic_ops.size(); i++) if (m_pic_ops[i].what == picture_op::ABOVE) note_above(i);
	m_draw_ops.swap(m_pic_ops);
	m_draw_quads.swap(m_pic_quads);
	m_last_quads = m_frame_quads;
	m_pic_rec = false;
	m_walk = WALK_LIVE;
}

// The polygons above the HUD, from op `begin` on: where they can have drawn, which is all that's kept and restored
void model1::note_above(size_t begin)
{
	picture_op &b = m_pic_ops[begin];
	b.bx1 = b.by1 = INT_MAX; b.bx2 = b.by2 = INT_MIN;
	size_t i = begin + 1;
	for (; m_pic_ops[i].what != picture_op::ABOVE_END; i++) {
		const picture_op &o = m_pic_ops[i];
		if (o.what != picture_op::BATCH || !o.count || o.bx1 > o.bx2 || o.by1 > o.by2) continue;
		b.bx1 = std::min(b.bx1, o.bx1); b.bx2 = std::max(b.bx2, o.bx2);
		b.by1 = std::min(b.by1, o.by1); b.by2 = std::max(b.by2, o.by2);
	}
	m_pic_ops[i] = b;
	m_pic_ops[i].what = picture_op::ABOVE_END;
}

void model1::draw_noted(bitmap_rgb32 &bitmap, uint32_t *all_kept, int y0, int y1, const picture_op *from, const picture_op *to)
{
	const int w = bitmap.width(), h = bitmap.height(), cols = SCREEN_W + 2 * m_ext;
	int doing = -1;                                            // (what the time goes in)
	uint64_t since = 0;
	auto part = [&](int next) {
		if (next == doing || !phases.now) return;
		const uint64_t t = phases.now();
		if (doing >= 0) m_part_us[doing] += t - since;
		doing = next; since = t;
	};
	for (; from != to; from++) { const picture_op &o = *from; part(o.what == picture_op::BATCH ? PART_POLYGONS : o.what == picture_op::ABOVE || o.what == picture_op::ABOVE_END ? PART_ABOVE : PART_PUT); switch (o.what) {
	case picture_op::FILL:
		for (int y = y0; y < y1; y++) {
			if (m_fit_w) runs_of(~fit_hidden(o, y) & ~0ull >> (64 - w / 16), [&](int a, int b) { std::fill(&bitmap.pix(y, a * 16), &bitmap.pix(y) + b * 16, o.colour); });
			else std::fill_n(&bitmap.pix(y), w, o.colour);
		}
		break;
	case picture_op::LAYER:
		if (o.plan) { put_backdrop(bitmap, o, y0, y1); break; }
		if (m_fit_w) { for (int y = y0; y < y1; y++) fit_put(bitmap, o, y, fit_hidden(o, y)); break; }
		for (int y = y0; y < y1; y++) {
			if (o.x0s && o.x0s[y] >= o.x1s[y]) continue;
			uint32_t *const d = &bitmap.pix(y);
			if (o.stretch) {
				const uint32_t *const src = &o.src->pix(y);
				const int16_t *const from = m_pic_stretch.data();
				for (int x = 0; x < w; x++) { const uint32_t c = src[from[x]]; if (c != KEY) d[x] = c; }
				continue;
			}
			put_row(d, &o.src->pix(y), o.x0s ? o.x0s[y] : 0, o.x0s ? o.x1s[y] : o.src->width());
			if (o.cache && o.cache->curtain[y]) {
				std::fill_n(d, m_ext, curtain_pixel(*o.cache, y, 0));
				std::fill(d + m_ext + SCREEN_W, d + o.src->width(), curtain_pixel(*o.cache, y, m_ext + SCREEN_W));
			}
		}
		break;
	case picture_op::BATCH: {
		const int a = std::max(y0, o.y1), b = std::min(y1 - 1, o.y2);
		if (a > b || a > o.by2 || b < o.by1) break;
		view_t &v = m_pic_view[(y0 * PIC_BANDS + h - 1) / h];
		v.x1 = o.x1; v.x2 = o.x2; v.y1 = a; v.y2 = b;
		v.band = true; v.full_y1 = o.y1; v.full_y2 = o.y2;
		t_banded = true; t_full_clip = rectangle(o.x1, o.x2, o.y1, o.y2); t_band_y1 = a; t_band_y2 = b;
		const noted_quad *q = m_draw_quads.data() + o.first;
		for (int i = 0; i < o.count; i++, q++)
			if (q->y2 >= a - 1 && q->y1 <= b + 1) fill_face(bitmap, &v, q->f->s, q->f->col);
		t_banded = false; t_band_y1 = -(1 << 30); t_band_y2 = 1 << 30;
		break;
	}
	case picture_op::ABOVE:
		for (int y = std::max(y0, o.by1); y < y1 && y <= o.by2; y++)
			std::copy_n(&bitmap.pix(y, o.bx1), o.bx2 - o.bx1 + 1, &all_kept[size_t(y) * w + o.bx1]);
		break;
	case picture_op::ABOVE_END:
		// (build_overlay_mask and apply_overlay_stencil, for the rows and columns drawn in)
		for (int y = std::max(y0, o.by1), last = -1; y < y1 && y <= o.by2; y++) {
			uint32_t hud[2048];
			if (m_fit_w) {                   // (looked at where the row and the column fall in the arcade's)
				const int row = m_fit_rows[y].near, from = m_fit_col[o.bx1], to = m_fit_col[o.bx2] + 1;
				if (row != last) std::fill(hud + from, hud + to, KEY);
				if (row != last) for (int l : { 7, 5, 3, 1 }) {
					const layer_cache &c = m_layer_cache[l];
					if (c.x0[row] >= c.x1[row]) continue;
					auto put = [&](int a, int b) { if (std::max(a, from) < std::min(b, to)) put_row(hud, &c.px.pix(row), std::max(a, from), std::min(b, to)); };
					if (c.cells.empty()) put(c.x0[row], c.x1[row]); else c.cells[row].runs(cols, put);
					if (!c.sides && c.curtain[row]) {
						std::fill_n(hud, m_ext, curtain_pixel(c, row, 0));
						std::fill(hud + m_ext + SCREEN_W, hud + cols, curtain_pixel(c, row, m_ext + SCREEN_W));
					}
				}
				last = row;
				uint32_t *const d = &bitmap.pix(y);
				const uint32_t *const kept = &all_kept[size_t(y) * w];
				for (int x = o.bx1; x <= o.bx2; x++) if (overlay_blocked(hud[m_fit_col[x]])) d[x] = kept[x];
				continue;
			}
			std::fill(hud + o.bx1, hud + o.bx2 + 1, KEY);
			for (int l : { 7, 5, 3, 1 }) {
				const layer_cache &c = m_layer_cache[l];
				if (c.x0[y] >= c.x1[y]) continue;
				put_row(hud, &c.px.pix(y), std::max(int(c.x0[y]), o.bx1), std::min(int(c.x1[y]), o.bx2 + 1));
				if (!c.sides && c.curtain[y]) {
					for (int x = o.bx1; x < std::min(m_ext, o.bx2 + 1); x++) hud[x] = curtain_pixel(c, y, x);
					for (int x = std::max(o.bx1, m_ext + SCREEN_W); x <= o.bx2; x++) hud[x] = curtain_pixel(c, y, x);
				}
			}
			uint32_t *const d = &bitmap.pix(y);
			const uint32_t *const kept = &all_kept[size_t(y) * w];
			for (int x = o.bx1; x <= o.bx2; x++) if (overlay_blocked(hud[x])) d[x] = kept[x];
		}
		break;
	case picture_op::WALK: case picture_op::WALK_ABOVE: break;       // (their batches are in their place by now)
	case picture_op::SIDES:
		for (int y = y0; y < y1; y++) {
			std::fill_n(&bitmap.pix(y), m_ext * w / cols, 0u);
			std::fill(&bitmap.pix(y, ((m_ext + SCREEN_W) * w + cols - 1) / cols), &bitmap.pix(y) + w, 0u);
		}
		break;
	} }
	part(-1);
}

// While the 3D's list is walked, for whoever has nothing else to do: the layers enlarged, and then what's under the
// 3D put on in some of the bands, which take up from there later
void model1::start_ahead()
{
	static const int fixed = getenv("M1_AHEAD") ? std::clamp(atoi(getenv("M1_AHEAD")), 0, PIC_BANDS) : -1;       // (testing)
	m_ahead_way = -1;
	m_ahead_under = 0;
	for (auto &s : m_ahead_state) s = AHEAD_NO;
	for (size_t i = 0; i < m_draw_ops.size(); i++) m_draw_ops[i].order = int(i);
	if (!m_fit_w) return;
	m_ahead_ops = m_draw_ops;
	fit_begin();
	size_t under = 0;
	bool any = false;
	while (under < m_ahead_ops.size() && m_ahead_ops[under].what != picture_op::WALK && m_ahead_ops[under].what != picture_op::WALK_ABOVE) any |= m_ahead_ops[under++].what == picture_op::LAYER;
	const int first = int(m_fit_jobs.size());
	int bands = 0;
	if (any && under < m_ahead_ops.size() && picture_rows) {
		if (fixed >= 0) bands = fixed;
		else {
			const unsigned turn = m_ahead_turn++ & 7;
			m_ahead_way = turn < 3 ? int(turn) : m_ahead_best;
			bands = AHEAD_WAYS[m_ahead_way];
		}
	}
	if (bands) m_ahead_under = int(under);
	row_pool::get().spare(first + bands, first, [this, first](int i) {
		if (i < first) { fit_do(i); return; }
		i -= first;
		m_ahead_state[i] = AHEAD_DOING;
		const uint64_t t0 = phases.now ? phases.now() : 0;
		const int w = m_bitmap.width(), h = m_bitmap.height(), y0 = h * i / PIC_BANDS, y1 = h * (i + 1) / PIC_BANDS;
		auto &own = m_ahead_rows[i];
		if (own.size() < size_t(h / PIC_BANDS + 1) * w) own.resize(size_t(h / PIC_BANDS + 1) * w);
		bitmap_rgb32 rows;
		rows.borrow(own.data(), y0, w, h);
		draw_noted(rows, nullptr, y0, y1, m_ahead_ops.data(), m_ahead_ops.data() + m_ahead_under);
		if (phases.now) m_part_us[PART_AHEAD] += phases.now() - t0;
		m_ahead_bands++;
		m_ahead_state[i] = AHEAD_DONE;
	});
}

void model1::ahead_took(double us)
{
	if (m_ahead_way < 0) return;
	double &t = m_ahead_took[m_ahead_way];
	t += (us - t) * (t ? 1 / 16.0 : 1);
	m_ahead_told[m_ahead_way] = int(t);
	for (int i = 0; i < 3; i++) if (m_ahead_took[i] && m_ahead_took[i] < m_ahead_took[m_ahead_best]) m_ahead_best = i;
}

#include "gpu_picture.inl"

void model1::draw_noted_all()
{
	const int w = m_bitmap.width(), h = m_bitmap.height();
	const auto sort_batch = [&](int i) {                         // the batches in their drawing order
		const picture_op &o = m_draw_ops[i];
		if (o.what != picture_op::BATCH || !o.sort || o.count < 2) return;
		const uint64_t t0 = phases.now ? phases.now() : 0;
		sort_noted(m_draw_quads.data() + o.first, o.count);
		if (phases.now) m_part_us[PART_SORT] += phases.now() - t0;
	};
	if (m_video->occlusion_group) for (size_t i = 0; i < m_draw_ops.size(); i++) sort_batch(int(i));       // (order_object_parts shares out each)
	else parallel_jobs(int(m_draw_ops.size()), sort_batch);
	static const bool all_ahead = getenv("M1_AHEAD_ALL") != nullptr;      // (testing)
	if (m_fit_w) { row_pool::get().spare_end(all_ahead); fit_end(); }
	const picture_op *const ops = m_draw_ops.data(), *const ops_end = ops + m_draw_ops.size();
	picture_in_rows = bool(picture_rows);
	if (!picture_in_rows) {
		m_pic_kept.resize(size_t(w) * h);
		parallel_jobs(PIC_BANDS, [&](int i) { draw_noted(m_bitmap, m_pic_kept.data(), h * i / PIC_BANDS, h * (i + 1) / PIC_BANDS, ops, ops_end); });
		return;
	}
	if (picture_begin) picture_begin();
	int order[PIC_BANDS], n = 0;              // those begun already first, and any still being so last
	int state[PIC_BANDS];
	for (int i = 0; i < PIC_BANDS; i++) state[i] = m_ahead_state[i];
	for (int s : { AHEAD_DONE, AHEAD_NO, AHEAD_DOING }) for (int i = 0; i < PIC_BANDS; i++) if (state[i] == s) order[n++] = i;
	parallel_jobs(PIC_BANDS, [&](int k) {
		const int i = order[k];
		static thread_local std::vector<uint32_t> own;       // a band's rows, and what they keep
		const int y0 = h * i / PIC_BANDS, y1 = h * (i + 1) / PIC_BANDS;
		const size_t size = size_t(h / PIC_BANDS + 1) * w;
		if (own.size() < size * 2) own.resize(size * 2);
		bitmap_rgb32 rows;
		if (state[i] == AHEAD_DOING && m_ahead_state[i] != AHEAD_DONE) row_pool::get().spare_wait();
		uint32_t *const px = state[i] == AHEAD_NO ? own.data() : m_ahead_rows[i].data();
		rows.borrow(px, y0, w, h);
		draw_noted(rows, reinterpret_cast<uint32_t *>(uintptr_t(own.data() + size) - uintptr_t(y0) * w * 4), y0, y1, state[i] == AHEAD_NO ? ops : ops + m_ahead_under, ops_end);
		const uint64_t t0 = phases.now ? phases.now() : 0;
		if (m_draw_keep) std::copy_n(px, size_t(y1 - y0) * w, &m_bitmap.pix(y0));
		picture_rows(px, y0, y1);                    // (it may change them)
		if (phases.now) m_part_us[PART_OUT] += phases.now() - t0;
	});
}

void model1::end_picture()
{
	if (!m_pic_async) return;
	const int tag = picture_tag;
	m_draw_keep = picture_keep;
	if (!m_pic_rec) { picture_in_rows = picture_in_gpu = false; if (picture_ready) picture_ready(m_bitmap, tag); return; }
	m_pic_rec = false;
	m_draw_ops.swap(m_pic_ops);
	m_walk_busy = true;
	m_pic_job.start([this, tag] {
		const uint64_t t0 = phases.now ? phases.now() : 0;
		picture_started = t0;
		picture_in_gpu = start_gpu();
		if (!picture_in_gpu) start_ahead();
		walk_3d();
		m_walk_busy = false;
		row_pool::get().poke();
		if (phases.now) m_walk_us += phases.now() - t0;
		if (picture_in_gpu) draw_gpu(); else draw_noted_all();
		if (picture_ready) picture_ready(m_bitmap, tag);
		if (phases.now) { const uint64_t took = phases.now() - t0; m_pic_us += took; ahead_took(double(took)); }
	});
}
