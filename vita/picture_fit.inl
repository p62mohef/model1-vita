// The picture at the screen's own resolution (set_fit): the 3D is projected straight onto its pixels, and
// the 2D layers are enlarged by a fraction. (Included by picture_async.inl: it only exists as notes.)
// Each output pixel is the mean of what it covers of the layer, so an edge falling inside one is mixed.
// Layers are kept enlarged sideways, row by row, and only what changed is done again; the rows are mixed
// downwards as they are put on. Pixels: colour already weighed, and on top how much of what's below shows
// (0 none, 255 all: KEY). Memory is what's slow on the console: a layer's cells that hold nothing (cell_row)
// aren't looked at, nor the enlarged row's stretches of 16 with nothing, nor what's under a whole one.

bool model1::set_fit(int w, int h)
{
	finish_picture();
	m_fit_w = m_fit_h = 0;
	m_fit_failed = false;
	if (!m_pic_async || w % 4) return false;
	set_aspect(float(w) / h);
	const int cols = SCREEN_W + 2 * m_ext;
	if (w < cols || w > 1024 || w % 16 || cols > 1024 || h < SCREEN_H || h > SCREEN_H * 3) return false;
	m_fit_w = w; m_fit_h = h;
	resize_frame();
	// (sideways, four at a time: which of the four columns from `base` each one starts in and its next, and the next's share)
	const double r = double(cols) / w;
	m_fit_groups.resize(w / 4);
	for (int g = 0; g < w / 4; g++) {
		fit_group &f = m_fit_groups[g];
		f.base = int(g * 4 * r + 1e-9);
		for (int k = 0; k < 4; k++) {
			const int x = g * 4 + k, a = int(x * r + 1e-9);
			const double over = (x + 1) * r - (a + 1);
			const int share = over > 1e-9 ? std::min(255, int(over / r * 256 + 0.5)) : 0;
			for (int b = 0; b < 4; b++) {
				f.a[k * 4 + b] = uint8_t((a - f.base) * 4 + b);
				f.b[k * 4 + b] = uint8_t((std::min(a + (share ? 1 : 0), cols - 1) - f.base) * 4 + b);
				f.share[k * 4 + b] = uint8_t(share);
			}
		}
	}
	m_fit_from.assign(w / 16, {});
	for (int x = 0; x < w; x++) {
		const fit_group &f = m_fit_groups[x / 4];
		for (int k : { f.a[x % 4 * 4], f.b[x % 4 * 4] }) m_fit_from[x / 16].add(f.base + k / 4, 1);
	}
	m_fit_middle = 0;
	cell_row sides;
	sides.add(0, m_ext); sides.add(m_ext + SCREEN_W, cols - m_ext - SCREEN_W);
	for (int s = 0; s < w / 16; s++) m_fit_middle |= uint64_t(!sides.meets(m_fit_from[s])) << s;
	m_stretch_from.clear();
	for (auto &p : m_plans) p.kept = false;
	m_fit_col.resize(w);
	for (int x = 0; x < w; x++) m_fit_col[x] = int16_t(std::min(cols - 1, int((x + 0.5) * r)));
	const double ry = double(SCREEN_H) / h;
	m_fit_rows.resize(h);
	for (int y = 0; y < h; y++) {
		const int a = int(y * ry + 1e-9);
		const double over = (y + 1) * ry - (a + 1);
		const int share = over > 1e-9 && a + 1 < SCREEN_H ? std::min(255, int(over / ry * 256 + 0.5)) : 0;
		m_fit_rows[y] = { int16_t(a), int16_t(share), int16_t(std::min(SCREEN_H - 1, int((y + 0.5) * ry))) };
	}
	for (auto &l : m_fit_layers) l.kept = false;
	return true;
}

static inline uint32_t mix_pixel(uint32_t a, uint32_t b, uint32_t share)
{
	uint32_t out = 0;
	for (int s = 0; s < 32; s += 8) {
		const uint32_t p = a >> s & 255, q = b >> s & 255;
		out |= ((p * 256 + q * share - p * share + 128) >> 8 & 255) << s;
	}
	return out;
}

