#pragma once
// The test room, as objects in the lab's scene (so the Scene panel can move and recolour them), and the lab's scene as
// the baker and the renderers read it.
#include "bake/bake.h"
#include "room_layout.h"

#include <rimgui/rt/camera.h>
#include <rimgui/rt/scene.h>

#include <vector>

namespace aif {

struct SceneView {
	bake::Room room;         // What stands still: the scene's boxes, less any that are turned.
	std::vector<Ball> balls;
	rimgui::rt::vec3 sun;    // The sun's irradiance, facing it: colour times intensity.
	float sky_strength = 1;  // The Scene panel's "ambient".
};

// room_layout() as the lab's objects, sun and camera.
void make_room(rimgui::rt::Scene &scene, bool balls = true);
void place_camera(rimgui::rt::OrbitCamera &camera, float &exposure_ev);
SceneView view_of(const rimgui::rt::Scene &scene);

} // namespace aif
