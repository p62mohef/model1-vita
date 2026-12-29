// The menu and the loading screen: drawn in memory with the images of ui/ (ui/arte.py), then to the screen
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <zlib.h>

namespace ui
{
constexpr int W = 960, H = 544;
constexpr uint32_t rgb(int r, int g, int b) { return 0xff000000u | uint32_t(b) << 16 | uint32_t(g) << 8 | uint32_t(r); }
constexpr uint32_t PANEL = rgb(14, 24, 56), YELLOW = rgb(255, 210, 63), TEXT = rgb(223, 231, 251), SOFT = rgb(143, 163, 214), MISSING = rgb(86, 101, 146), NIGHT = rgb(4, 8, 24), RED = rgb(255, 120, 110);

struct image { int w = 0, h = 0, n = 0; std::vector<uint8_t> px; };
struct font { struct glyph { int16_t code, x, y, w, h, dx, dy, step; }; std::vector<glyph> glyphs; image sheet; };
inline std::vector<uint32_t> canvas;

inline std::vector<uint8_t> file(const std::string &name)
{
	std::vector<uint8_t> v;
	if (FILE *f = fopen(("app0:ui/" + name).c_str(), "rb")) {
		uint8_t part[4096];
		for (size_t n; (n = fread(part, 1, sizeof part, f)) > 0;) v.insert(v.end(), part, part + n);
		fclose(f);
	}
	return v;
}
inline image load(const std::string &name)          // (an empty one if it isn't there: nothing's drawn)
{
	image i;
	const auto v = file(name + ".z");
	if (v.size() < 6) return i;
	i.w = v[0] | v[1] << 8; i.h = v[2] | v[3] << 8; i.n = v[4];
	i.px.resize(size_t(i.w) * i.h * i.n);
	uLongf size = i.px.size();
	if (uncompress(i.px.data(), &size, v.data() + 5, v.size() - 5) != Z_OK || size != i.px.size()) i = {};
	return i;
}
inline font load_font(const std::string &name)
{
	font f;
	const auto v = file(name + ".f");
	if (v.size() < 2) return f;
	const size_t n = v[0] | v[1] << 8;
	if (v.size() < 2 + n * sizeof(font::glyph)) return f;
	f.glyphs.resize(n);
	memcpy(f.glyphs.data(), v.data() + 2, n * sizeof(font::glyph));
	f.sheet = load(name);
	return f;
}
inline void blend(uint32_t &d, uint32_t c, uint32_t a)
{
	uint32_t out = 0xff000000;
	for (int s = 0; s < 24; s += 8) out |= (((c >> s & 255) * a + (d >> s & 255) * (255 - a) + 127) / 255) << s;
	d = out;
}
inline void fill(int x, int y, int w, int h, uint32_t c)
{
	for (int j = std::max(0, y); j < std::min(H, y + h); j++) for (int i = std::max(0, x); i < std::min(W, x + w); i++) canvas[size_t(j) * W + i] = c;
}
inline void put(const image &im, int x, int y)
{
	if (im.n != 4) return;
	for (int j = std::max(0, -y); j < std::min(im.h, H - y); j++) for (int i = std::max(0, -x); i < std::min(im.w, W - x); i++) {
		uint32_t c;
		memcpy(&c, &im.px[(size_t(j) * im.w + i) * 4], 4);
		blend(canvas[size_t(y + j) * W + x + i], c, c >> 24);
	}
}
// (UTF-8, of two bytes at the most.) Where it ends; nothing drawn with `draw` off
inline int write(const font &f, int x, int y, const std::string &s, uint32_t colour, bool draw = true)
{
	if (f.sheet.n != 1) return x;
	for (size_t k = 0; k < s.size(); k++) {
		int code = uint8_t(s[k]);
		if (code >= 0xc0 && k + 1 < s.size()) code = (code & 31) << 6 | (uint8_t(s[++k]) & 63);
		const font::glyph *g = nullptr;
		for (const auto &q : f.glyphs) if (q.code == code) { g = &q; break; }
		if (!g) continue;
		if (draw) for (int j = 0; j < g->h; j++) for (int i = 0; i < g->w; i++) {
			const int X = x + g->dx + i, Y = y + g->dy + j;
			if (X >= 0 && X < W && Y >= 0 && Y < H) blend(canvas[size_t(Y) * W + X], colour, f.sheet.px[size_t(g->y + j) * f.sheet.w + g->x + i]);
		}
		x += g->step;
	}
	return x;
}
inline int width(const font &f, const std::string &s) { return write(f, 0, 0, s, 0, false); }

struct art
{
	font big = load_font("letra34"), small = load_font("letra24");
	image back = load("fondo"), title = load("titulo"), cover = load("portada"), cross = load("cruz"), square = load("cuadrado");
	void start(const image &behind)
	{
		canvas.assign(size_t(W) * H, NIGHT);
		if (behind.w == W && behind.h == H && behind.n == 4) memcpy(canvas.data(), behind.px.data(), canvas.size() * 4);
	}
	void loading(const std::string &what)
	{
		start(cover);
		write(small, (W - width(small, what)) / 2, 476, what, SOFT);
	}
};
struct entry { std::string name, about, zip; bool there; image photo; };
inline void menu(art &a, const std::vector<entry> &games, int at, const std::string &error)
{
	a.start(a.back);
	put(a.title, 30, 20);
	int count = 0;
	for (const auto &g : games) count += g.there;
	const std::string n = std::to_string(count) + (count == 1 ? " juego" : " juegos");
	write(a.small, 930 - width(a.small, n), 44, n, SOFT);
	for (int i = 0; i < int(games.size()); i++) {
		const int y = 124 + i * 54;
		if (i == at) fill(30, y, 390, 48, YELLOW);
		write(a.big, 46, y + 3, games[i].name, i == at ? NIGHT : games[i].there ? TEXT : MISSING);
	}
	const entry &g = games[at];
	fill(450, 124, 480, 272, PANEL);
	if (g.there) put(g.photo, 450, 124);
	else { const std::string t = "Falta " + g.zip; write(a.big, 690 - width(a.big, t) / 2, 238, t, MISSING); }
	write(a.big, 450, 404, g.name, YELLOW);
	write(a.small, 450, 446, g.about, TEXT);
	if (!error.empty()) write(a.small, 30, 412, "No se pudo cargar:", RED), write(a.small, 30, 442, error.substr(0, 40), RED);
	fill(30, 490, 900, 1, rgb(40, 58, 112));
	put(a.cross, 30, 504);
	int x = write(a.small, 64, 501, "Jugar", SOFT) + 30;
	put(a.square, x, 504);
	write(a.small, x + 34, 501, "Ajustes y DIP", SOFT);
	const std::string keys = "Jugando: SELECT + cuadrado, tamaño · SELECT + R, GPU o CPU";
	write(a.small, 930 - width(a.small, keys), 501, keys, MISSING);
}
// A game's settings: its test menu, its switches and what's kept
struct setting { std::string name, state; };
inline void settings(art &a, const entry &g, const std::vector<setting> &rows, int at, bool right)
{
	a.start(a.back);
	put(a.title, 30, 20);
	write(a.small, 930 - width(a.small, "Ajustes"), 44, "Ajustes", SOFT);
	write(a.big, 30, 104, g.name, YELLOW);
	for (int i = 0; i < int(rows.size()); i++) {
		const int y = 156 + i * 42;
		fill(30, y, 900, 38, i == at ? YELLOW : PANEL);
		write(a.small, 46, y + 4, rows[i].name, i == at ? NIGHT : TEXT);
		write(a.small, 914 - width(a.small, rows[i].state), y + 4, rows[i].state, i == at ? NIGHT : SOFT);
	}
	write(a.small, 30, 418, std::string("Dificultad, créditos y país están en el menú TEST: abajo mueve, X elige") + (right ? ", derecha cambia." : "."), SOFT);
	write(a.small, 30, 448, "Sal por EXIT para que se guarde. Tarda unos segundos en abrirse. Jugando: SELECT + círculo.", SOFT);
	fill(30, 490, 900, 1, rgb(40, 58, 112));
	put(a.cross, 30, 504);
	write(a.small, 64, 501, "Elegir", SOFT);
	write(a.small, 930 - width(a.small, "Círculo: volver"), 501, "Círculo: volver", SOFT);
}
}