// The stretches of 16 s0 to s1 of a row `was`, enlarged sideways to d; says which have something and which are whole
// (NOTES off: whole colours only, and nothing to say)
template <bool NOTES> static void enlarge(uint32_t *d, const uint32_t *was, int cols, int s0, int s1, const model1_fit_group *groups, const int16_t *columns, uint64_t &some, uint64_t &whole)
{
	constexpr uint32_t KEY = 0xff000000;
	uint32_t weighed[NOTES ? 1024 + 4 : 1];
	const uint32_t *row = was;
	if (NOTES) {
		const int c0 = columns ? 0 : groups[s0 * 4].base, c1 = columns ? cols : groups[s1 * 4 - 1].base + 4;
		uint32_t odd = 0;                         // colours not weighed yet?
		int c = c0;
#ifdef __ARM_NEON
		// (one look at the end: each time the processor asks NEON for something it waits some twenty cycles)
		uint32x4_t any = vdupq_n_u32(0);
		for (; c + 4 <= c1; c += 4) any = vorrq_u32(any, vandq_u32(vaddq_u32(vld1q_u32(was + c), vdupq_n_u32(1 << 24)), vdupq_n_u32(0xfe000000)));
		const uint32x2_t all = vorr_u32(vget_low_u32(any), vget_high_u32(any));
		odd = vget_lane_u32(vorr_u32(all, vrev64_u32(all)), 0);
#endif
		for (; c < c1; c++) odd |= (was[c] + (1u << 24)) & 0xfe000000;
		if (odd) {
			for (c = c0; c < c1; c++) {
				uint32_t p = was[c];
				const uint32_t t = p >> 24;
				if (t != 0 && t != 255) {
					uint32_t v = t << 24;
					for (int s = 0; s < 24; s += 8) v |= ((p >> s & 255) * (255 - t) + 127) / 255 << s;
					p = v;
				}
				weighed[c] = p;
			}
			row = weighed;
		}
	}
	for (int s = s0; s < s1; s++) {
		uint32_t differs = 0, top = 0;
		if (columns) for (int x = s * 16; x < s * 16 + 16; x++) { d[x] = row[columns[x]]; differs |= d[x] ^ KEY; top |= d[x]; }
		else {
#ifdef __ARM_NEON
			const uint32x4_t key = vdupq_n_u32(KEY);
			uint32x4_t dif = vdupq_n_u32(0), all = dif;
			for (int g = s * 4; g < s * 4 + 4; g++) {
				const model1_fit_group &f = groups[g];
				const uint8x16_t in = vld1q_u8(reinterpret_cast<const uint8_t *>(row + f.base));
				const uint8x8x2_t t = { { vget_low_u8(in), vget_high_u8(in) } };
				const uint8x16_t ia = vld1q_u8(f.a), ib = vld1q_u8(f.b), share = vld1q_u8(f.share);
				const uint8x8_t a0 = vtbl2_u8(t, vget_low_u8(ia)), a1 = vtbl2_u8(t, vget_high_u8(ia));
				const uint8x8_t b0 = vtbl2_u8(t, vget_low_u8(ib)), b1 = vtbl2_u8(t, vget_high_u8(ib));
				const uint16x8_t m0 = vmlsl_u8(vmlal_u8(vshll_n_u8(a0, 8), b0, vget_low_u8(share)), a0, vget_low_u8(share));
				const uint16x8_t m1 = vmlsl_u8(vmlal_u8(vshll_n_u8(a1, 8), b1, vget_high_u8(share)), a1, vget_high_u8(share));
				const uint32x4_t o = vreinterpretq_u32_u8(vcombine_u8(vrshrn_n_u16(m0, 8), vrshrn_n_u16(m1, 8)));
				vst1q_u32(d + g * 4, o);
				if (NOTES) { dif = vorrq_u32(dif, veorq_u32(o, key)); all = vorrq_u32(all, o); }
			}
			if (NOTES) {
				const uint32x2_t a = vorr_u32(vget_low_u32(dif), vget_high_u32(dif)), b = vorr_u32(vget_low_u32(all), vget_high_u32(all));
				const uint64_t two = vget_lane_u64(vreinterpret_u64_u32(vorr_u32(vzip_u32(a, b).val[0], vzip_u32(a, b).val[1])), 0);
				differs = uint32_t(two); top = uint32_t(two >> 32);
			}
#else
			for (int x = s * 16; x < s * 16 + 16; x++) {
				const model1_fit_group &f = groups[x / 4];
				const int k = x % 4;
				d[x] = mix_pixel(row[f.base + f.a[k * 4] / 4], row[f.base + f.b[k * 4] / 4], f.share[k * 4]);
				differs |= d[x] ^ KEY; top |= d[x];
			}
#endif
		}
		if (!NOTES) continue;
		const uint64_t bit = 1ull << s;
		some = differs ? some | bit : some & ~bit;
		whole = top >> 24 ? whole & ~bit : whole | bit;
	}
}

