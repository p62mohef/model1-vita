// The test menu opened and used with the console's buttons, and what the battery keeps, for one game:
// service_test <game> <roms> <folder for the pictures> <to its settings> <what's changed there> <out of the menu>
// (d down, x cross, r right, - a second)
#include "../src/machine/model1.h"
#include "../src/machine/model1_romset.h"
#include "../src/rt/rec_rt.h"
#include "../src/host/png.h"
#include "../vita/service.h"
int main(int c, char **v)
{
	const std::string g = v[1], R = v[2], O = v[3];
	const std::string to = c > 4 ? v[4] : "", change = c > 5 ? v[5] : "", leave = c > 6 ? v[6] : "";
	service::menu menu;
	std::vector<uint8_t> kept;
	int bad = 0;
	auto check = [&](bool ok, const char *what) { if (!ok) { printf("%s: WRONG: %s\n", g.c_str(), what); bad++; } };
	for (int turn = 0; turn < 2; turn++) {
		auto set = romset::load(*romset::find(g), { R + "/" + g + ".zip", R + "/model1io.zip", R + "/model1io2.zip" });
		if (!set.ok) { puts(set.error.c_str()); return 1; }
		auto one = std::make_unique<model1>(std::move(set.regions));
		model1 &m = *one;
		m.enable_sound(); m.reset(); m.set_aspect(960.0f / 544);
		rec::attach(m.cpu(), g); m.run_cpu = [](int n) { rec::run(n); };
		if (turn) {
			auto broken = kept; broken[5000] ^= 1;
			check(!service::unpack(m, broken), "a damaged save taken");
			const std::string file = O + "/" + g + ".sav";
			check(service::write_file(file, kept) && service::write_file(file, kept) && service::load(m, file), "the save written and read");
			check(service::pack(m) == kept, "the same after reading it");
		}
		int most = 0;
		auto run = [&](int n, bool down = false, bool cross = false, bool right = false) {
			for (int i = 0; i < n; i++) {
				uint8_t sys = (down ? 0x80 : 0) | (right ? 0x40 : 0);
				menu.frame(m, sys, down, cross);
				m.m_inputs[0] = uint8_t(~sys); m.m_inputs[1] = m.m_inputs[2] = 0xff;
				m.run_frame(); m.m_audio_out.clear();
				if (menu.on && !menu.wait) most = std::max(most, m.frame_quads());
			}
		};
		int k = 0;
		auto shot = [&](const char *what) { m.redraw(); char n[300]; snprintf(n, sizeof n, "%s/S%s_%d%d_%s.png", O.c_str(), g.c_str(), turn, k++, what); write_png(n, m.frame().data(), m.frame_w(), m.frame_h()); };
		menu.open(service::ready_at(g));
		run(service::ready_at(g) + 200); shot("menu");
		if (g == "netmerc" && !turn) { run(5, false, true); run(200); }      // (its first time: what it kept was nothing)
		auto keys = [&](const std::string &all) { for (char k : all) { if (k != '-') run(5, k == 'd', k == 'x', k == 'r'); run(k == 'd' || k == 'r' ? 20 : 60); } };
		most = 0;
		keys(turn && g == "netmerc" ? to.substr(1) : to); shot("settings");
		if (!turn) { keys(change); shot("changed"); }
		check(menu.on, "still in the menu");
		if (!turn) { keys(leave); shot("left"); run(1500); shot("later"); check(!menu.on, "the menu known to be left"); }
		kept = service::pack(m);
		printf("%s turn %d: polygons in the menu at most %d, settings' mark %08x\n", g.c_str(), turn, most, service::settings_mark(m));
		menu.close();
	}
	printf("%s: %s\n", g.c_str(), bad ? "FAILED" : "passed");
	return bad;
}
