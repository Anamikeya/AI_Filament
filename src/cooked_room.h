#pragma once
// A room with its light already baked, as one file: made on a PC by cook_room, read on a phone. No graphics API.
#include "bake/bake.h"
#include "room_layout.h"

#include <cstdint>
#include <string>
#include <vector>

namespace aif {

struct CookedRoom {
	bake::Room room;
	std::vector<Ball> balls;
	rimgui::rt::vec3 sun; // Irradiance facing it.
	float sky_strength = 1;
	rimgui::rt::vec3 eye, target;
	float vertical_fov_degrees = 60, exposure = 1;

	// The lightmap: `charts` as in bake::Lightmap, its texels as R11F_G11F_B10F, 32 bits each.
	int width = 0, height = 0;
	std::vector<bake::Chart> charts;
	std::vector<std::uint32_t> sky, sun_bounced; // Two layers, to be scaled by the sky's and the sun's strength when drawn.
	std::vector<std::uint32_t> both;             // The two added up for this sun and sky: one texture, one light.
	bake::ProbeGrid probes;
};

// Colours as the graphics card's packed float format; negative and not-a-number become 0.
std::uint32_t pack_r11g11b10f(rimgui::rt::vec3 colour);
rimgui::rt::vec3 unpack_r11g11b10f(std::uint32_t packed);

CookedRoom cook(const RoomLayout &layout, const bake::Options &options);
std::vector<char> to_bytes(const CookedRoom &room);
// Throws std::runtime_error when the bytes are not a whole cooked room of this version.
CookedRoom from_bytes(const char *data, std::size_t size);

} // namespace aif
