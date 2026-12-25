// AI_Filament: lighting research on Google Filament, in R_ImGUI's RenderLab. The techniques are in techniques.h.
#include "room.h"
#include "techniques.h"
#include "template_techniques.h"

#include <algorithm>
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
	config.make_scene = [balls](rimgui::rt::Scene &scene) { aif::make_room(scene, balls); };
	config.place_camera = aif::place_camera;
	return lab.run(config, argc, argv);
}
