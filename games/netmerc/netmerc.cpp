// Sega NetMerc (TecWar, 1993): the Virtuality headset game, not one of model1-recomps'. The set and the
// headset's starting pose are from MAME's src/mame/sega/model1.cpp, where it isn't marked as working.
// The I/O board's stand-in answers for its own (epr-18021 in model1io2.zip, tried: the same game a frame or two
// later, and slower) and for the head tracker's 386 board.
#include "../game.h"
#include "../script.h"
#include "../../machine/model1.h"
#include "../../machine/model1_romset.h"

namespace game::netmerc {

constexpr id ID{ "netmerc" };
constexpr uint32_t NVRAM_AT = 0x1f00000;     // (kept in the program's region, past its banks)

extern const profile PROFILE;
const profile PROFILE{
	ID, "Sega NetMerc", "netmerc", "games/netmerc/netmerc_map.txt", "run tools/romset.py --game netmerc roms/netmerc.zip",
	std::nullopt, std::nullopt, 0
};
extern const io_profile IO_PROFILE;
const io_profile IO_PROFILE{
	{
		"Coin 1", "", "Test", "Service", "", "", "", "",
		"Trigger", "Thumb", "Headset holder", "", "", "", "", "",
		"", "", "", "", "", "", "", ""
	},
	{ "Stick X", "", "Stick Y", "", "", "", "", "" },
	{ "NETMERC_STICKX", "", "NETMERC_STICKY", "", "", "", "", "" },
	{ 0x7f, 0x00, 0x7f, 0x00, 0x00, 0x00, 0x00, 0x00 },
	{ host_axis::left_x, host_axis::none, host_axis::left_y, host_axis::none, host_axis::none, host_axis::none, host_axis::none, host_axis::none },
	{},
	{ { { 0, 255, false }, {}, { 0, 255, true }, {}, {}, {}, {}, {} } },
	{},
	true
};
extern const video_traits VIDEO;
const video_traits VIDEO{};

static gameplay_callbacks create_gameplay(model1 &machine)
{
	gameplay_callbacks callbacks;
	callbacks.reset = [&machine] {
		const std::vector<uint8_t> &rom = machine.program_rom();
		if (rom.size() >= NVRAM_AT + 0x10000) std::copy_n(rom.begin() + NVRAM_AT, 0x10000, machine.nvram().begin());
		// the headset's: a place and three angles, 25736 to half a turn; looking ahead
		constexpr int16_t POSE[6] = { 0, 0, 0, 12868, 25736, 12868 };
		for (int i = 0; i < 6; i++)
			for (int b = 0; b < 2; b++) machine.write8(0xc00000 + 2 * (0x80 + i * 2 + b), uint8_t(uint16_t(POSE[i]) >> (8 * b)));
	};
	// A wide picture: rows that are one short pattern from side to side (the red flash when hit) go on across its sides
	callbacks.layer_sides = [](int, uint32_t *pixels, int width, int height, int ext) {
		constexpr int PERIOD = 8;
		const int first = ext, last = width - ext;
		for (int y = 0; y < height; y++) {
			uint32_t *const row = pixels + size_t(y) * width;
			if (!std::equal(row + first + PERIOD, row + last, row + first)) continue;
			for (int x = first - 1; x >= 0; x--) row[x] = row[x + PERIOD];
			for (int x = last; x < width; x++) row[x] = row[x - PERIOD];
		}
		return true;
	};
	return callbacks;
}

namespace {
class play final : public auto_play       // a coin, and shots
{
	script_inputs frame(int f) override
	{
		script_inputs in;
		in.analog[0] = uint8_t(127 + 60 * ((f / 200) % 3 - 1));
		in.analog[2] = uint8_t(127 + 40 * ((f / 300) % 3 - 1));
		if (f % 900 > 600 && f % 900 < 610) in.pressed[0] |= 0x01;
		if (f > 700 && f % 60 < 8) in.pressed[1] |= 0x01;
		if (f > 700 && f % 240 > 230) in.pressed[1] |= 0x02;
		return in;
	}
};
std::unique_ptr<auto_play> make_auto_play(const std::string &, uint32_t, bool) { return std::make_unique<play>(); }
const registration REGISTERED{ { &PROFILE, &IO_PROFILE, &VIDEO, nullptr, create_gameplay, make_auto_play } };

using namespace romset;
const rom ROMS[] = {
	{ "epr-18120.ic5", 0xde489762, MAINCPU, 0xf80000, RAW },
	{ "epr-18120.ic5", 0xde489762, MAINCPU, 0x000000, RAW },
	{ "epr-18122.ic6", 0x10581ab3, MAINCPU, 0x1000000, BYTE16 },
	{ "epr-18123.ic7", 0x27e0d848, MAINCPU, 0x1000001, BYTE16 },
	{ "epr-18124.ic8", 0x5a0e5618, MAINCPU, 0x1100000, BYTE16 },
	{ "epr-18125.ic9", 0xbd47284f, MAINCPU, 0x1100001, BYTE16 },
	{ "epr-18126.ic10", 0x43dc5ca8, MAINCPU, 0x1200000, BYTE16 },
	{ "epr-18127.ic11", 0xd307a4ca, MAINCPU, 0x1200001, BYTE16 },
	{ "netmerc_nvram.bin", 0x09866826, MAINCPU, NVRAM_AT, RAW },
	{ "315-5711.bin", 0x6a21f304, TGP_PROGRAM, 0x0000, RAW },
	{ "epr-18121.ic7", 0x113285b5, SNDCPU, 0x000000, WORDSWAP },
	{ "epr-18121.ic7", 0x113285b5, SNDCPU, 0x080000, WORDSWAP },
	{ "mpr-18134.ic32", 0x9a4109e5, PCM1, 0x000000, RAW },
	{ "mpr-18135.ic33", 0x291d17e4, PCM1, 0x200000, RAW },
	{ "mpr-18136.ic4", 0x2a9c0aaf, PCM2, 0x000000, RAW },
	{ "mpr-18128.ic26", 0x70d8028c, POLYGONS, 0x000000, WORD32 },
	{ "mpr-18129.ic27", 0x134feea3, POLYGONS, 0x000002, WORD32 },
	{ "mpr-18130.ic28", 0xc7aeae3e, POLYGONS, 0x400000, WORD32 },
	{ "mpr-18131.ic29", 0x32683b33, POLYGONS, 0x400002, WORD32 },
	{ "mpr-18132.ic30", 0xa17e3ac2, POLYGONS, 0x800000, WORD32 },
	{ "mpr-18133.ic31", 0xf56354dd, POLYGONS, 0x800002, WORD32 },
};
constexpr std::array<region_def, N_REGIONS> regions()
{
	std::array<region_def, N_REGIONS> r{};
	for (int i = 0; i < N_REGIONS; i++) r[i] = COMMON_REGIONS[i];
	r[COPRO_DATA] = { 0x200000, 0 };
	r[TGP_PROGRAM] = { 0x2000, 0 };
	return r;
}
const romset::definition ROMSET{ ID, "netmerc.zip", "netmerc", "Sega NetMerc", regions(), ROMS, 0xde489762, nullptr, false, false };
const romset::registration REGISTERED_SET{ ROMSET };
}

}
