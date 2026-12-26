#pragma once
// A made-up piece of a town, for the baker and the renderer to be tried on: a block with a building every 30 m, each turned
// its own way, and small round things strewn over all of it. No graphics API.
#include "bake/scene.h"
#include "scene_reference.h"

#include <array>

namespace aif {

// `side` metres square round the origin, ground at y 0. Always the same for the same side. `rings`: of the small balls.
bake::Scene make_district(float side, int rings = 12);
inline constexpr rimgui::rt::vec3 district_sun{12, 11.52f, 10.8f}; // The lab's room's.
inline constexpr float district_exposure = 0.6f;
// Where it is looked at from: in a street that runs along z between two rows of blocks, and from above.
struct DistrictEye {
	const char *name;
	Eye eye;
};
inline std::array<DistrictEye, 2> district_eyes(float side)
{
	const float street = -side / 2 + 30; // The blocks are 30 m apart from the district's edge on.
	return {{{"street", {{street, 1.7f, side / 2 - 14}, {street, 2.6f, -side / 2}, 62}}, {"above", {{side * 0.55f, side * 0.6f, side * 0.75f}, {0, 0, 0}, 50}}}};
}
// A ball of radius 1 round the origin, `rings` from pole to pole and twice that round.
bake::Mesh ball_mesh(int rings);

} // namespace aif
