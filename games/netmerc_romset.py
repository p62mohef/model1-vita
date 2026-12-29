"""Sega NetMerc's ROM set (MAME's src/mame/sega/model1.cpp, ROM_START(netmerc)), for tools/romset.py."""

ROMS = [
    ('epr-18120.ic5', 0xde489762, 'maincpu', 0xf80000, 'raw'),
    ('epr-18120.ic5', 0xde489762, 'maincpu', 0x000000, 'raw'),
    ('epr-18122.ic6', 0x10581ab3, 'maincpu', 0x1000000, 'byte16'),
    ('epr-18123.ic7', 0x27e0d848, 'maincpu', 0x1000001, 'byte16'),
    ('epr-18124.ic8', 0x5a0e5618, 'maincpu', 0x1100000, 'byte16'),
    ('epr-18125.ic9', 0xbd47284f, 'maincpu', 0x1100001, 'byte16'),
    ('epr-18126.ic10', 0x43dc5ca8, 'maincpu', 0x1200000, 'byte16'),
    ('epr-18127.ic11', 0xd307a4ca, 'maincpu', 0x1200001, 'byte16'),
    ('netmerc_nvram.bin', 0x09866826, 'maincpu', 0x1f00000, 'raw'),
    ('315-5711.bin', 0x6a21f304, 'tgp_program', 0x0000, 'raw'),
]
REGIONS = {'tgp_program': (0x2000, 0x00)}
USE_IOBOARD = False
OPTIONAL = []
