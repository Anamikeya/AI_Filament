#pragma once
// The home (home.h) with its light already baked, as one file: made on a PC by cook_home, read on a phone. No graphics API.
#include "bake/light_grid.h"
#include "home.h"

#include <array>
#include <vector>

namespace aif {

// What the home is lit by at one moment.
struct HomeLight {
	rimgui::rt::vec3 sun; // Irradiance facing it.
	float sky = 0;
	std::array<rimgui::rt::vec3, home_lamps> lamps{}; // Candela, by colour.
};
struct HomeMoment {
	const char *name;
	HomeLight light;
};
inline std::array<HomeMoment, 4> home_moments()
{
	return {{{"day", {home_sun, 1, {}}}, {"ceiling", {{}, 0, {home_shine[CeilingLamp]}}}, {"table", {{}, 0, {{{}, home_shine[TableLamp]}}}}, {"evening", {{}, 0.12f, home_shine}}}};
}

// The home's layers: the sky, the sun, what bounces of each lamp's light, and then all of each lamp's light.
struct CookedHome {
	bake::LightLayers layers;
	// `whole_lamps`: what comes straight from the lamps is in it too, and not left to be drawn in real time.
	void light(const HomeLight &, bool whole_lamps, bake::LightGrid &, std::vector<bake::Harmonics> &objects) const;
	// Which placements have a light of their own, as MeshView is told of them; no light yet.
	std::vector<bake::Probe> objects(std::size_t placements) const;
};

bake::Options home_options(); // A quarter of a metre between probes: at half a metre a lamp's own light is too blurred.
CookedHome cook_home(const bake::Options &);
std::vector<char> to_bytes(const CookedHome &);
// Throws std::runtime_error when the bytes are not a whole cooked home of this version.
CookedHome home_from_bytes(const char *data, std::size_t size);

} // namespace aif
