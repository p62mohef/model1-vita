// The 3D's objects prepared by every thread (included by picture_async.inl). The walk of the list apart (walk_3d)
// only notes each object with the view as it stands (defer_object); then the pool's threads each take the next one
// (do_object: push_object without what a picture noted never has), and settle_walk puts what came out in the list's
// order. An object may take its first faces' depth from the one before: those are filled in at the end.
// The points of a face stay on the stack: only what the filler reads of the faces to draw goes to memory.

struct model1::walk_arena
{
	static constexpr size_t BLOCK = 65536, BLOCKS = 256;
	std::vector<std::unique_ptr<uint64_t[]>> blocks;
	size_t block = 0, used = BLOCK;
	std::vector<noted_quad> out;                 // the object's being done
	void clear() { block = 0; used = BLOCK; }
	void *get(size_t bytes)                      // (null: there's too much of it)
	{
		bytes = (bytes + 7) & ~size_t(7);
		if (bytes > BLOCK) return nullptr;
		if (used + bytes > BLOCK) {
			if (block == BLOCKS) return nullptr;
			if (block == blocks.size()) blocks.push_back(std::unique_ptr<uint64_t[]>(new uint64_t[BLOCK / 8]));
			block++; used = 0;
		}
		void *const p = reinterpret_cast<uint8_t *>(blocks[block - 1].get()) + used;
		used += bytes;
		return p;
	}
};

model1::walk_arena &model1::my_arena()
{
	static thread_local unsigned mine = 0;
	static thread_local walk_arena *arena = nullptr;
	if (mine != m_walk_turn) {
		mine = m_walk_turn;
		const int i = m_walk_arenas_used++;
		if (i >= WALK_ARENAS) { fprintf(stderr, "Model 1 renderer: too many threads\n"); std::abort(); }
		if (!m_walk_arenas[i]) m_walk_arenas[i] = std::make_shared<walk_arena>();
		arena = m_walk_arenas[i].get();
		arena->clear();
	}
	return *arena;
}

void model1::begin_walk()
{
	static std::atomic<unsigned> turns{0};
	m_walk_turn = ++turns;
	m_walk_arenas_used = 0;
	m_walk_tasks.clear();
	m_walk_done = m_walk_batch = 0;
	m_walk_batches.clear();
	m_walk_lights_used = 0;
	m_walk_lights_changed = true;
}

// While the walk goes on, a depth handed from object to object is a number: 0 for none yet, or the object's plus one
void model1::defer_object(uint32_t tex_adr, uint32_t poly_adr, uint32_t size, float &old_z, uint32_t owner, const float *data, size_t words,
	int unset_pen, bool foreground, const game::object_effects &effect, bool outside)
{
	const bool pin = hud_edge_pinning_active() &&
		std::find(m_video->right_edge_objects.begin(), m_video->right_edge_objects.end(), poly_adr) != m_video->right_edge_objects.end();
	const float viewx = m_view->viewx;
	if (pin) { m_view->viewx += hud_edge_extent(); m_view->recompute_frustum(); }
	if (m_walk_lights_changed) {
		if (m_walk_lights_used == m_walk_lights.size()) m_walk_lights.push_back(std::make_unique<walk_lights>());
		std::copy_n(m_view->lightparams, 256, m_walk_lights[m_walk_lights_used++]->p);
		m_walk_lights_changed = false;
	}
	walk_task t;
	const view_t &v = *m_view;
	t.texture = tex_adr; t.polygon = poly_adr; t.size = size ? size : 0xffffffff;
	t.data = data; t.words = words;
	t.effect = effect.point || effect.normal || effect.polygon || effect.material || effect.surface || effect.lightmode >= 0 ? &effect : nullptr;
	t.unset_pen = unset_pen; t.foreground = foreground; t.front = foreground; t.outside = outside;
	t.group = m_video->occlusion_group ? m_video->occlusion_group(owner) : 0;
	t.fade = m_object_fade;
	t.lights = m_walk_lights[m_walk_lights_used - 1]->p;
	std::copy_n(v.translation, 12, t.m);
	t.light = v.light; t.shine = v.spec_enable;
	t.xc = v.xc; t.yc = v.yc; t.ext = v.ext; t.scale = v.scale; t.scale_y = v.scale_y;
	t.zoomx = v.zoomx; t.zoomy = v.zoomy; t.viewx = v.viewx; t.viewy = v.viewy;
	t.a_bottom = v.a_bottom; t.a_top = v.a_top; t.a_left = v.a_left; t.a_right = v.a_right;
	t.vxx = v.vxx; t.vyy = v.vyy; t.vzz = v.vzz; t.ayyc = v.ayyc; t.ayys = v.ayys;
	t.from = int(old_z);
	t.before = m_quadpt;
	m_walk_tasks.push_back(t);
	old_z = float(m_walk_tasks.size());
	if (pin) { m_view->viewx = viewx; m_view->recompute_frustum(); }
}

