// The bridge to Filament over a long session: the view resized back and forth, at many sizes, and the room rebuilt many
// times. Draws in a window that is never shown. The program sits beside the lab, for its materials/ folder.
#include "filament_room.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <cmath>
#include <cstdio>
#include <filesystem>

using namespace aif;
using namespace rimgui::rt;

namespace {

int failures = 0;

SceneView many_boxes(int count, float shift)
{
	SceneView s;
	for (int i = 0; i < count; ++i) {
		s.room.boxes.push_back({{-2, float(i) + shift, -2}, {2, float(i) + 0.9f, 2}, {0.5f, 0.5f, 0.5f}});
	}
	s.room.sun_direction = normalize({0.2f, 0.5f, 1});
	s.sun = {1, 1, 1};
	return s;
}

// The alpha and red in the middle of the picture, where the boxes are.
void middle(const RenderTarget &target, float out[4])
{
	glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer());
	glReadBuffer(GL_COLOR_ATTACHMENT0);
	glReadPixels(target.width() / 2, target.height() / 2, 1, 1, GL_RGBA, GL_FLOAT, out);
}

struct Test {
	FilamentRoom room{std::filesystem::path(AIF_MATERIALS)};
	RenderTarget output{{Format::RGBA16F}, true};
	OrbitCamera camera;

	// The red in the middle.
	float draw(int width, int height, const SceneView &scene, const bake::Baked &baked, Lighting lighting, const char *what, const DrawOptions &options = {})
	{
		output.resize(width, height);
		Frame f;
		f.width = width;
		f.height = height;
		f.camera = &camera;
		f.view = camera.view();
		f.projection = camera.projection(float(width) / float(height));
		f.output = &output;
		room.draw(f, scene, baked, lighting, options);
		float pixel[4]{};
		middle(output, pixel);
		if (!(std::fabs(pixel[3] - 1) < 0.01f && pixel[0] > 0.01f)) {
			if (++failures < 10) {
				std::printf("FAILED: %s, %d x %d: the middle is %.3f, alpha %.3f\n", what, width, height, double(pixel[0]), double(pixel[3]));
			}
		}
		return pixel[0];
	}
};

int free_memory_mb() // NVIDIA's extension; -1 elsewhere.
{
	GLint kb = 0;
	while (glGetError() != GL_NO_ERROR) {
	}
	glGetIntegerv(0x9049, &kb); // GL_GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX
	return glGetError() == GL_NO_ERROR ? kb / 1024 : -1;
}

