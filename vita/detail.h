// The arcade's own detail, or the repo's extras: Virtua Racing's and Wing War's models are simpler far away and
// their scenery ends sooner in the arcade; the repo draws all of it whole (up to twice the polygons).
#pragma once
#include "../src/machine/model1.h"
#include "../src/games/vr/gameplay.h"
#include "../src/games/wingwar/gameplay.h"

inline bool has_detail(const std::string &game) { return game == "vr" || game == "wingwar"; }
inline void set_detail(model1 &m, const std::string &game, bool extras)
{
	if (game == "vr") { game::vr::set_lod(m, !extras); game::vr::set_extended_draw_distance(m, extras); }
	if (game == "wingwar") { game::wingwar::set_lod(m, !extras); game::wingwar::set_extended_draw_distance(m, extras); }
}