// Those noted so far, done: before the list changes what they read, too
void model1::do_objects()
{
	const size_t first = m_walk_done;
	m_walk_done = m_walk_tasks.size();
	if (m_walk_done == first) return;
	parallel_jobs(int(m_walk_done - first), [&](int i) {
		const uint64_t t0 = phases.now ? phases.now() : 0;
		do_object(m_walk_tasks[first + i]);
		if (phases.now) m_part_us[PART_OBJECTS] += phases.now() - t0;
	});
}

float model1::settled_z(float link)
{
	do_objects();
	for (int i = int(link); i > 0;) { const walk_task &t = m_walk_tasks[i - 1]; if (t.z_set) return t.z; i = t.from; }
	return 0;
}

// (after push_object's own way of doing one: the depth it ends with)
float model1::linked_z(float z)
{
	walk_task t;
	t.z_set = true; t.z = z; t.before = m_quadpt;
	do_objects();
	m_walk_tasks.push_back(t);
	m_walk_done = m_walk_tasks.size();
	return float(m_walk_tasks.size());
}

struct model1::walk_worker
{
	struct vertex { float x, y, z; spoint_t s; float fx, fy; bool projected; solid_point *kept; };
	walk_task &t;
	walk_arena &a;
	const bool solid;                             // (the quads and their points kept, for order_object_parts)
	int bx1 = INT_MAX, bx2 = INT_MIN, by1 = INT_MAX, by2 = INT_MIN;
	bool far_out = false;
	float z = 0;                                  // the face's being pushed
	int col = 0;
	bool before = false;                          // (with the depth of the object before)

