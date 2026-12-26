#pragma once
// A made-up piece of a town, for the baker and the renderer to be tried on: a block with a building every 30 m, each turned
// its own way, and small round things strewn over all of it. No graphics API.
#include "bake/scene.h"

namespace aif {

// `side` metres square round the origin, ground at y 0. Always the same for the same side.
bake::Scene make_district(float side);
// A ball of radius 1 round the origin, `rings` from pole to pole and twice that round.
bake::Mesh ball_mesh(int rings);

} // namespace aif
