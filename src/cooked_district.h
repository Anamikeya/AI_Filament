#pragma once
// The district (district.h) with its light already baked, as one file: made on a PC by cook_district, read on a phone. No
// graphics API. The meshes are not in it: make_district makes the same ones everywhere.
#include "bake/light_grid.h"
#include "district.h"

#include <cstdint>
#include <vector>

namespace aif {

struct CookedDistrict {
	float side = 0;
	std::int32_t rings = 0;
	rimgui::rt::vec3 sun; // Irradiance facing it.
	float sky_strength = 1;
	bake::LightGrid grid;
	std::vector<bake::Probe> objects; // One a placement; those of things with a light of their own are valid.
};

CookedDistrict cook_district(float side, int rings, const bake::Options &);
std::vector<char> to_bytes(const CookedDistrict &);
// Throws std::runtime_error when the bytes are not a whole cooked district of this version.
CookedDistrict district_from_bytes(const char *data, std::size_t size);

} // namespace aif