void run()
{
	Test t;
	t.camera.target = {0, 2, 0};
	t.camera.distance = 8;
	t.camera.yaw = 0;
	t.camera.pitch = 0;
	bake::Options quick;
	quick.texels_per_metre = 1;
	quick.samples = 4;
	quick.probe_samples = 4;
	quick.probe_spacing = 5;
	const SceneView scene = many_boxes(6, 0);
	const bake::Baked baked = bake::bake(scene.room, quick);

	// OpenGL gives new textures the names of deleted ones.
	for (int i = 0; i < 12; ++i) {
		t.draw(i % 2 ? 320 : 256, 200, scene, baked, i % 3 ? Lighting::Baked : Lighting::OneLight, "resized back and forth");
	}
	// The grid's texture is made anew for every sun, and its boxes with it.
	SceneView suns = scene;
	for (int i = 0; i < 12; ++i) {
		suns.sun = {float(1 + i % 3), 1, 1};
		t.draw(i % 2 ? 320 : 256, 200, suns, baked, i % 4 == 3 ? Lighting::Baked : Lighting::Grid, "the grid, for changing suns");
	}
	// What the grid holds reaches the picture: without the sun's own light, twice the sky gives twice the light, from a
	// texture that is filled anew and not made anew.
	{
		bake::Options fine = quick;
		fine.samples = 64;
		fine.probe_samples = 256;
		fine.probe_spacing = 0.5f;
		const bake::Baked fine_baked = bake::bake(scene.room, fine);
		DrawOptions no_sun;
		no_sun.sun = false;
		SceneView skies = scene;
		const float once = t.draw(256, 200, skies, fine_baked, Lighting::Grid, "the grid, sky 1", no_sun);
		skies.sky_strength = 2;
		const float twice = t.draw(256, 200, skies, fine_baked, Lighting::Grid, "the grid, sky 2", no_sun);
		const float lightmap = t.draw(256, 200, skies, fine_baked, Lighting::Baked, "the lightmap, sky 2", no_sun);
		std::printf("the grid's middle: %.4f, with twice the sky %.4f; the lightmap's %.4f\n", double(once), double(twice), double(lightmap));
		if (!(std::fabs(twice / once - 2) < 0.02f && std::fabs(twice / lightmap - 1) < 0.15f)) {
			std::printf("FAILED: the grid's light does not follow the sky, or is not the lightmap's\n");
			++failures;
		}
	}
	// Baked for a day: when the sun moves along its arc, the lightmap's and the grid's textures are filled anew and both
	// show the new light. The boxes stand on ground here, which is what the sun's light bounces off.
	{
		SceneView day = many_boxes(4, 0);
		day.room.boxes.push_back({{-8, -0.6f, -8}, {8, -0.1f, 8}, {0.7f, 0.7f, 0.7f}});
		day.sun = {12, 12, 12};
		bake::Options steps = quick;
		steps.texels_per_metre = 4;
		steps.samples = 64;
		steps.probe_samples = 256;
		steps.probe_spacing = 0.5f;
		steps.sun_steps = 5;
		bake::Baked day_baked = bake::bake(day.room, steps);
		DrawOptions no_sun;
		no_sun.sun = false;
		float lightmap[2], grid[2];
		for (int i = 0; i < 2; ++i) {
			day.room.sun_direction = bake::sun_at(day_baked.sun_azimuth, i == 0 ? 0.3f : 1.4f);
			bake::set_sun(day_baked, day.room.sun_direction);
			lightmap[i] = t.draw(256, 200, day, day_baked, Lighting::Baked, "the lightmap, through a day", no_sun);
			grid[i] = t.draw(256, 200, day, day_baked, Lighting::Grid, "the grid, through a day", no_sun);
		}
		std::printf("a low sun and a high one: the lightmap's middle %.4f and %.4f, the grid's %.4f and %.4f\n", double(lightmap[0]), double(lightmap[1]), double(grid[0]),
			double(grid[1]));
		if (!(lightmap[1] > lightmap[0] * 1.1f && std::fabs(grid[0] / lightmap[0] - 1) < 0.15f && std::fabs(grid[1] / lightmap[1] - 1) < 0.15f)) {
			std::printf("FAILED: the baked light does not follow the sun along its arc\n");
			++failures;
		}
	}
	// Each size takes about 50 MB in Filament. A hundred that were kept would take 5 GB.
	const int before = free_memory_mb();
	for (int i = 0; i < 100; ++i) {
		t.draw(1280 + i, 720, scene, baked, Lighting::Baked, "many sizes");
	}
	const int after = free_memory_mb();
	std::printf("graphics memory free: %d MB before a hundred sizes, %d MB after\n", before, after);
	if (before >= 0 && before - after > 2000) {
		std::printf("FAILED: graphics memory is not given back\n");
		++failures;
	}
	// Filament has 131072 entities; this uses 144000.
	const SceneView more[2]{many_boxes(120, 0), many_boxes(120, 0.01f)};
	const bake::Baked more_baked = bake::bake(more[0].room, quick);
	for (int i = 0; i < 600; ++i) {
		t.draw(64, 64, more[i % 2], more_baked, Lighting::Baked, "rebuilt many times");
	}
}

} // namespace

int main()
{
	if (!glfwInit()) {
		std::printf("GLFW could not start\n");
		return 2;
	}
	glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
	glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
	glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
	GLFWwindow *window = glfwCreateWindow(64, 64, "AI_Filament test", nullptr, nullptr);
	if (!window) {
		std::printf("no OpenGL 4.3 window\n");
		return 2;
	}
	glfwMakeContextCurrent(window);
	try {
		if (!load_gl()) {
			throw std::runtime_error("OpenGL could not be loaded");
		}
		run();
	} catch (const std::exception &e) {
		std::printf("FAILED: %s\n", e.what());
		++failures;
	}
	glfwDestroyWindow(window);
	glfwTerminate();
	return failures ? 1 : 0;
}
