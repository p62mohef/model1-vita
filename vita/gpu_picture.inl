// The noted picture drawn by a graphics chip (included by picture_async.inl; gpu_out.h): the layers are images it puts
// over one another, mixing their rows itself, and the polygons go as trapezoids with the very edges fill_corners has.
// The checkerboard of the see-through polygons, and the HUD the ones above it mustn't cover, are the picture's alpha.

namespace {
// What fill_corners and draw_wireframe_line fill, as four-cornered pieces. A pixel is in when its centre is; the
// spans have both ends in, so the edges go half a pixel out, and 1/16 on, for the ones that fall on a centre
struct quad_maker
{
	std::vector<model1_gpu_out::corner> &out;
	int cx1, cx2, cy1, cy2;               // the clip, both ends in
	uint32_t colour = 0;
	static constexpr float ON = 1 / 16.0f;
	struct at { float x, y; };

	void piece(const at *p, int n)        // convex
	{
		at a[12], b[12];
		const float lim[4] = { float(cx1), float(cx2 + 1), float(cy1), float(cy2 + 1) };
		for (int side = 0; side < 4; side++) {
			const auto off = [&](const at &q) { return side == 0 ? q.x - lim[0] : side == 1 ? lim[1] - q.x : side == 2 ? q.y - lim[2] : lim[3] - q.y; };
			bool cut = false;
			for (int i = 0; i < n; i++) cut |= off(p[i]) < 0;
			if (!cut) continue;
			at *const to = p == a ? b : a;
			int k = 0;
			for (int i = 0; i < n; i++) {
				const at &q = p[i], &r = p[i + 1 < n ? i + 1 : 0];
				const float d = off(q), e = off(r);
				if (d >= 0) to[k++] = q;
				if ((d < 0) != (e < 0)) { const float t = d / (d - e); to[k++] = { q.x + (r.x - q.x) * t, q.y + (r.y - q.y) * t }; }
			}
			p = to; n = k;
			if (n < 3) return;
		}
		for (int i = 1; i + 1 < n; i += 2) {
			const at &c = p[i + 2 < n ? i + 2 : i + 1];
			out.push_back({ p[0].x, p[0].y, 0.5f, colour }); out.push_back({ p[i].x, p[i].y, 0.5f, colour });
			out.push_back({ p[i + 1].x, p[i + 1].y, 0.5f, colour }); out.push_back({ c.x, c.y, 0.5f, colour });
		}
	}
	// (fill_slope) rows y1 to y2, that one out; `last`: and its row too, where the filler ends with a line
	void slope(int32_t x1, int32_t x2, int32_t sl1, int32_t sl2, int32_t y1, int32_t y2, int32_t *nx1, int32_t *nx2, bool last)
	{
		if (y1 > cy2) return;
		if (y2 <= cy1) {
			*nx1 = x1 + (y2 - y1) * sl1; *nx2 = x2 + (y2 - y1) * sl2;
			if (!last || y2 < cy1) return;
			line(y2, *nx1, *nx2);
			return;
		}
		if (y2 > cy2) { y2 = cy2 + 1; last = false; }
		if (y1 < cy1) { x1 += (cy1 - y1) * sl1; x2 += (cy1 - y1) * sl2; y1 = cy1; }
		if (x1 > x2 || (x1 == x2 && sl1 > sl2)) { std::swap(x1, x2); std::swap(sl1, sl2); std::swap(nx1, nx2); }
		const int rows = std::max(0, y2 - y1);
		*nx1 = x1 + rows * sl1; *nx2 = x2 + rows * sl2;
		span(y1, rows + last, x1, x2, sl1, sl2);
	}
	void line(int y, int32_t x1, int32_t x2) { if (y >= cy1 && y <= cy2) span(y, 1, x1, x2, 0, 0); }
	void span(int y, int rows, int32_t x1, int32_t x2, int32_t sl1, int32_t sl2)
	{
		if (rows <= 0) return;
		constexpr float ONE = 1 / 65536.0f;
		const float s1 = sl1 * ONE, s2 = sl2 * ONE, l0 = x1 * ONE - 0.5f + ON, r0 = x2 * ONE + 0.5f + ON;
		float a = -0.5f, b = rows - 0.5f;          // (rows from the first one's centre)
		const float wide = r0 - l0, more = s2 - s1;                       // at row k: wide + k * more
		if (wide + a * more < 0) { if (more <= 0) return; a = -wide / more; }
		if (wide + b * more < 0) { if (more >= 0) return; b = -wide / more; }
		if (a >= b) return;
		const float ya = y + 0.5f + a, yb = y + 0.5f + b;
		const at p[4] = { { l0 + s1 * a, ya }, { r0 + s2 * a, ya }, { r0 + s2 * b, yb }, { l0 + s1 * b, yb } };
		piece(p, 4);
	}
	void wire(int x1, int y1, int x2, int y2)      // (line_pixels)
	{
		const double lx1 = x1, ly1 = y1, cdx = double(x2) - lx1, cdy = double(y2) - ly1;
		const double p[4] = { -cdx, cdx, -cdy, cdy }, q[4] = { lx1 - cx1, cx2 - lx1, ly1 - cy1, cy2 - ly1 };
		double t0 = 0, t1 = 1;
		for (int i = 0; i < 4; i++) {
			if (p[i] == 0) { if (q[i] < 0) return; continue; }
			const double t = q[i] / p[i];
			if (p[i] < 0) t0 = std::max(t0, t); else t1 = std::min(t1, t);
		}
		if (t0 > t1) return;
		if (t1 < 1) { x2 = int(std::lround(lx1 + t1 * cdx)); y2 = int(std::lround(ly1 + t1 * cdy)); }
		if (t0 > 0) { x1 = int(std::lround(lx1 + t0 * cdx)); y1 = int(std::lround(ly1 + t0 * cdy)); }
		const bool tall = std::abs(y2 - y1) > std::abs(x2 - x1);
		if (tall) { std::swap(x1, y1); std::swap(x2, y2); }
		if (x1 > x2) { std::swap(x1, x2); std::swap(y1, y2); }
		const float s = x2 > x1 ? float(y2 - y1) / float(x2 - x1) : 0, ya = y1 + 0.5f + ON - s / 2, yb = y2 + 0.5f + ON + s / 2;
		at c[4] = { { float(x1), ya - 0.5f }, { float(x2 + 1), yb - 0.5f }, { float(x2 + 1), yb + 0.5f }, { float(x1), ya + 0.5f } };
		if (tall) for (at &k : c) std::swap(k.x, k.y);
		piece(c, 4);
	}
	void face(const model1::spoint_t *s)           // (fill_face and fill_corners)
	{
		int b = 0;
		bool three = false;
		for (int i = 1; i < 4 && !three; i++) {
			if (s[i].x == s[0].x && s[i].y == s[0].y) continue;
			if (!b) b = i;
			else three = s[i].x != s[b].x || s[i].y != s[b].y;
		}
		if (b && !three) { wire(s[0].x, s[0].y, s[b].x, s[b].y); return; }
		model1::spoint_t p[8];
		int pmin = 0, pmax = 0;
		for (int i = 0; i < 4; i++) { p[i].x = p[i + 4].x = int32_t(uint32_t(s[i].x) << 16); p[i].y = p[i + 4].y = s[i].y; }
		for (int i = 1; i < 4; i++) { if (p[i].y < p[pmin].y) pmin = i; if (p[i].y > p[pmax].y) pmax = i; }
		int32_t cury = p[pmin].y, limy = p[pmax].y, x1, x2, sl1, sl2;
		if (cury == limy) {
			x1 = x2 = p[0].x;
			for (int i = 1; i < 4; i++) { x1 = std::min(x1, p[i].x); x2 = std::max(x2, p[i].x); }
			line(cury, x1, x2);
			return;
		}
		if (cury > cy2 || limy <= cy1) return;
		limy = std::min(limy, int32_t(cy2));
		int ps1 = pmin + 4, ps2 = pmin;
		const auto left = [&] { while (p[ps1 - 1].y == cury) ps1--; x1 = p[ps1].x; sl1 = (x1 - p[ps1 - 1].x) / (cury - p[ps1 - 1].y); };
		const auto right = [&] { while (p[ps2 + 1].y == cury) ps2++; x2 = p[ps2].x; sl2 = (x2 - p[ps2 + 1].x) / (cury - p[ps2 + 1].y); };
		left(); right();
		for (;;) {
			const int32_t y1 = p[ps1 - 1].y, y2 = p[ps2 + 1].y, next = std::min(y1, y2);
			slope(x1, x2, sl1, sl2, cury, next, &x1, &x2, next == limy);
			cury = next;
			if (cury >= limy) return;
			if (y1 == next) { ps1--; }
			if (y2 == next) { ps2++; }
			if (y1 == next) left();
			if (y2 == next) right();
		}
	}
};
}

