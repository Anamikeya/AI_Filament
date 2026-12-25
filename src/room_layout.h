#pragma once
// The test room as numbers, with no graphics API: what the lab, the cooker and the phone's app all draw.
#include "bake/bake.h"

#include <vector>

namespace aif {

// Things that move: not baked, lit by the probes.
struct Ball {
	rimgui::rt::vec3 centre, albedo;
	float radius = 0.5f;
};

struct RoomLayout {
	template <typename T>
	struct Named {
		const char *name;
		T is;
	};
	std::vector<Named<bake::Box>> boxes;
	std::vector<Named<Ball>> balls;
	float sun_azimuth_degrees = 78, sun_elevation_degrees = 34, sun_intensity = 12, sky_strength = 1;
	rimgui::rt::vec3 sun_colour{1, 0.96f, 0.9f};
	// The view the pictures are of: an orbit camera's.
	rimgui::rt::vec3 target{0.1f, 1.25f, -1.0f};
	float distance = 4.7f, yaw = 0, pitch = 0.06f, vertical_fov_degrees = 62, exposure_ev = 1;
};

// Two rooms joined by a gap in a wall, a window the sun comes through, a doorway, furniture, and ground and a wall
// outside: a sunlit part, a part lit only by bounces, a dark corner and the open air in one view of each.
RoomLayout room_layout();

} // namespace aif