// f(from, to) for every stretch of ones
template <class F> static inline void runs_of(uint64_t bits, F f)
{
	while (bits) {
		const int a = __builtin_ctzll(bits);
		const uint64_t rest = ~(bits >> a);
		const int b = rest ? a + __builtin_ctzll(rest) : 64;
		f(a, std::min(b, 64));
		if (b >= 64) return;
		bits &= ~0ull << b;
	}
}

// Row y of the layer: what isn't as it was, kept and enlarged sideways. (`was` holds nothing outside l.cells, and
// the layer nothing outside its own)
void model1::fit_row(const picture_op &o, int y)
{
	fit_layer &l = m_fit_layers[o.layer];
	const int cols = o.src->width(), w = m_fit_w;
	const bool any = !o.x0s || o.x0s[y] < o.x1s[y], curtain = any && o.cache && o.cache->curtain[y];
	cell_row now, changed;
	if (any) {
		if (curtain || !o.x0s) now.add(0, cols);
		else if (o.cells) now = o.cells[y];
		else now.add(o.x0s[y], o.x1s[y] - o.x0s[y]);
	}
	cell_row both = now;
	both.join(l.cells[y]);
	l.cells[y] = now;
	if (both.none()) return;
	uint32_t *const was = &l.was[size_t(y) * (cols + 4)];
	const uint32_t *src = &o.src->pix(y);
	uint32_t row[1024];
	if (curtain) {
		memcpy(row + m_ext, src + m_ext, SCREEN_W * 4);
		std::fill_n(row, m_ext, curtain_pixel(*o.cache, y, 0));
		std::fill(row + m_ext + SCREEN_W, row + cols, curtain_pixel(*o.cache, y, m_ext + SCREEN_W));
		src = row;
	}
	both.runs(cols, [&](int a, int b) {
		for (int x = a; x < b; x += 8) {
			const int n = std::min(8, b - x);
			__builtin_prefetch(src + x + 32); __builtin_prefetch(was + x + 32, 1);
			uint32_t differs = 0;
			if (n == 8) for (int k = 0; k < 8; k++) differs |= was[x + k] ^ src[x + k];
			else for (int k = 0; k < n; k++) differs |= was[x + k] ^ src[x + k];
			if (!differs) continue;
			for (int k = 0; k < n; k++) was[x + k] = src[x + k];
			changed.add(x, n);
		}
	});
	const int S = w / 16;
	uint64_t redo = 0;
	if (l.anew || (o.stretch && !changed.none())) redo = ~0ull >> (64 - S);
	else changed.runs(cols, [&](int a, int b) {
		for (int s = std::max(0, a * w / cols / 16 - 1); s < S && s * 16 * cols < (b + 1) * w; s++) redo |= uint64_t(changed.meets(m_fit_from[s])) << s;
	});
	runs_of(redo, [&](int s0, int s1) {
		enlarge<true>(l.px + size_t(y) * w, was, cols, s0, s1, m_fit_groups.data(), o.stretch ? m_pic_stretch.data() : nullptr, l.some[y], l.whole[y]);
	});
}