// Whether this picture goes that way, and its layers' and backdrops' work, for whoever is free while the 3D is walked
bool model1::start_gpu()
{
	m_gpu_now = picture_gpu && m_fit_w == model1_gpu_out::W && m_fit_h == model1_gpu_out::H && !m_draw_keep;
	if (!m_gpu_now) return false;
	const uint64_t t0 = phases.now ? phases.now() : 0;
	picture_gpu->wait();
	if (phases.now) m_gpu_wait_us += phases.now() - t0;
	m_ahead_way = -1;
	m_ahead_under = 0;
	for (auto &s : m_ahead_state) s = AHEAD_NO;
	for (size_t i = 0; i < m_draw_ops.size(); i++) m_draw_ops[i].order = int(i);
	m_ahead_ops = m_draw_ops;
	fit_begin();
	const int layers = int(m_fit_jobs.size());
	m_gpu_plan_jobs.clear();
	for (const picture_op &o : m_ahead_ops) {
		if (o.what != picture_op::LAYER || !o.plan) continue;
		backdrop_plan &p = m_plans[o.plan - m_plans];
		if (p.made && p.made_as == o.stretch) continue;
		p.made = true; p.made_as = o.stretch;
		for (int y = 0; y < SCREEN_H; y += FIT_ROWS) m_gpu_plan_jobs.push_back({ &o, y });
	}
	const int all = layers + int(m_gpu_plan_jobs.size());
	row_pool::get().spare(all, all, [this, layers](int i) {
		if (i < layers) { fit_do(i); return; }
		const uint64_t t0 = phases.now ? phases.now() : 0;
		const fit_job &j = m_gpu_plan_jobs[i - layers];
		const backdrop_plan &p = *j.o->plan;
		uint32_t *const px = picture_gpu->layers[8 + (&p - m_plans)];
		for (int y = j.y; y < std::min(SCREEN_H, j.y + FIT_ROWS); y++) {
			uint64_t plain;
			uint32_t colour;
			if (p.some[y]) make_row(p, y, j.o->stretch, px + size_t(y) * m_fit_w, plain, colour);
			else std::fill_n(px + size_t(y) * m_fit_w, m_fit_w, KEY);      // (its neighbour's row is mixed with it)
		}
		if (phases.now) m_part_us[PART_PUT] += phases.now() - t0;
	});
	return true;
}