	void place(vertex &v) const
	{
		const float x = v.x, y = v.y, z = v.z;
		const float xx = t.m[0] * x + t.m[3] * y + t.m[6] * z + t.m[9] + t.vxx;
		v.y = t.m[1] * x + t.m[4] * y + t.m[7] * z + t.m[10] + t.vyy;
		const float zz = t.m[2] * x + t.m[5] * y + t.m[8] * z + t.m[11] + t.vzz;
		v.x = t.ayyc * xx - t.ayys * zz;
		v.z = t.ayys * xx + t.ayyc * zz;
		v.projected = false; v.kept = nullptr;
	}
	glm::vec3 turned(const glm::vec3 &q) const
	{
		return glm::vec3(glm::dot(q, glm::vec3(t.m[0], t.m[3], t.m[6])), glm::dot(q, glm::vec3(t.m[1], t.m[4], t.m[7])), glm::dot(q, glm::vec3(t.m[2], t.m[5], t.m[8])));
	}
	void project(vertex &v) const
	{
		const float xx = v.x / v.z, yy = v.y / v.z;
		v.fx = (t.xc + (xx * t.zoomx + t.viewx) + t.ext) * t.scale;
		v.fy = (t.yc - (yy * t.zoomy + t.viewy)) * t.scale_y;
		v.s.x = int32_t(v.fx); v.s.y = int32_t(v.fy);
		v.projected = true;
	}
	void project_ahead(vertex &v) const           // (a corner of the model's: one behind the eye has no place)
	{
		if (v.projected) return;
		if (v.z > 0) { project(v); return; }
		v.s.x = v.s.y = 0; v.fx = v.fy = 0; v.projected = true;
	}
	template <int L> bool beyond(const vertex &p) const
	{
		if constexpr (L == 0) return p.y > (p.z * t.a_bottom);
		else if constexpr (L == 1) return p.y < (p.z * t.a_top);
		else if constexpr (L == 2) return p.x < (p.z * t.a_left);
		else return p.x > (p.z * t.a_right);
	}
	template <int L> unsigned out_of(vertex *const *p) const { return unsigned(beyond<L>(*p[0])) | unsigned(beyond<L>(*p[1])) << 1 | unsigned(beyond<L>(*p[2])) << 2 | unsigned(beyond<L>(*p[3])) << 3; }
	unsigned classify(int &level, vertex *const *p) const
	{
		unsigned out = 0;
		switch (level) {
		case 0: if ((out = out_of<0>(p))) return out; level = 1; [[fallthrough]];
		case 1: if ((out = out_of<1>(p))) return out; level = 2; [[fallthrough]];
		case 2: if ((out = out_of<2>(p))) return out; level = 3; [[fallthrough]];
		case 3: if ((out = out_of<3>(p))) return out; level = 4;
		}
		return 0;
	}
	void clip(int level, vertex &n, const vertex &p1, const vertex &p2) const     // (in double, as fclip_clip_*)
	{
		double u;
		if (level < 2) {
			const float s = level == 0 ? t.a_bottom : t.a_top;
			u = (double(p2.z) * s - p2.y) / ((double(p2.z) - p1.z) * s - (double(p2.y) - p1.y));
		} else {
			const float s = level == 2 ? t.a_left : t.a_right;
			u = (double(p2.z) * s - p2.x) / ((double(p2.z) - p1.z) * s - (double(p2.x) - p1.x));
		}
		n.x = p1.x * u + p2.x * (1 - u);
		n.y = p1.y * u + p2.y * (1 - u);
		n.z = p1.z * u + p2.z * (1 - u);
		n.kept = nullptr;
		project(n);
	}
	solid_point *keep(vertex &v)
	{
		if (!v.kept) {
			solid_point *const p = static_cast<solid_point *>(a.get(sizeof(solid_point)));
			if (!p) return nullptr;
			*p = { v.x, v.y, v.z, v.fx, v.fy };
			v.kept = p;
		}
		return v.kept;
	}
	void emit(vertex *const *p)
	{
		walk_face *const f = static_cast<walk_face *>(a.get(sizeof(walk_face)));
		if (!f) return;
		int x1 = INT_MAX, x2 = INT_MIN, y1 = INT_MAX, y2 = INT_MIN;
		for (int i = 0; i < 4; i++) {
			const spoint_t s = p[i]->s;
			f->s[i] = s;
			x1 = std::min(x1, int(s.x)); x2 = std::max(x2, int(s.x));
			y1 = std::min(y1, int(s.y)); y2 = std::max(y2, int(s.y));
		}
		f->col = col;
		f->quad = nullptr;
		if (solid) {
			solid_quad *const q = static_cast<solid_quad *>(a.get(sizeof(solid_quad)));
			solid_point *k[4];
			for (int i = 0; i < 4; i++) k[i] = keep(*p[i]);
			if (!q || !k[0] || !k[1] || !k[2] || !k[3]) return;
			*q = { { k[0], k[1], k[2], k[3] }, col, t.obj, 0, t.group, t.front };
			f->quad = q;
		}
		bx1 = std::min(bx1, x1); bx2 = std::max(bx2, x2); by1 = std::min(by1, y1); by2 = std::max(by2, y2);
		far_out |= x1 < -30000 || x2 > 30000 || y1 < -30000 || y2 > 30000;
		a.out.push_back({ f, z, int16_t(std::clamp(y1, -30000, 30000)), int16_t(std::clamp(y2, -30000, 30000)), t.front, before });
	}
	void push(int level, vertex *const *q, unsigned out)          // (fclip_push_quad)
	{
		if (!out) out = classify(level, q);
		if (level == 4) { emit(q); return; }
		if (out == 15) return;
		int i;
		for (i = 0; i < 4; i++) if ((out & (1u << i)) && !(out & (1u << ((i - 1) & 3)))) break;
		vertex *pt[4];
		bool is_out[4];
		for (int j = 0; j < 4; j++) { pt[j] = q[(i + j) & 3]; is_out[j] = (out >> ((i + j) & 3)) & 1; }
		vertex n1, n2;
		const auto next = [&](vertex *p1, vertex *p2, vertex *p3, vertex *p4) { vertex *const c[4] = { p1, p2, p3, p4 }; push(level + 1, c, 0); };
		if (is_out[1]) {
			clip(level, n1, *pt[is_out[2] ? 2 : 1], *pt[is_out[2] ? 3 : 2]);
			clip(level, n2, *pt[3], *pt[0]);
			if (is_out[2]) next(&n1, pt[3], &n2, &n2); else next(&n1, pt[2], pt[3], &n2);
		} else if (is_out[2]) {
			clip(level, n1, *pt[0], *pt[1]);
			clip(level, n2, *pt[1], *pt[2]);
			next(&n1, pt[1], &n2, &n2);
			vertex n3, n4;
			clip(level, n3, *pt[2], *pt[3]);
			clip(level, n4, *pt[3], *pt[0]);
			next(&n3, pt[3], &n4, &n4);
		} else {
			clip(level, n1, *pt[0], *pt[1]);
			clip(level, n2, *pt[3], *pt[0]);
			next(&n1, pt[1], pt[2], pt[3]);
			next(pt[3], &n2, &n1, &n1);
		}
	}
};

