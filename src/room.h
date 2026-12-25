#pragma once
// The test room, as objects in the lab's scene (so the Scene panel can move and recolour them), and the lab's scene as
// the baker and the renderers read it.
#include "bake/bake.h"

#include <rimgui/rt/camera.h>
#include <rimgui/rt/scene.h>

#include <vector>

namespace aif {

// Things that move: not baked, lit by the probes.
struct Ball {
	rimgui::rt::vec3 centre, albedo;
	float radius = 0.5f;
};

struct SceneView {
	bake::Room room;         // What stands still: the scene's boxes, less any that are turned.
	std::vector<Ball> balls;
	rimgui::rt::vec3 sun;    // The sun's irradiance, facing it: colour times intensity.
	float sky_strength = 1;  // The Scene panel's "ambient".
};

// Two rooms joined by a gap in a wall, a window the sun comes through, a doorway, furniture, and ground and a wall
// outside: a sunlit part, a part lit only by bounces, a dark corner and the open air in one view of each.
void make_room(rimgui::rt::Scene &scene, bool balls = true);
void place_camera(rimgui::rt::OrbitCamera &camera, float &exposure_ev);
SceneView view_of(const rimgui::rt::Scene &scene);

} // namespace aif
