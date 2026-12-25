// AI_Filament: lighting research on Google Filament, in R_ImGUI's RenderLab. The techniques are in techniques.h.
#include "room.h"
#include "techniques.h"
#include "template_techniques.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>

int main(int argc, char **argv)
{
	rimgui::rt::Lab lab;
	aif::add_techniques(lab, argc, argv);
	add_template_techniques(lab);
	rimgui::rt::LabConfig config;
	config.title = "AI_Filament";
	config.shader_folders = {RIMGUI_SHADERS, "shaders"};
	// --no-balls: only what stands still, to test the lightmap on its own.
	const bool balls = std::none_of(argv + 1, argv + argc, [](const char *arg) { return std::string_view(arg) == "--no-balls"; });
	// --sun-elevation degrees: the sun's height, in place of the room's own (over 90: past the zenith). For measuring, with
	// --no-settings: a height saved by an earlier run is loaded after this and replaces it.
	float elevation = -1;
	for (int i = 1; i + 1 < argc; ++i) {
		if (std::string_view(argv[i]) == "--sun-elevation") {
			elevation = std::clamp(float(std::atof(argv[i + 1])), 0.0f, 180.0f);
		}
	}
	config.make_scene = [balls, elevation](rimgui::rt::Scene &scene) {
		aif::make_room(scene, balls);
		if (elevation >= 0) {
			scene.sun.elevation_degrees = elevation;
		}
	};
	// --look x,y,z,x,y,z: from where to where the camera looks, in place of the usual view.
	rimgui::rt::vec3 eye, at;
	bool look = false;
	for (int i = 1; i + 1 < argc; ++i) {
		if (std::string_view(argv[i]) == "--look") {
			look = std::sscanf(argv[i + 1], "%f,%f,%f,%f,%f,%f", &eye.x, &eye.y, &eye.z, &at.x, &at.y, &at.z) == 6 && length(at - eye) > 0.01f;
		}
	}
	config.place_camera = [=](rimgui::rt::OrbitCamera &camera, float &exposure_ev) {
		aif::place_camera(camera, exposure_ev);
		if (look) {
			const rimgui::rt::vec3 forward = normalize(at - eye);
			camera.target = at;
			camera.distance = length(at - eye);
			camera.yaw = std::atan2(-forward.x, -forward.z);
			camera.pitch = std::asin(-forward.y);
		}
	};
	return lab.run(config, argc, argv);
}