void model1::do_object(walk_task &t)
{
	walk_arena &arena = my_arena();
	arena.out.clear();
	walk_worker w{ t, arena, m_video->occlusion_group != nullptr };
	using vertex = walk_worker::vertex;
	const game::object_effects *const e = t.effect;
	const uint16_t *const pens3 = m_walk_pens.data(), *const xlat = m_walk_xlat.data();
	const uint16_t *const materials = &m_tgp_ram[0];
	const float *const data = t.data;
	const size_t words = t.words;
	uint32_t at = t.polygon, texture = t.texture;
	float old_z = 0;
	int from_before = 0;                          // the last face with the depth of the object before, plus 1
	auto invalid = [&](const char *reason) {
		fprintf(stderr, "Model 1 renderer: %s (frame %llu, object texture %08x polygon %08x size %08x, cursor texture %08x polygon %08x)\n",
			reason, (unsigned long long)m_picture_frame, t.texture, t.polygon, t.size, texture, at);
	};
	vertex four[4];
	vertex *old_p0 = &four[0], *old_p1 = &four[1];
	const auto read = [&](vertex &v, uint32_t from) {
		v.x = data[from]; v.y = data[from + 1]; v.z = data[from + 2];
		if (e && e->point) e->point(v.x, v.y, v.z);
		w.place(v);
	};
	read(*old_p0, at); read(*old_p1, at + 3);
	at += 6;
	for (uint32_t i = 0; i < t.size; i++) {
		if (at >= words) { invalid("unterminated object"); break; }
		uint32_t flags;
		memcpy(&flags, data + at, 4);
		const int type = flags & 3;
		if (!type) break;
		if (words - at < 10) { invalid("truncated object polygon"); break; }
		if (flags & 0x00001000) texture++;
		if (texture >= 0x100000) { invalid("object texture address out of range"); break; }
		int lightmode = ((flags >> 17) & 15) | ((flags & 0x00400000) ? 0x80 : 0);
		if (e && e->lightmode >= 0) lightmode = e->lightmode;
		vertex *p0 = nullptr, *p1 = nullptr;      // the two of the four that aren't in use
		for (vertex &v : four) if (&v != old_p0 && &v != old_p1) (p0 ? p1 : p0) = &v;
		const int link = (flags >> 8) & 3;
		read(*p0, at + 4);
		if (type == 2) *p1 = *p0; else read(*p1, at + 7);
		do {
			if (!link) break;
			if (!(flags & 0x00004000)) {          // (view_determinant)
				const vertex &a = *old_p1, &b = *old_p0, &c = *p0;
				const double x1 = double(b.x) - a.x, y1 = double(b.y) - a.y, z1 = double(b.z) - a.z;
				const double x2 = double(c.x) - a.x, y2 = double(c.y) - a.y, z2 = double(c.z) - a.z;
				if (float(a.x * (y1 * z2 - y2 * z1) + a.y * (z1 * x2 - z2 * x1) + a.z * (x1 * y2 - x2 * y1)) > 0) break;
			}
			bool before = false;
			float z = 0;
			switch ((flags >> 10) & 3) {
			case 0: z = old_z; before = !t.z_set; break;
			case 1: z = old_z = min4f(old_p1->z, old_p0->z, p0->z, p1->z); t.z_set = true; break;
			case 2: z = old_z = max4f(old_p1->z, old_p0->z, p0->z, p1->z); t.z_set = true; break;
			}
			if (t.outside) break;
			glm::vec3 vn(data[at + 1], data[at + 2], data[at + 3]);
			if (e && e->normal) e->normal(vn.x, vn.y, vn.z);
			game::surface_effects surface{0};
			const auto surface_of = [&](uint16_t material) {
				game::surface_effects result{ e->material ? e->material(material) : material };
				if (e->surface && !t.foreground) e->surface(int(i), flags, {vn.x, vn.y, vn.z}, false, result);
				return result;
			};
			const uint16_t raw = texture >= 0x40000 ? materials[texture - 0x40000] : 0;
			uint16_t material = raw;
			if (e) {
				surface = surface_of(raw);
				material = surface.material;
				if (surface.depth_bias != 0) z -= std::copysign(glm::length(w.turned(glm::normalize(vn) * surface.depth_bias)), surface.depth_bias);
				if (surface.hidden) break;
				if (e->polygon && e->polygon(int(i)) < 0) break;
			}
			if (texture < 0x40000) { invalid("object texture address out of range"); goto end; }
			if (t.unset_pen && raw == 0xffff) material = e ? surface_of(uint16_t(0xfc00 | t.unset_pen)).material : uint16_t(0xfc00 | t.unset_pen);
			vertex *const p[4] = { old_p1, old_p0, p0, p1 };
			int level = 0;
			const unsigned out = w.classify(level, p);
			if (out == 15) break;
			int lum = 255;
			if (!(material & 0x400)) {
				const glm::vec3 n = glm::normalize(w.turned(vn));
				const lightparam_t &lp = t.lights[lightmode];
				const float dif = glm::dot(n, t.light);
				float spec = 0;                       // (compute_specular)
				if (t.shine && !(dif <= 0.0f) && lp.p != 0 && !(lp.s <= 0.0f)) {
					float s = (2.0f * dif * n.z) - t.light.z;
					if (!(s <= 0.0f)) {
						if (lp.p >= 2) s *= s;
						if (lp.p >= 4) s *= s;
						if (lp.p >= 7) s *= s;
						spec = std::min(s * lp.s, 1.0f);
					}
				}
				const float ln = lp.a + lp.d * std::max(0.0f, dif) + spec;
				lum = int(255.0f * std::min(1.0f, ln));
			}
			const int color = pens3[material & 0x3ff];
			int r = color & 0x1f, g = (color >> 5) & 0x1f, b = (color >> 10) & 0x1f;
			if (((material >> 10) & 3) == 1 && m_walk_odd) { const int was = b; b = r; r = g; g = was; }
			lum = std::clamp(lum >> 2, 0, 0x3f);
			uint32_t c = uint32_t(pal5bit((xlat[(r << 8) | lum] >> 3) & 0x1f) << 16) | (pal5bit((xlat[(g << 8) | lum | 0x2000] >> 3) & 0x1f) << 8) |
				pal5bit((xlat[(b << 8) | lum | 0x4000] >> 3) & 0x1f);
			if (t.fade < 1) {
				uint32_t faded = c & ~0xffffffu;
				for (int sh = 0; sh <= 16; sh += 8) faded |= uint32_t(std::lround(float((c >> sh) & 0xff) * t.fade)) << sh;
				c = faded;
			}
			if (flags & 0x00002000) c |= MOIRE;
			for (vertex *v : p) w.project_ahead(*v);
			w.z = z; w.col = int(c); w.before = before;
			w.push(level, p, out);
			if (before) from_before = int(arena.out.size());
		} while (false);
		at += 10;
		switch (link) {
		case 0: case 2: old_p0 = p0; old_p1 = p1; break;
		case 1: old_p1 = p0; break;
		case 3: old_p0 = p1; break;
		}
	}
end:
	t.z = old_z;
	t.before_count = from_before;
	t.count = int(arena.out.size());
	t.bx1 = w.bx1; t.bx2 = w.bx2; t.by1 = w.by1; t.by2 = w.by2; t.far_out = w.far_out;
	t.out = nullptr;
	if (t.count) {
		t.out = static_cast<noted_quad *>(arena.get(t.count * sizeof(noted_quad)));
		if (t.out) std::copy_n(arena.out.data(), t.count, t.out); else t.count = t.before_count = 0;
	}
}