// The layers noted, made ready: every thread some of their rows
static constexpr int FIT_ROWS = 32;
void model1::fit_begin()
{
	m_fit_jobs.clear();
	m_fit_over.clear();
	bool under = true;
	for (const picture_op &o : m_ahead_ops) {
		if (o.what == picture_op::WALK_ABOVE) under = false;       // (what's there by then is kept, and comes back)
		if (o.what != picture_op::LAYER) continue;
		if (under) m_fit_over.push_back(&o);
		if (o.plan) continue;
		fit_layer &l = m_fit_layers[o.layer];
		const int cols = o.src->width();
		uint32_t *const chip = m_gpu_now ? picture_gpu->layers[o.layer] : nullptr;      // (its own memory, or here)
		if (l.was.size() != size_t(cols + 4) * SCREEN_H || l.chip != chip || (!chip && l.wide.size() != size_t(m_fit_w) * SCREEN_H)) l.kept = false;
		if (!l.kept) {
			l.was.assign(size_t(cols + 4) * SCREEN_H, KEY);
			l.chip = chip;
			if (chip) { std::vector<uint32_t>().swap(l.wide); std::fill_n(chip, size_t(m_fit_w) * SCREEN_H, KEY); }
			else l.wide.assign(size_t(m_fit_w) * SCREEN_H, KEY);
			l.px = chip ? chip : l.wide.data();
			l.cells.assign(SCREEN_H, {}); l.some.assign(SCREEN_H, 0); l.whole.assign(SCREEN_H, 0);
			l.kept = true; l.gen = ~0ull; l.stretch = o.stretch;
		}
		l.anew = l.stretch != o.stretch;                      // (its columns taken in the other way)
		l.stretch = o.stretch;
		if (l.gen == o.gen && l.gen != ~0ull && !l.anew) continue;
		for (int y = 0; y < SCREEN_H; y += FIT_ROWS) m_fit_jobs.push_back({ &o, y });
	}
}
void model1::fit_do(int job)
{
	const uint64_t t0 = phases.now ? phases.now() : 0;
	const fit_job &j = m_fit_jobs[job];
	for (int y = j.y; y < std::min(SCREEN_H, j.y + FIT_ROWS); y++) fit_row(*j.o, y);
	if (phases.now) m_part_us[PART_LAYERS] += phases.now() - t0;
}
void model1::fit_end() { for (const fit_job &j : m_fit_jobs) m_fit_layers[j.o->layer].gen = j.o->gen; }

// The stretches of 16 of output row y where a layer after `o` covers it whole
uint64_t model1::fit_hidden(const picture_op &o, int y) const
{
	const auto &r = m_fit_rows[y];
	uint64_t hidden = 0;
	for (const picture_op *over : m_fit_over) if (over->order > o.order) {
		const uint64_t *const whole = over->plan ? over->plan->whole.data() : m_fit_layers[over->layer].whole.data();
		hidden |= whole[r.from] & whole[r.share ? r.from + 1 : r.from];
	}
	return hidden;
}

// Two rows mixed, `share` of the second (b is a with none), over the picture's d: their stretches of 16 in `there`;
// in those of `whole` nothing of what's below shows
static void put_rows(uint32_t *d, const uint32_t *a, const uint32_t *b, int share, uint64_t there, uint64_t whole)
{
	constexpr uint32_t KEY = 0xff000000;
	runs_of(there & whole, [&](int s0, int s1) {
		int x = s0 * 16;
		const int end = s1 * 16;
		if (!share) { memcpy(d + x, a + x, size_t(end - x) * 4); return; }
#ifdef __ARM_NEON
		const uint8x8_t part = vdup_n_u8(uint8_t(share));
		for (; x < end; x += 8) {
			__builtin_prefetch(a + x + 40); __builtin_prefetch(b + x + 40);
			const uint8x16_t p0 = vreinterpretq_u8_u32(vld1q_u32(a + x)), p1 = vreinterpretq_u8_u32(vld1q_u32(a + x + 4));
			const uint8x16_t q0 = vreinterpretq_u8_u32(vld1q_u32(b + x)), q1 = vreinterpretq_u8_u32(vld1q_u32(b + x + 4));
			const uint16x8_t m0 = vmlsl_u8(vmlal_u8(vshll_n_u8(vget_low_u8(p0), 8), vget_low_u8(q0), part), vget_low_u8(p0), part);
			const uint16x8_t m1 = vmlsl_u8(vmlal_u8(vshll_n_u8(vget_high_u8(p0), 8), vget_high_u8(q0), part), vget_high_u8(p0), part);
			const uint16x8_t m2 = vmlsl_u8(vmlal_u8(vshll_n_u8(vget_low_u8(p1), 8), vget_low_u8(q1), part), vget_low_u8(p1), part);
			const uint16x8_t m3 = vmlsl_u8(vmlal_u8(vshll_n_u8(vget_high_u8(p1), 8), vget_high_u8(q1), part), vget_high_u8(p1), part);
			vst1q_u32(d + x, vreinterpretq_u32_u8(vcombine_u8(vrshrn_n_u16(m0, 8), vrshrn_n_u16(m1, 8))));
			vst1q_u32(d + x + 4, vreinterpretq_u32_u8(vcombine_u8(vrshrn_n_u16(m2, 8), vrshrn_n_u16(m3, 8))));
		}
#endif
		for (; x < end; x++) d[x] = mix_pixel(a[x], b[x], uint32_t(share));
	});
	// The others, all in the same way: with KEY what's below stays as it was, and with nothing to show it's the colour
	runs_of(there & ~whole, [&](int s0, int s1) {
		int x = s0 * 16;
		const int end = s1 * 16;
#ifdef __ARM_NEON
		const uint8x8_t part = vdup_n_u8(uint8_t(share));
		const uint32x4_t colour = vdupq_n_u32(0xffffff);
		for (; x < end; x += 4) {
			if (!(x & 7)) { __builtin_prefetch(a + x + 40); __builtin_prefetch(b + x + 40); }
			const uint8x16_t p8 = vreinterpretq_u8_u32(vld1q_u32(a + x)), q8 = vreinterpretq_u8_u32(vld1q_u32(b + x));
			const uint16x8_t lo = vmlsl_u8(vmlal_u8(vshll_n_u8(vget_low_u8(p8), 8), vget_low_u8(q8), part), vget_low_u8(p8), part);
			const uint16x8_t hi = vmlsl_u8(vmlal_u8(vshll_n_u8(vget_high_u8(p8), 8), vget_high_u8(q8), part), vget_high_u8(p8), part);
			const uint32x4_t c = vreinterpretq_u32_u8(vcombine_u8(vrshrn_n_u16(lo, 8), vrshrn_n_u16(hi, 8)));
			const uint8x16_t t = vreinterpretq_u8_u32(vmulq_n_u32(vshrq_n_u32(c, 24), 0x01010101)), d8 = vreinterpretq_u8_u32(vld1q_u32(d + x));
			const uint16x8_t m0 = vmull_u8(vget_low_u8(d8), vget_low_u8(t)), m1 = vmull_u8(vget_high_u8(d8), vget_high_u8(t));
			const uint8x16_t under = vcombine_u8(vrshrn_n_u16(vsraq_n_u16(m0, m0, 8), 8), vrshrn_n_u16(vsraq_n_u16(m1, m1, 8), 8));
			vst1q_u32(d + x, vandq_u32(vreinterpretq_u32_u8(vqaddq_u8(vreinterpretq_u8_u32(c), under)), colour));
		}
#endif
		for (; x < end; x++) {
			const uint32_t c = a[x] == b[x] ? a[x] : mix_pixel(a[x], b[x], uint32_t(share)), t = c >> 24;
			if (c == KEY) continue;
			if (!t) { d[x] = c; continue; }
			uint32_t out = 0;
			for (int s = 0; s < 24; s += 8) {
				const uint32_t m = (d[x] >> s & 255) * t;
				out |= std::min(255u, (c >> s & 255) + ((m + (m >> 8) + 128) >> 8)) << s;
			}
			d[x] = out;
		}
	});
}