// The HUD where the polygons above it may be, as build_overlay_mask looks at it: 0 where they mustn't cover it
void model1::gpu_free(const picture_op &o, int y0, int y1, bool checker)
{
	const int w = m_fit_w, cols = SCREEN_W + 2 * m_ext, from = m_fit_col[o.bx1], to = m_fit_col[o.bx2] + 1;
	uint32_t hud[2048];
	uint8_t line[2][model1_gpu_out::W];
	for (int y = y0, last = -1; y < y1; y++) {
		const int row = m_fit_rows[y].near;
		if (row != last) {
			std::fill(hud + from, hud + to, KEY);
			for (int l : { 7, 5, 3, 1 }) {
				const layer_cache &c = m_layer_cache[l];
				if (c.x0[row] >= c.x1[row]) continue;
				auto put = [&](int a, int b) { if (std::max(a, from) < std::min(b, to)) put_row(hud, &c.px.pix(row), std::max(a, from), std::min(b, to)); };
				if (c.cells.empty()) put(c.x0[row], c.x1[row]); else c.cells[row].runs(cols, put);
				if (!c.sides && c.curtain[row]) {
					std::fill_n(hud, m_ext, curtain_pixel(c, row, 0));
					std::fill(hud + m_ext + SCREEN_W, hud + cols, curtain_pixel(c, row, m_ext + SCREEN_W));
				}
			}
			for (int x = o.bx1; x <= o.bx2; x++) line[0][x] = overlay_blocked(hud[m_fit_col[x]]) ? 0 : 255;
			last = row;
		}
		const size_t n = size_t(o.bx2 - o.bx1 + 1);
		memcpy(picture_gpu->alphas[model1_gpu_out::FREE] + size_t(y) * w + o.bx1, line[0] + o.bx1, n);
		if (!checker) continue;
		for (int x = o.bx1; x <= o.bx2; x++) line[1][x] = (x ^ y) & 1 ? 0 : line[0][x];
		memcpy(picture_gpu->alphas[model1_gpu_out::FREE_CHECKER] + size_t(y) * w + o.bx1, line[1] + o.bx1, n);
	}
}