// A batch noted by the walk: its objects are done, and what they make put in its op, later
void model1::note_batch(const view_t *view, int)
{
	picture_op o;
	o.what = picture_op::BATCH;
	o.x1 = view->x1; o.x2 = view->x2; o.y1 = view->y1; o.y2 = view->y2;
	o.first = m_walk_batches.size();
	o.sort = m_note_sort;
	m_pic_ops.push_back(o);
	m_walk_batches.push_back({ m_walk_batch, m_walk_tasks.size(), m_quadbase, m_quadpt });
	m_walk_batch = m_walk_tasks.size();
}

void model1::settle_walk()
{
	do_objects();
	size_t all = 0;
	for (const walk_batch &b : m_walk_batches) all += b.quad_end - b.quad;
	for (walk_task &t : m_walk_tasks) {
		all += t.count;
		if (!t.z_set) t.z = t.from ? m_walk_tasks[t.from - 1].z : 0;       // (it went by unset: the one before's)
		const float z = t.from ? m_walk_tasks[t.from - 1].z : 0;
		for (int i = 0; i < t.before_count; i++) {                          // (its own is what's added to it)
			if (!t.out[i].before) continue;
			t.out[i].z += z;
		}
	}
	if (m_pic_quads.size() < all) m_pic_quads.resize(all);        // (never less: what's added is cleared)
	noted_quad *to = m_pic_quads.data();
	walk_arena &arena = my_arena();
	for (picture_op &o : m_pic_ops) {
		if (o.what != picture_op::BATCH) continue;
		const walk_batch &b = m_walk_batches[o.first];
		noted_quad *const first = to;
		int bx1 = INT_MAX, bx2 = INT_MIN, by1 = INT_MAX, by2 = INT_MIN;
		bool far_out = false;
		quad_t *q = b.quad;
		const auto quads_to = [&](quad_t *end) {      // those push_direct made, in their place among the objects'
			for (; q < end; q++) {
				walk_face *const f = static_cast<walk_face *>(arena.get(sizeof(walk_face)));
				if (!f) { q = end; return; }
				int x1 = INT_MAX, x2 = INT_MIN, y1 = INT_MAX, y2 = INT_MIN;
				for (int i = 0; i < 4; i++) {
					const spoint_t s = f->s[i] = q->p[i]->s;
					x1 = std::min(x1, int(s.x)); x2 = std::max(x2, int(s.x));
					y1 = std::min(y1, int(s.y)); y2 = std::max(y2, int(s.y));
				}
				f->col = q->col; f->quad = nullptr;
				if (m_video->occlusion_group) {
					solid_point *const p = static_cast<solid_point *>(arena.get(4 * sizeof(solid_point)));
					f->quad = static_cast<solid_quad *>(arena.get(sizeof(solid_quad)));
					if (!p || !f->quad) { q = end; return; }
					for (int i = 0; i < 4; i++) p[i] = { q->p[i]->x, q->p[i]->y, q->p[i]->z, q->p[i]->fx, q->p[i]->fy };
					*f->quad = { { p, p + 1, p + 2, p + 3 }, q->col, q->obj, 0, q->occlusion_group, q->foreground };
				}
				*to++ = { f, q->z, int16_t(std::clamp(y1, -30000, 30000)), int16_t(std::clamp(y2, -30000, 30000)), q->foreground, false };
				bx1 = std::min(bx1, x1); bx2 = std::max(bx2, x2); by1 = std::min(by1, y1); by2 = std::max(by2, y2);
				far_out |= x1 < -30000 || x2 > 30000 || y1 < -30000 || y2 > 30000;   // (its sides may wrap round: anywhere)
			}
		};
		for (size_t i = b.task; i < b.task_end; i++) {
			const walk_task &t = m_walk_tasks[i];
			quads_to(t.before);
			if (!t.count) continue;
			to = std::copy_n(t.out, t.count, to);
			bx1 = std::min(bx1, t.bx1); bx2 = std::max(bx2, t.bx2); by1 = std::min(by1, t.by1); by2 = std::max(by2, t.by2);
			far_out |= t.far_out;
		}
		quads_to(b.quad_end);
		o.first = size_t(first - m_pic_quads.data());
		o.count = int(to - first);
		if (!o.count) { o.bx1 = o.by1 = INT_MAX; o.bx2 = o.by2 = INT_MIN; }
		else if (!far_out) {
			o.bx1 = std::max(o.x1, bx1 - 2); o.bx2 = std::min(o.x2, bx2 + 2);
			o.by1 = std::max(o.y1, by1 - 2); o.by2 = std::min(o.y2, by2 + 2);
		} else { o.bx1 = o.x1; o.bx2 = o.x2; o.by1 = o.y1; o.by2 = o.y2; }
	}
	m_frame_quads = int(to - m_pic_quads.data());
}