// Output row y of a layer over the picture
void model1::fit_put(bitmap_rgb32 &bitmap, const picture_op &o, int y, uint64_t hidden)
{
	const fit_layer &l = m_fit_layers[o.layer];
	const auto [ra, share, near] = m_fit_rows[y];
	const int rb = share ? ra + 1 : ra;
	const uint64_t there = (l.some[ra] | l.some[rb]) & ~hidden;
	if (there) put_rows(&bitmap.pix(y), l.px + size_t(ra) * m_fit_w, l.px + size_t(rb) * m_fit_w, share, there, l.whole[ra] & l.whole[rb]);
}

// ---- The opaque layers behind it all: no image of them, each row made by whoever puts it on ----

bool model1::plan_fits(int layer) const
{
	if (!m_pic_rec || !m_fit_w || m_scale != 1 || extend_backdrops() || repeat_tile_layer(layer)) return false;
	for (const auto &s : m_video->wide_tile_slides) if (s.layer == layer) return false;
	return true;
}

// How many of a piece's pixels are of a colour
static int count_piece(const segas24_tile::row_piece &q, uint32_t colour, const uint32_t *pens)
{
	int n = 0;
	const bool usual = q.tiles->plain && pens[q.tiles->pen & 0x1fff] == colour;
	for (int k = 0; k < q.n;) {
		const int i = q.i + k, tile = i >> 3;
		if (const uint64_t plain = q.tiles->plain >> tile; plain & 1) {           // (as many as there are together)
			const int e = std::min<int>(q.n, (~plain ? tile + __builtin_ctzll(~plain) : 64) * 8 - q.i);
			if (usual) n += e - k;
			k = e;
			continue;
		}
		const int e = std::min<int>(q.n, k + 8 - (i & 7));
		const uint16_t s = q.tiles->solid[tile];
		if (s != 0xffff) n += pens[s & 0x1fff] == colour ? e - k : 0;
		else for (int j = k; j < e; j++) n += pens[q.pens[q.i + j] & 0x1fff] == colour;
		k = e;
	}
	return n;
}

