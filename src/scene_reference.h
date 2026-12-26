#pragma once
// What a scene of meshes should look like: every pixel path-traced on the processor, with the baker's own rays.
#include "bake/scene.h"
#include "picture.h"

namespace aif {

struct Eye {
	rimgui::rt::vec3 from, to;
	float vertical_fov_degrees = 60;
	// The direction through a point of the picture, from -1 to 1 across and up it.
	rimgui::rt::vec3 through(float across, float up, float aspect) const;
};

// The light in parts, which add up: what comes straight from the sun, and all the rest. Alpha is the part of a pixel that is
// not sky; the sky's own colour is left out, as Filament's pictures leave it out.
struct Reference {
	Picture direct, bounced;
};
// Without the scene's lamps.
Reference trace_picture(const bake::Scene &, rimgui::rt::vec3 sun, float sky_strength, const Eye &, int width, int height, int paths);

// One view traced once, each light on its own at a strength of 1 (the sun an irradiance of 1, a lamp 1 candela): any mixture
// of them is a sum.
struct TracedLayers {
	Picture sky, sun_direct, sun_bounced;
	struct OfLamp {
		Picture direct, bounced;
	};
	std::vector<OfLamp> lamps; // One for each of the scene's.
	// `only_bounced` leaves out what comes straight from the sun and the lamps.
	Picture mix(rimgui::rt::vec3 sun, float sky_strength, const std::vector<rimgui::rt::vec3> &intensities, bool only_bounced = false) const;
};
// Another `seed` gives a picture of the same whose noise has nothing to do with the first's.
TracedLayers trace_layers(const bake::Scene &, const Eye &, int width, int height, int paths, std::uint32_t seed = 7);

} // namespace aif