// sort_quads for a batch noted
void model1::sort_noted(noted_quad *q, int count) const
{
	static thread_local std::vector<noted_quad> was;
	static thread_local std::vector<sort_item> tmp[2];
	was.assign(q, q + count);
	tmp[0].resize(count);
	sort_item *from = tmp[0].data();
	bool finite = true;
	for (int i = 0; i < count; i++) finite = finite && std::isfinite(was[i].z);
	if (count < 256 || !finite) {
		for (int i = 0; i < count; i++) from[i] = { 0, uint32_t(i) };
		std::sort(from, from + count, [&](const sort_item &ia, const sort_item &ib) {        // (quad_t::compare)
			const noted_quad &a = was[ia.index], &b = was[ib.index];
			if (a.front != b.front) return !a.front;
			if (a.z < b.z) return false;
			if (a.z > b.z) return true;
			return ia.index < ib.index;
		});
	} else {
		tmp[1].resize(count);
		sort_item *to = tmp[1].data();
		std::array<std::array<uint32_t, 512>, 4> counts{};
		for (int i = 0; i < count; i++) {
			const uint32_t bits = was[i].z == 0 ? 0 : std::bit_cast<uint32_t>(was[i].z), fg = was[i].front ? 1u : 0u;
			const uint32_t k = bits & 0x80000000u ? bits : bits ^ 0x7fffffffu;
			from[i] = { k, uint32_t(i) | (fg << 31) };
			counts[0][k & 255]++;
			counts[1][(k >> 8) & 255]++;
			counts[2][(k >> 16) & 255]++;
			counts[3][(k >> 24) | (fg << 8)]++;
		}
		for (int pass = 0; pass < 4; pass++) {
			auto &offsets = counts[pass];
			const int shift = pass * 8;
			const auto bucket = [&](const sort_item &s) { return ((s.key >> shift) & 255) | (pass == 3 ? (s.index >> 31) << 8 : 0); };
			if (offsets[bucket(from[0])] == uint32_t(count)) continue;
			uint32_t next = 0;
			for (auto &offset : offsets) { const uint32_t size = offset; offset = next; next += size; }
			for (int i = 0; i < count; i++) to[offsets[bucket(from[i])]++] = from[i];
			std::swap(from, to);
		}
	}
	if (!m_video->occlusion_group) { for (int i = 0; i < count; i++) q[i] = was[from[i].index & 0x7fffffffu]; return; }
	static thread_local std::vector<solid_quad *> ind;
	ind.resize(count);
	for (int i = 0; i < count; i++) {
		const uint32_t k = from[i].index & 0x7fffffffu;
		ind[i] = was[k].f->quad;
		ind[i]->place = k;
	}
	order_object_parts(count, ind.data());
	for (int i = 0; i < count; i++) q[i] = was[ind[i]->place];
}