// Layer 4 or 6 as draw_tiles would make it (draw() or draw_wide(), fill_backdrop_sides() and clip_scrolling_sides()), noted
void model1::note_backdrop(int layer)
{
	backdrop_plan &p = m_plans[layer == 6];
	const bool stretch = m_ext && m_wide_frame && stretch_backdrops();
	const int right = m_ext + SCREEN_W, cols = right + m_ext;
	picture_op o;
	o.what = picture_op::LAYER;
	o.layer = layer;
	o.plan = &p;
	o.stretch = stretch;
	if (stretch && (int(m_pic_stretch.size()) != m_fit_w || m_pic_stretch_ext != m_ext || m_stretch_from.empty())) {
		m_pic_stretch.resize(m_fit_w); m_pic_stretch_ext = m_ext;
		m_stretch_from.assign(m_fit_w / 16, {});
		for (int x = 0; x < m_fit_w; x++) {
			m_pic_stretch[x] = int16_t(m_ext + int((x + 0.5f) * SCREEN_W / m_fit_w));
			m_stretch_from[x / 16].add(m_pic_stretch[x], 1);
		}
	}
	const layer_revision revision = current_layer_revision(layer);
	if (p.kept && p.revision == revision && p.stretch == stretch && p.wide == m_wide_frame) {        // the last picture's
		if (!p.empty) m_pic_ops.push_back(o);
		return;
	}
	p.made = false; p.sky = nullptr;
	p.kept = p.empty = true; p.revision = revision; p.stretch = stretch; p.wide = m_wide_frame;
	const uint32_t *const pens = m_pens;
	auto &pieces = p.pieces;
	auto row = [&](int y, int x0, int x1) {
		const size_t start = pieces.size();
		m_tiles.opaque_row(layer, y, x0, x1, [&](segas24_tile::row_piece q) {
			q.x += m_ext;
			if (pieces.size() > start) if (auto &last = pieces.back(); last.x + last.n == q.x && last.pens == q.pens && last.i + last.n == q.i) { last.n += q.n; return; }
			pieces.push_back(q);
		});
	};
	pieces.clear();
	for (int y = 0; y < SCREEN_H; y++) { p.first[y] = int(pieces.size()); row(y, 0, SCREEN_W); }
	p.first[SCREEN_H] = int(pieces.size());
	if (pieces.empty() && (stretch || !m_wide_frame)) {
		bool sides = false;
		for (int y = 0; y < SCREEN_H; y++) sides |= !extend_tile_row(layer, y);
		if (!sides || stretch) return;                         // nothing at all
	}
	p.side[0].fill(KEY); p.side[1].fill(KEY);
	bool round = false;                                      // the map goes on round at the sides
	if (m_ext && m_wide_frame && !stretch) {
		// (backdrop_colour) whether a colour has 99% of the pixels, `width` across
		auto most = [&](const std::vector<segas24_tile::row_piece> &from, int width, uint32_t colour) {
			const int total = width * SCREEN_H;
			int matches = 0, seen = 0;
			for (const auto &q : from) {
				matches += count_piece(q, colour, pens); seen += q.n;
				if (seen - matches > total / 100) return false;
			}
			return matches >= total - total / 100;
		};
		auto at = [&](int y, int x) {
			for (int i = p.first[y]; i < p.first[y + 1]; i++) if (const auto &q = pieces[i]; x >= q.x && x < q.x + q.n) return pens[q.pens[q.i + x - q.x] & 0x1fff];
			return KEY;
		};
		uint32_t sky = at(0, m_ext);
		if (sky == KEY || !most(pieces, SCREEN_W, sky)) {        // (or whichever has most of the first rows)
			int balance = 0;
			for (int y = 0; y < SCREEN_H && y * SCREEN_W <= 2 * (SCREEN_W * SCREEN_H / 100); y++)
				for (int x = m_ext; x < right; x++) {
					const uint32_t c = at(y, x);
					if (!balance) sky = c;
					balance += c == sky ? 1 : -1;
				}
			if (sky != KEY && !most(pieces, SCREEN_W, sky)) sky = KEY;
		}
		if (sky != KEY) {
			std::vector<segas24_tile::row_piece> middle;
			middle.swap(pieces);
			std::vector<segas24_tile::row_piece> all;
			std::array<int, SCREEN_H + 1> first;
			round = true;
			for (int side = 0; side < 2 && round; side++) {
				pieces.clear();
				for (int y = 0; y < SCREEN_H; y++) row(y, side ? SCREEN_W : -m_ext, side ? SCREEN_W + m_ext : 0);
				round = most(pieces, m_ext, sky);
			}
			pieces.clear();
			if (!round) pieces.swap(middle);
			else {
				for (int y = 0; y < SCREEN_H; y++) {
					first[y] = int(pieces.size());
					const bool on = extend_tile_row(layer, y);
					if (on) row(y, -m_ext, 0);
					pieces.insert(pieces.end(), middle.begin() + p.first[y], middle.begin() + p.first[y + 1]);
					if (on) row(y, SCREEN_W, SCREEN_W + m_ext);
				}
				first[SCREEN_H] = int(pieces.size());
				p.first = first;
			}
		}
		if (!round) {
			std::array<uint32_t, SCREEN_H> edge[2];
			for (int y = 0; y < SCREEN_H; y++) { edge[0][y] = at(y, m_ext); edge[1][y] = at(y, right - 1); }
			bool bands = true;
			for (int y = 0, run = 0; y < SCREEN_H && bands; y++, run++) {
				const uint32_t c = edge[0][y];
				bands = c != KEY && edge[1][y] == c;
				if (bands && y && c != edge[0][y - 1]) { bands = run >= 8; run = 0; }
				if (bands && y == SCREEN_H - 1) bands = run + 1 >= 8;
			}
			if (bands) p.side[0] = p.side[1] = edge[0];
			else for (int side = 0; side < 2; side++) {
				const uint32_t c = edge[side][0];
				bool plain = c != KEY, any = false;
				for (int y = 0; y < SCREEN_H; y++) { plain &= edge[side][y] == c; any |= edge[side][y] != KEY; }
				if (any) p.side[side].fill(plain ? c : 0);
			}
		}
	}
	for (int y = 0; y < SCREEN_H; y++) {
		if (!extend_tile_row(layer, y)) p.side[0][y] = p.side[1][y] = 0;
		int middle = 0, sides = 0;
		for (int i = p.first[y]; i < p.first[y + 1]; i++) (pieces[i].x >= m_ext && pieces[i].x < right ? middle : sides) += pieces[i].n;
		if (p.side[0][y] != KEY) sides += m_ext;
		if (p.side[1][y] != KEY) sides += cols - right;
		p.some[y] = middle || (sides && !stretch) ? ~0ull : 0;
		p.whole[y] = middle != SCREEN_W ? 0 : stretch || sides == cols - SCREEN_W ? ~0ull : m_fit_middle;
	}
	p.empty = false;
	if (!pieces.empty()) m_plan_pens.assign(pens, pens + 0x2000);
	m_pic_ops.push_back(o);
}

