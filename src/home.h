#pragma once
// The home of docs/INTERACTIVE_ROOM_PLAN.md: a living room with a window to the sun and, through a doorway, a store room that
// has none. 6 x 8 metres inside. Made of cubes and balls placed. No graphics API.
#include "bake/scene.h"
#include "scene_reference.h"

#include <array>

namespace aif {

enum HomeLamp { CeilingLamp, TableLamp, home_lamps };

// Always the same. Its lamps are in the order of HomeLamp, `direct` not set.
bake::Scene make_home();

inline constexpr rimgui::rt::vec3 home_sun{12, 11.52f, 10.8f}; // The lab's room's.
inline constexpr float home_exposure = 0.6f;
// The lamps' intensities, candela by colour, in the sun's units: warm bulbs, as bright as makes a picture at that exposure.
inline constexpr std::array<rimgui::rt::vec3, home_lamps> home_shine{{{16, 12.5f, 8.5f}, {3.2f, 2.2f, 1.2f}}};

struct HomeEye {
	const char *name;
	Eye eye;
};
inline std::array<HomeEye, 2> home_eyes()
{
	return {{{"living", {{2.5f, 1.65f, 0.6f}, {-1.2f, 0.9f, -3}, 65}}, {"store", {{0.3f, 1.65f, -1.2f}, {-0.5f, 0.8f, 4}, 65}}}};
}

} // namespace aif
