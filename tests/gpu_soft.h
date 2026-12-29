// A graphics chip in code (vita/gpu_out.h), to compare what it draws with the processor's own drawing: a pixel is a
// polygon's when its centre is in it, the images' rows are mixed and the blending is the console's
#pragma once
#include "../src/machine/gpu_out.h"
#include <algorithm>
#include <cmath>
#include <vector>
struct gpu_soft final : model1_gpu_out
{
	std::vector<uint32_t> px;
	std::vector<uint8_t> a;
	std::vector<corner> c;
	std::vector<uint8_t> img[ALPHAS];
	std::vector<uint32_t> lay[10], map[5];
	std::vector<texel> t;
	const float *v = nullptr;
	gpu_soft() : px(W * H), a(W * H), c(QUADS * 4), t(STRIPS * 4)
	{
		texels = t.data();
		for (int i = 0; i < 5; i++) { map[i].assign(i < 4 ? MAP_W * MAP_H : SKY_W * SKY_H, 0xff000000); maps[i] = map[i].data(); }
		corners = c.data();
		for (int i = 0; i < ALPHAS; i++) { img[i].assign(W * H, 0); alphas[i] = img[i].data(); }
		for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) img[CHECKER][y * W + x] = (x ^ y) & 1 ? 0 : 255;
		for (int i = 0; i < 10; i++) { lay[i].assign(W * LAYER_H, 0xff000000); layers[i] = lay[i].data(); }
	}
	void wait() override {}
	void begin(const float *rows) override { v = rows; std::fill(px.begin(), px.end(), 0xff00ff); std::fill(a.begin(), a.end(), 0x55); }
	void triangle(corner p, corner q, corner r, bool by_alpha)
	{
		auto side = [](const corner &s, const corner &e, double x, double y) { return (double(e.x) - s.x) * (y - s.y) - (double(e.y) - s.y) * (x - s.x); };
		const double area = side(p, q, r.x, r.y);
		if (area == 0) return;
		if (area < 0) std::swap(q, r);
		auto in = [&](const corner &s, const corner &e, double x, double y) {
			const double d = side(s, e, x, y);
			return d > 0 || (d == 0 && ((s.y == e.y && e.x > s.x) || e.y < s.y));       // (top and left edges in)
		};
		const int x1 = std::max(0, int(std::floor(std::min({ p.x, q.x, r.x })))), x2 = std::min(W - 1, int(std::ceil(std::max({ p.x, q.x, r.x }))));
		const int y1 = std::max(0, int(std::floor(std::min({ p.y, q.y, r.y })))), y2 = std::min(H - 1, int(std::ceil(std::max({ p.y, q.y, r.y }))));
		const uint32_t col = (p.colour & 255) << 16 | (p.colour & 0xff00) | (p.colour >> 16 & 255);
		for (int y = y1; y <= y2; y++) for (int x = x1; x <= x2; x++) {
			if (!in(p, q, x + 0.5, y + 0.5) || !in(q, r, x + 0.5, y + 0.5) || !in(r, p, x + 0.5, y + 0.5)) continue;
			uint32_t &d = px[y * W + x];
			const int t = by_alpha ? a[y * W + x] : 255;
			uint32_t o = 0;
			for (int s = 0; s < 24; s += 8) o |= uint32_t(((col >> s & 255) * t + (d >> s & 255) * (255 - t) + 127) / 255) << s;
			d = o;
		}
	}
	void quads(int first, int count, bool by_alpha) override
	{
		for (int i = first; i < first + count; i++) { const corner *k = corners + i * 4; triangle(k[0], k[1], k[2], by_alpha); triangle(k[0], k[2], k[3], by_alpha); }
	}
	void alpha(int which, int x1, int y1, int x2, int y2) override
	{
		for (int y = y1; y <= y2; y++) std::copy_n(alphas[which] + y * W + x1, x2 - x1 + 1, &a[y * W + x1]);
	}
	void layer(int which, const uint64_t *there) override
	{
		for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
			if (!(there[y] >> (x / 16) & 1)) continue;
			const double at = v[y] - 0.5;
			const int r = int(at);
			const double part = at - r;
			const uint32_t p = layers[which][r * W + x], q = layers[which][std::min(r + 1, LAYER_H - 1) * W + x];
			double t[4];
			for (int s = 0; s < 4; s++) t[s] = (p >> (s * 8) & 255) * (1 - part) + (q >> (s * 8) & 255) * part;
			uint32_t &d = px[y * W + x], o = 0;
			for (int s = 0; s < 3; s++) o |= uint32_t(std::min(255.0, t[s] + (d >> (s * 8) & 255) * t[3] / 255 + 0.5)) << (s * 8);
			d = o;
		}
	}
	void strips(int which, int first, int count) override
	{
		const int w = which < 4 ? MAP_W : SKY_W, h = which < 4 ? MAP_H : SKY_H;
		for (int i = first; i < first + count; i++) {
			const texel &a = texels[i * 4], &b = texels[i * 4 + 2];
			for (int y = std::max(0, int(std::ceil(a.y - 0.5))); y < std::min<double>(H, b.y - 0.5 + 1e-9) && y + 0.5 < b.y; y++)
				for (int x = std::max(0, int(std::ceil(a.x - 0.5))); x < W && x + 0.5 < b.x; x++) {
					const double u = (a.u + (b.u - a.u) * (x + 0.5 - a.x) / (b.x - a.x)) * w - 0.5, v = (a.v + (b.v - a.v) * (y + 0.5 - a.y) / (b.y - a.y)) * h - 0.5;
					const int c = int(std::floor(u)), r = int(std::floor(v));
					const double fu = std::floor((u - c) * 64) / 64, fv = std::floor((v - r) * 64) / 64;      // (as the console's: gxm.h)
					const auto at = [&](int yy, int xx) { return maps[which][std::clamp(yy, 0, h - 1) * w + std::clamp(xx, 0, w - 1)]; };
					const uint32_t p[4] = { at(r, c), at(r, c + 1), at(r + 1, c), at(r + 1, c + 1) };
					double q[4];
					for (int s = 0; s < 4; s++) q[s] = ((p[0] >> (s * 8) & 255) * (1 - fu) + (p[1] >> (s * 8) & 255) * fu) * (1 - fv) + ((p[2] >> (s * 8) & 255) * (1 - fu) + (p[3] >> (s * 8) & 255) * fu) * fv;
					uint32_t &d = px[y * W + x], o = 0;
					for (int s = 0; s < 3; s++) o |= uint32_t(std::min(255.0, q[s] + (d >> (s * 8) & 255) * q[3] / 255 + 0.5)) << (s * 8);
					d = o;
				}
		}
	}
	void end() override {}
};