// The panorama in the backdrop's place
void model1::note_sky()
{
	backdrop_plan &p = m_plans[0];
	const int w = SCREEN_W + 2 * m_ext;
	if (m_sky_layer.width() != w) m_sky_layer.allocate(w, SCREEN_H);     // (for its width: nothing is drawn there)
	p.pieces.clear();
	p.kept = p.made = false;
	p.first.fill(0);
	p.side[0].fill(KEY); p.side[1].fill(KEY);
	p.sky = nullptr;
	m_sky_plan = &p;
	draw_sky(m_sky_layer, 0, 0);
	m_sky_plan = nullptr;
	if (p.pieces.empty()) return;
	p.sky = m_sky_scaled.data(); p.sky_rows = int(m_sky_scaled.size() / 2048); p.sky_gen = m_sky_gen;
	p.first[SCREEN_H] = int(p.pieces.size());
	for (int y = 0; y < SCREEN_H; y++) {
		p.some[y] = p.first[y] < p.first[y + 1] ? ~0ull : 0;
		p.whole[y] = m_sky_opaque ? p.some[y] : 0;
	}
	picture_op o;
	o.what = picture_op::LAYER;
	o.layer = 4;
	o.plan = &p;
	m_pic_ops.push_back(o);
}

// A row of it, enlarged sideways to d; `plain`: the stretches of 16 that are all of `colour`
void model1::make_row(const backdrop_plan &p, int y, bool stretch, uint32_t *d, uint64_t &plain, uint32_t &colour) const
{
	const int w = m_fit_w, right = m_ext + SCREEN_W, cols = right + m_ext;
	const uint32_t *const pens = m_plan_pens.data();
	const auto *q = p.pieces.data() + p.first[y], *const end = p.pieces.data() + p.first[y + 1];
	uint32_t row[1024 + 4];
	colour = KEY;                       // the usual one of its tiles
	for (auto *r = q; r < end && colour == KEY; r++) {
		if (r->tiles) { if (r->tiles->plain) colour = pens[r->tiles->pen & 0x1fff]; }
		else if (!r->rgb) colour = r->colour;
	}
	std::fill_n(row, cols, colour);
	std::fill_n(row + cols, 4, KEY);
	cell_row odd;                       // where there's anything else
	auto fill = [&](int a, int b, uint32_t c) { if (a < b && c != colour) { std::fill(row + a, row + b, c); odd.add(a, b - a); } };
	auto blank = [&](int a, int b) { fill(a, std::min(b, m_ext), p.side[0][y]); fill(std::max(a, m_ext), std::min(b, right), KEY); fill(std::max(a, right), b, p.side[1][y]); };
	int x = 0;
	for (; q < end; q++) {
		blank(x, q->x);
		x = q->x + q->n;
		if (q->rgb) { memcpy(row + q->x, q->rgb, size_t(q->n) * 4); odd.add(q->x, q->n); continue; }
		if (!q->pens) { fill(q->x, x, q->colour); continue; }
		uint32_t *const to = row + q->x;
		for (int k = 0; k < q->n;) {
			const int i = q->i + k, tile = i >> 3;
			if (const uint64_t plain = q->tiles->plain >> tile; plain & 1) {
				const int e = std::min<int>(q->n, (~plain ? tile + __builtin_ctzll(~plain) : 64) * 8 - q->i);
				fill(q->x + k, q->x + e, pens[q->tiles->pen & 0x1fff]);
				k = e;
				continue;
			}
			const int e = std::min<int>(q->n, k + 8 - (i & 7));
			const uint16_t s = q->tiles->solid[tile];
			if (s != 0xffff) fill(q->x + k, q->x + e, pens[s & 0x1fff]);
			else {
				__builtin_prefetch(q->pens + i + 48);
				for (int j = k; j < e; j++) to[j] = pens[q->pens[q->i + j] & 0x1fff];
				odd.add(q->x + k, e - k);
			}
			k = e;
		}
	}
	blank(x, cols);
	const int S = w / 16;
	const cell_row *const from = stretch ? m_stretch_from.data() : m_fit_from.data();
	uint64_t mixed = 0, none = 0;
	if (!odd.none()) for (int s = 0; s < S; s++) mixed |= uint64_t(odd.meets(from[s])) << s;
	plain = ~0ull >> (64 - S) & ~mixed;
	std::fill_n(d, w, colour);
	runs_of(mixed, [&](int s0, int s1) { enlarge<false>(d, row, cols, s0, s1, m_fit_groups.data(), stretch ? m_pic_stretch.data() : nullptr, none, none); });
}

