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

// The light in two parts, which add up: what comes straight from the sun, and all the rest. Alpha is the part of a pixel
// that is not sky; the sky's own colour is left out, as Filament's pictures leave it out.
struct Reference {
	Picture direct, bounced;
};
Reference trace_picture(const bake::Scene &, rimgui::rt::vec3 sun, float sky_strength, const Eye &, int width, int height, int paths);

} // namespace aif
