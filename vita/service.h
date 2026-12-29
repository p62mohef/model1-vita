// The cabinet's test menu, its DIP switches and what its battery kept (tests/service_test.cpp tries them on the PC)
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include "../src/machine/model1.h"

namespace service
{
// The I/O board's switches (three banks of eight, all off: 0xff) that change something seen; Star Wars and Wing War
// were given none. They were for the ones making the games.
struct dip { const char *game; int bank, bit; const char *name; };
inline constexpr dip DIPS[] = {
	{ "vr", 2, 7, "DIP 3-8: ver dificultad y tiempos" },
	{ "vf", 2, 6, "DIP 3-7: sin identificar, cambia el ritmo" },
	{ "netmerc", 1, 0, "DIP 2-1: otra dirección de la vista" },
	{ "netmerc", 1, 4, "DIP 2-5: ver contadores" },
	{ "netmerc", 1, 6, "DIP 2-7: vista más cercana" },
	{ "netmerc", 1, 7, "DIP 2-8: ver datos de depuración" },
};

// The test menu played with the console's buttons: down moves (the cabinet's SERVICE), cross chooses (its TEST)
struct menu
{
	bool on = false;
	int wait = 0;                             // frames until TEST is pressed (a game being started)
	void open(int after = 0) { on = true; wait = after; test = after ? 0 : 10; served = 0; seen = out = 0; }
	void close() { on = false; test = served = wait = 0; }
	// Before each frame, with the buttons' ports (a bit set: pressed)
	void frame(model1 &m, uint8_t &sys, bool down, bool cross)
	{
		if (!on) return;
		if (wait > 0) { sys = 0; if (--wait == 0) test = 10; }
		else {
			if (down && !was_down) served = 6;
			if (cross && !was_cross && !test) test = 6;
			// Left by its EXIT: the game's own mark where it's known, or 3D again and no TEST written
			const bool playing = m.title().name == "swa" ? !m.in_test_menu_mode() : m.frame_quads() > 20 && !written(m);
			out = playing ? out + 1 : 0;
			if (++seen > 300 && out > 120) close();
		}
		sys &= 0x7f;                          // (the third view button, down too: it changes values in Virtua Racing's)
		was_down = down; was_cross = cross;
		if (served > 0) { sys |= 0x08; served--; }
		if (test > 0) { sys |= 0x04; test--; }
	}
	// TEST, in any of the games' letters: the first the same as the last, S one before, E fifteen
	static bool written(const model1 &m)
	{
		const auto &t = m.tile_words();
		for (size_t i = 0; i + 3 < t.size(); i++) {
			const int a = t[i] & 0x1fff;
			if ((t[i + 3] & 0x1fff) == a && (t[i + 2] & 0x1fff) == a - 1 && (t[i + 1] & 0x1fff) == a - 15) return true;
		}
		return false;
	}
private:
	int test = 0, served = 0, seen = 0, out = 0;
	bool was_down = false, was_cross = false;
};
// The frame from which each game listens to TEST
inline int ready_at(std::string_view game) { return game == "netmerc" ? 1200 : 900; }

// ---- What the battery kept: settings, records ----
constexpr char MARK[8] = { 'M', '1', 'S', 'A', 'V', 'E', '0', '1' };
inline std::vector<uint8_t> pack(model1 &m)
{
	std::vector<uint8_t> v(MARK, MARK + 8);
	v.insert(v.end(), m.eeprom(), m.eeprom() + model1::EEPROM_SIZE);
	v.insert(v.end(), m.nvram().begin(), m.nvram().end());
	uint32_t sum = 2166136261u;
	for (uint8_t b : v) sum = (sum ^ b) * 16777619u;
	for (int i = 0; i < 4; i++) v.push_back(uint8_t(sum >> (8 * i)));
	return v;
}
inline bool unpack(model1 &m, const std::vector<uint8_t> &v)     // (a machine just reset. A damaged one: not used)
{
	const size_t body = 8 + model1::EEPROM_SIZE + m.nvram().size();
	if (v.size() != body + 4 || memcmp(v.data(), MARK, 8)) return false;
	uint32_t sum = 2166136261u;
	for (size_t i = 0; i < body; i++) sum = (sum ^ v[i]) * 16777619u;
	for (int i = 0; i < 4; i++) if (v[body + i] != uint8_t(sum >> (8 * i))) return false;
	memcpy(m.eeprom(), &v[8], model1::EEPROM_SIZE);
	std::copy(v.begin() + 8 + model1::EEPROM_SIZE, v.end() - 4, m.nvram().begin());
	return true;
}
inline uint32_t settings_mark(model1 &m)
{
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < model1::EEPROM_SIZE; i++) h = (h ^ m.eeprom()[i]) * 16777619u;
	return h;
}
inline std::vector<uint8_t> read_file(const std::string &name)
{
	std::vector<uint8_t> v;
	if (FILE *f = fopen(name.c_str(), "rb")) {
		uint8_t part[4096];
		for (size_t n; (n = fread(part, 1, sizeof part, f)) > 0;) v.insert(v.end(), part, part + n);
		fclose(f);
	}
	return v;
}
// Whole or not at all: another file first, that takes the name once it's written
inline bool write_file(const std::string &name, const std::vector<uint8_t> &v)
{
	const std::string other = name + ".new";
	FILE *f = fopen(other.c_str(), "wb");
	if (!f) return false;
	const bool ok = fwrite(v.data(), 1, v.size(), f) == v.size();
	if (fclose(f) || !ok) return false;
	remove(name.c_str());
	return rename(other.c_str(), name.c_str()) == 0;
}
inline bool load(model1 &m, const std::string &name) { return unpack(m, read_file(name)) || unpack(m, read_file(name + ".new")); }
}