// Output rows y0 to y1 of it over the picture
void model1::put_backdrop(bitmap_rgb32 &bitmap, const picture_op &o, int y0, int y1)
{
	const uint64_t all = ~0ull >> (64 - m_fit_w / 16);
	uint32_t space[2][1024];
	int have[2] = { -1, -1 };            // the last two rows made
	uint64_t plain[2]{};
	uint32_t colour[2]{};
	auto row = [&](int y) {
		if (have[0] == y || have[1] == y) return int(have[1] == y);
		const int k = have[0] < have[1] ? 0 : 1;
		make_row(*o.plan, y, o.stretch, space[k], plain[k], colour[k]);
		have[k] = y;
		return k;
	};
	for (int y = y0; y < y1; y++) {
		const auto [ra, share, near] = m_fit_rows[y];
		const uint64_t there = (o.plan->some[ra] | o.plan->some[share ? ra + 1 : ra]) & all & ~fit_hidden(o, y);
		if (!there) continue;
		const int a = row(ra), b = share ? row(ra + 1) : a;
		const uint64_t same = colour[a] == colour[b] && (!(colour[a] >> 24) || colour[a] == KEY) ? plain[a] & plain[b] : 0;
		uint32_t *const d = &bitmap.pix(y);
		if (colour[a] != KEY) runs_of(there & same, [&](int s0, int s1) { std::fill(d + s0 * 16, d + s1 * 16, colour[a]); });
		put_rows(d, space[a], space[b], share, there & ~same, o.plan->whole[ra] & o.plan->whole[share ? ra + 1 : ra]);
	}
}