void model1::draw_gpu()
{
	auto &gpu = *picture_gpu;
	const auto sort_batch = [&](int i) {
		const picture_op &o = m_draw_ops[i];
		if (o.what != picture_op::BATCH || !o.sort || o.count < 2) return;
		const uint64_t t0 = phases.now ? phases.now() : 0;
		sort_noted(m_draw_quads.data() + o.first, o.count);
		if (phases.now) m_part_us[PART_SORT] += phases.now() - t0;
	};
	if (m_video->occlusion_group) for (size_t i = 0; i < m_draw_ops.size(); i++) sort_batch(int(i));
	else parallel_jobs(int(m_draw_ops.size()), sort_batch);
	row_pool::get().spare_end();
	fit_end();

	// The polygons' corners, some polygons to each thread; and the HUD's shape, some rows
	constexpr int SOME = 64, ROWS = 32;
	m_gpu_parts.clear();
	bool above = false, plain_moire = false;
	int above_at = -1;
	size_t runs = 0;
	for (size_t i = 0; i < m_draw_ops.size(); i++) {
		picture_op &o = m_draw_ops[i];
		if (o.what == picture_op::ABOVE) { above = true; above_at = int(i); }
		else if (o.what == picture_op::ABOVE_END) above = false;
		else if (o.what == picture_op::BATCH && o.count && o.bx1 <= o.bx2 && o.by1 <= o.by2)
			for (int k = 0; k < o.count; k += SOME) m_gpu_parts.push_back({ int(i), k, std::min(o.count, k + SOME), above ? above_at : -1 });
	}
	if (m_gpu_runs.size() < m_gpu_parts.size()) m_gpu_runs.resize(m_gpu_parts.size());
	std::atomic<int> used{ 0 };
	std::atomic<bool> moire{ false }, above_moire{ false };
	parallel_jobs(int(m_gpu_parts.size()), [&](int i) {
		const uint64_t t0 = phases.now ? phases.now() : 0;
		static thread_local std::vector<model1_gpu_out::corner> made;
		const gpu_part &part = m_gpu_parts[i];
		const picture_op &o = m_draw_ops[part.op];
		auto &mine = m_gpu_runs[i];
		mine.clear(); made.clear();
		quad_maker to{ made, std::max(o.x1, 0), std::min(o.x2, m_fit_w - 1), std::max(o.y1, 0), std::min(o.y2, m_fit_h - 1) };
		const noted_quad *q = m_draw_quads.data() + o.first;
		for (int k = part.from; k < part.to; k++) {
			int color = q[k].f->col;
			if (color < 0) color = -1 - color;
			const bool see = (color & MOIRE) != 0;
			to.colour = 0xff000000 | (color & 0xff) << 16 | (color & 0xff00) | (color >> 16 & 0xff);
			const int was = int(made.size() / 4);
			to.face(q[k].f->s);
			const int now = int(made.size() / 4);
			if (now == was) continue;
			if (mine.empty() || mine.back().see != see) mine.push_back({ was, 0, see });
			mine.back().count = now - mine.back().first;
			if (see) (part.above >= 0 ? above_moire : moire) = true;
		}
		const int n = int(made.size() / 4), first = used.fetch_add(n);
		if (first + n > model1_gpu_out::QUADS) mine.clear();                    // (no room: not seen in any game)
		else if (n) memcpy(gpu.corners + size_t(first) * 4, made.data(), made.size() * sizeof made[0]);
		for (auto &r : mine) r.first += first;
		if (phases.now) m_part_us[PART_POLYGONS] += phases.now() - t0;
	});
	for (const picture_op &o : m_draw_ops) if (o.what == picture_op::ABOVE && o.bx1 <= o.bx2 && o.by1 <= o.by2) {
		const int a = std::max(0, o.by1), b = std::min(m_fit_h, o.by2 + 1);
		parallel_jobs((b - a + ROWS - 1) / ROWS, [&](int k) {
			const uint64_t t0 = phases.now ? phases.now() : 0;
			gpu_free(o, a + k * ROWS, std::min(b, a + (k + 1) * ROWS), above_moire);
			if (phases.now) m_part_us[PART_ABOVE] += phases.now() - t0;
		});
	}

	const uint64_t t0 = phases.now ? phases.now() : 0;
	int space = used;                            // (a few more, for the plain ones)
	const auto box = [&](int x1, int x2, uint32_t c) {
		if (space >= model1_gpu_out::QUADS || x1 >= x2) return;
		c = 0xff000000 | (c & 0xff) << 16 | (c & 0xff00) | (c >> 16 & 0xff);
		model1_gpu_out::corner *k = gpu.corners + size_t(space) * 4;
		k[0] = { float(x1), 0, 0.5f, c }; k[1] = { float(x2), 0, 0.5f, c }; k[2] = { float(x2), float(m_fit_h), 0.5f, c }; k[3] = { float(x1), float(m_fit_h), 0.5f, c };
		gpu.quads(space++, 1, false);
	};
	if (int(m_gpu_v.size()) != m_fit_h) { m_gpu_v.resize(m_fit_h); for (int y = 0; y < m_fit_h; y++) m_gpu_v[y] = m_fit_rows[y].from + 0.5f + m_fit_rows[y].share / 256.0f; }
	gpu.begin(m_gpu_v.data());
	int alpha = -1, alpha_op = -1;               // what the picture's alpha holds
	const auto want = [&](int which, int op) {
		if (alpha == which && (which == model1_gpu_out::CHECKER || alpha_op == op)) return;
		if (which == model1_gpu_out::CHECKER) gpu.alpha(which, 0, 0, m_fit_w - 1, m_fit_h - 1);
		else { const picture_op &a = m_draw_ops[op]; gpu.alpha(which, a.bx1, a.by1, a.bx2, a.by2); }
		alpha = which; alpha_op = op;
	};
	size_t next = 0;
	for (size_t i = 0; i < m_draw_ops.size(); i++) {
		const picture_op &o = m_draw_ops[i];
		if (o.what == picture_op::FILL) box(0, m_fit_w, o.colour);
		else if (o.what == picture_op::SIDES) {
			const int cols = SCREEN_W + 2 * m_ext;
			box(0, m_ext * m_fit_w / cols, 0); box(((m_ext + SCREEN_W) * m_fit_w + cols - 1) / cols, m_fit_w, 0);
		} else if (o.what == picture_op::LAYER) {
			uint64_t there[model1_gpu_out::H];
			const uint64_t *const some = o.plan ? o.plan->some.data() : m_fit_layers[o.layer].some.data();
			const uint64_t whole_row = ~0ull >> (64 - m_fit_w / 16);
			for (int y = 0; y < m_fit_h; y++) there[y] = (some[m_fit_rows[y].from] | some[m_fit_rows[y].from + (m_fit_rows[y].share ? 1 : 0)]) & whole_row;
			gpu.layer(o.plan ? 8 + int(o.plan - m_plans) : o.layer, there);
		} else if (o.what == picture_op::BATCH) for (; next < m_gpu_parts.size() && m_gpu_parts[next].op == int(i); next++) {
			const int over = m_gpu_parts[next].above;
			for (const gpu_run &r : m_gpu_runs[next]) {
				if (over >= 0) want(r.see ? model1_gpu_out::FREE_CHECKER : model1_gpu_out::FREE, over);
				else if (r.see) want(model1_gpu_out::CHECKER, -1);
				gpu.quads(r.first, r.count, over >= 0 || r.see);
			}
		}
	}
	gpu.end();
	if (phases.now) m_part_us[PART_OUT] += phases.now() - t0;
	m_gpu_quads += space;
}
