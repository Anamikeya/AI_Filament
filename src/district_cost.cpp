// What a frame of the district costs to draw on this machine: small things lit from the grid, or each by a light of its own
// (from one table, or a material instance a thing), or all by one ambient light. Off screen; the ways take turns, so that a change of the
// machine's speed meets them all.
//   district_cost <materials folder> [--side metres] [--size WxH] [--frames n] [--rounds n] [--batching 0|1]
#include "bake/light_grid.h"
#include "district.h"
#include "mesh_view.h"

#include <filament/SwapChain.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace aif;
using rimgui::rt::vec3;

namespace {

struct Settings {
	float side = 90;
	int width = 7680, height = 4320, frames = 40, rounds = 3; // Large, so that the graphics card has the most to do.
	bool batching = false; // Filament's own: the parameters of many material instances in one buffer.
};

struct Way {
	const char *name;
	MeshView *view;
	MeshLight light;
	bool instancing; // Filament's own: things of the same mesh and material instance in one draw call.
	std::vector<FrameCost> rounds;
};

int run(const std::filesystem::path &materials, const Settings &s)
{
	const bake::Scene scene = make_district(s.side);
	bake::Options options; // A poor bake, quickly: how good the light is does not matter to what it costs.
	options.probe_spacing = 2;
	options.samples = 4;
	options.probe_samples = 16;
	options.object_size = 1;
	const bake::Baked baked = bake::bake(scene, options);
	const vec3 sun{12, 11.52f, 10.8f};

	// An engine for each of the three, as an engine looks through all of its material instances every frame. Their buffers are
	// large enough for a frame's commands: in smaller ones the threads wait for each other, and that would be in the times.
	filament::Engine::Config config;
	config.minCommandBufferSizeMB = 64;
	config.commandBufferSizeMB = 192;
	config.perRenderPassArenaSizeMB = 32;
	config.perFrameCommandsSizeMB = 16;
	config.driverHandleArenaSizeMB = 64;
	struct Running {
		filament::Engine *engine;
		filament::SwapChain *screen = nullptr;
		explicit Running(const filament::Engine::Config &config, bool batching)
			: engine(filament::Engine::Builder().backend(filament::Engine::Backend::OPENGL).config(&config).feature("material.enable_material_instance_uniform_batching", batching).build())
		{
			if (!engine) {
				throw std::runtime_error("Filament could not start");
			}
			screen = engine->createSwapChain(64, 64); // Never shown: a frame needs one to be timed.
		}
		Running(const Running &) = delete;
		Running &operator=(const Running &) = delete;
		~Running()
		{
			engine->destroy(screen);
			filament::Engine::destroy(engine);
		}
	} for_grid(config, s.batching), for_table(config, s.batching), for_own(config, s.batching);
	const auto file = [&](const char *name) {
		std::ifstream in(materials / name, std::ios::binary);
		return std::vector<char>{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	};
	const bake::LightGrid grid = bake::light_grid(baked.probes, sun, 1);
	MeshView all_grid(*for_grid.engine, scene, grid, {}, sun, 1, {}, file), table(*for_table.engine, scene, grid, baked.objects, sun, 1, {}, file, ObjectLights::Table),
		own(*for_own.engine, scene, grid, baked.objects, sun, 1, {}, file, ObjectLights::Instances);
	std::printf("%.0f m, %zu placements, %d x %d, 4 samples a pixel; material instances: grid %zu, table %zu, own instances %zu; the table: %.2f MB\n", double(s.side), scene.placements.size(), s.width, s.height, all_grid.materials(),
		table.materials(), own.materials(), double(table.table_bytes()) / 1e6);

	const float street = -s.side / 2 + 30;
	const std::pair<const char *, Eye> eyes[]{
		{"street", {{street, 1.7f, s.side / 2 - 14}, {street, 2.6f, -s.side / 2}, 62}},
		{"above", {{s.side * 0.55f, s.side * 0.6f, s.side * 0.75f}, {0, 0, 0}, 50}},
	};
	bool good = true;
	for (const auto &[name, eye] : eyes) {
		Way ways[]{
			{"one ambient light", &all_grid, MeshLight::OneLight, false, {}},
			{"all from the grid", &all_grid, MeshLight::Grid, false, {}},
			{"own light, table", &table, MeshLight::Grid, false, {}},
			{"own light, own instances", &own, MeshLight::Grid, false, {}},
			{"one ambient light, instanced", &all_grid, MeshLight::OneLight, true, {}},
			{"all from the grid, instanced", &all_grid, MeshLight::Grid, true, {}},
			{"own light, table, instanced", &table, MeshLight::Grid, true, {}},
			{"own light, own inst., instanced", &own, MeshLight::Grid, true, {}},
		};
		constexpr int count = int(std::size(ways));
		for (int round = 0; round < s.rounds; ++round) {
			for (int i = 0; i < count; ++i) {
				Way &w = ways[(i + round) % count];
				MeshShot shot;
				shot.light = w.light;
				shot.width = s.width;
				shot.height = s.height;
				shot.shadow_distance = s.side * 1.8f;
				const Running &on = w.view == &own ? for_own : w.view == &table ? for_table : for_grid;
				on.engine->setAutomaticInstancingEnabled(w.instancing);
				w.rounds.push_back(w.view->time_frames(on.screen, eye, shot, s.frames));
			}
		}
		std::printf("%s: ms a frame, median of %d rounds (least to most)\n  %-32s %-22s %-22s %-22s\n", name, s.rounds, "", "calling thread", "driver thread", "whole frame (timed)");
		for (Way &w : ways) {
			std::printf("  %-32s", w.name);
			for (double FrameCost::*part : {&FrameCost::app, &FrameCost::backend, &FrameCost::whole}) {
				std::sort(w.rounds.begin(), w.rounds.end(), [&](const FrameCost &a, const FrameCost &b) { return a.*part < b.*part; });
				char text[64];
				std::snprintf(text, sizeof text, "%.3f (%.3f-%.3f)", w.rounds[w.rounds.size() / 2].*part, w.rounds.front().*part, w.rounds.back().*part);
				std::printf(" %-22s", text);
			}
			const int fewest = std::min_element(w.rounds.begin(), w.rounds.end(), [](const FrameCost &a, const FrameCost &b) { return a.frames < b.frames; })->frames;
			std::printf(" %d%s\n", fewest, fewest * 2 < s.frames ? " too few frames were timed" : "");
			good = good && fewest * 2 >= s.frames;
		}
	}
	std::printf("The whole frame is the graphics card's time where it is well above both threads'.\n");
	return good ? 0 : 1;
}

} // namespace

int main(int argc, char **argv)
{
	Settings s;
	bool good = argc >= 2 && argc % 2 == 0;
	for (int i = 2; good && i + 1 < argc; i += 2) {
		const std::string what = argv[i];
		const char *value = argv[i + 1];
		if (what == "--side") {
			s.side = float(std::atof(value));
		} else if (what == "--frames") {
			s.frames = std::atoi(value);
		} else if (what == "--rounds") {
			s.rounds = std::atoi(value);
		} else if (what == "--batching") {
			s.batching = std::atoi(value) != 0;
		} else {
			good = what == "--size" && std::sscanf(value, "%dx%d", &s.width, &s.height) == 2;
		}
	}
	if (!good || s.side < 60 || s.frames < 1 || s.rounds < 1 || s.width < 1 || s.height < 1 || s.width > 8192 || s.height > 8192) {
		std::printf("district_cost <materials folder> [--side metres, 60 or more] [--size WxH] [--frames n] [--rounds n] [--batching 0|1]\n");
		return 2;
	}
	try {
		return run(argv[1], s);
	} catch (const std::exception &e) {
		std::printf("%s\n", e.what());
		return 1;
	}
}
