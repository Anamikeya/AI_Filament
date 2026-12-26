// A district of triangle meshes (district.h), baked, drawn by Filament with the light grid and with one ambient light, and
// held against a path-traced picture of the same view. No window.
//   district_pictures <materials folder> <out folder> [--side metres] [--spacing metres] [--size WxH] [--paths n]
//     [--places n] [--probes n] [--hold x] [--objects x] [--rings n] [--max-error x]
// The errors are root mean squares in display values, 0 to 1. The one ambient light is given the level, by channel and for
// each view, that comes nearest the path-traced picture: no author could set it better. Exit 1 when the grid is further
// off than --max-error anywhere, or no nearer than the ambient light: over all, on what moves,
// or in the bounced light alone; or when the small things look otherwise with their lights in one table, drawn many in a
// call, than each with a material instance of its own.
#include "district.h"
#include "mesh_view.h"
#include "scene_reference.h"

#include <rimgui/rt/image.h>
#include <utils/Entity.h>
#include <utils/EntityManager.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace aif;
using rimgui::rt::vec3;

namespace {

constexpr vec3 sun = district_sun;
constexpr float sky_strength = 1, exposure = district_exposure;

struct Settings {
	float side = 90, spacing = 2, hold = bake::Options{}.grid_hold, rounding = bake::Options{}.grid_rounding, objects = 1, max_error = 0;
	int width = 640, height = 360, paths = 144, places = 144, probes = 576; // About a minute.
	int rings = 12;
};

Picture sum(const Picture &a, const Picture &b, vec3 scale = {1, 1, 1})
{
	Picture out = a;
	for (std::size_t i = 0; i < out.rgba.size(); i += 4) {
		out.rgba[i] += b.rgba[i] * scale.x;
		out.rgba[i + 1] += b.rgba[i + 1] * scale.y;
		out.rgba[i + 2] += b.rgba[i + 2] * scale.z;
	}
	return out;
}

struct Error {
	double all = 0, movers = 0;
};
// Over the pixels that hold no sky; and over those of the movers alone.
Error error_of(const Picture &a, const Picture &truth, const std::vector<char> &mover)
{
	double squares[2]{};
	std::size_t count[2]{};
	for (std::size_t i = 0; i < mover.size(); ++i) {
		if (truth.rgba[i * 4 + 3] < 0.999f) {
			continue;
		}
		double d2 = 0;
		for (std::size_t c = 0; c < 3; ++c) {
			const double d = double(shown(a.rgba[i * 4 + c] * exposure)) - double(shown(truth.rgba[i * 4 + c] * exposure));
			d2 += d * d / 3;
		}
		squares[0] += d2, ++count[0];
		if (mover[i]) {
			squares[1] += d2, ++count[1];
		}
	}
	return {std::sqrt(squares[0] / double(std::max<std::size_t>(count[0], 1))), std::sqrt(squares[1] / double(std::max<std::size_t>(count[1], 1)))};
}

// In any channel of any pixel, in display values.
double largest_difference(const Picture &a, const Picture &b)
{
	double most = 0;
	for (std::size_t i = 0; i < a.rgba.size(); ++i) {
		most = std::max(most, std::fabs(double(shown(a.rgba[i] * exposure)) - double(shown(b.rgba[i] * exposure))));
	}
	return most;
}

// The ambient light's level by channel whose picture, with the sun's light added, is nearest.
vec3 best_level(const Picture &direct, const Picture &ambient, const Picture &truth)
{
	float best[3]{};
	for (std::size_t c = 0; c < 3; ++c) {
		double least = 1e30;
		for (int step = 0; step <= 600; ++step) {
			const float level = float(step) * 0.01f;
			double squares = 0;
			for (std::size_t i = 0; i < truth.rgba.size(); i += 4 * 7) { // Every seventh pixel is plenty.
				if (truth.rgba[i + 3] >= 0.999f) {
					const double d = double(shown((direct.rgba[i + c] + ambient.rgba[i + c] * level) * exposure)) - double(shown(truth.rgba[i + c] * exposure));
					squares += d * d;
				}
			}
			if (squares < least) {
				least = squares;
				best[c] = level;
			}
		}
	}
	return {best[0], best[1], best[2]};
}

void save(const std::filesystem::path &file, const Picture &p, const Eye &eye, const bake::Sky &sky)
{
	std::vector<unsigned char> out(p.rgba.size());
	for (int y = 0; y < p.height; ++y) {
		for (int x = 0; x < p.width; ++x) {
			const std::size_t at = (std::size_t(y) * std::size_t(p.width) + std::size_t(x)) * 4;
			const vec3 behind = sky.radiance(eye.through((float(x) + 0.5f) / float(p.width) * 2 - 1, (float(y) + 0.5f) / float(p.height) * 2 - 1, float(p.width) / float(p.height))) *
								(sky_strength * (1 - p.rgba[at + 3]));
			const float channels[3]{p.rgba[at] + behind.x, p.rgba[at + 1] + behind.y, p.rgba[at + 2] + behind.z};
			for (std::size_t c = 0; c < 3; ++c) {
				out[at + c] = static_cast<unsigned char>(std::lround(shown(channels[c] * exposure) * 255));
			}
			out[at + 3] = 255;
		}
	}
	if (!rimgui::rt::write_png_bottom_up(file.string().c_str(), p.width, p.height, out.data())) {
		throw std::runtime_error("cannot write " + file.string());
	}
}

double seconds_since(std::chrono::steady_clock::time_point from)
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
}

int run(const std::filesystem::path &materials, const std::filesystem::path &out, const Settings &s)
{
	std::filesystem::create_directories(out);
	const bake::Scene scene = make_district(s.side, s.rings);
	bake::Options options;
	options.probe_spacing = s.spacing;
	options.samples = s.places;
	options.probe_samples = s.probes;
	options.grid_hold = s.hold;
	options.grid_rounding = s.rounding;
	options.object_size = s.objects;
	const bake::Baked baked = bake::bake(scene, options);
	std::printf("%.0f m, %zu placements: %d x %d x %d points, baked in %.1f s\n", double(s.side), scene.placements.size(), baked.probes.nx, baked.probes.ny, baked.probes.nz, baked.seconds);

	// In the street that is looked along.
	const float street = -s.side / 2 + 30;
	std::vector<Mover> movers{{{street - 1.6f, 1, s.side / 2 - 22}, {0.7f, 0.7f, 0.7f}, 1}, {{street + 1.8f, 1, s.side / 2 - 27}, {0.6f, 0.12f, 0.08f}, 1},
		{{street, 1, s.side / 2 - 36}, {0.7f, 0.7f, 0.7f}, 1}};
	const bake::Tracer without(scene);
	for (Mover &m : movers) {
		const bake::Probe light = baked.probes.sample([&](vec3 from, vec3 d, float distance) { return without.blocked(from, d, distance); }, m.centre);
		for (std::size_t k = 0; k < 9; ++k) {
			m.light[k] = light.sky[k] * sky_strength + light.sun[k] * sun;
		}
	}
	bake::Scene whole = scene; // The truth has the movers in it.
	whole.meshes.push_back(ball_mesh(24));
	for (const Mover &m : movers) {
		whole.placements.push_back({int(whole.meshes.size() - 1), {{m.radius, 0, 0}, {0, m.radius, 0}, {0, 0, m.radius}, m.centre}, m.albedo});
	}

	// So that things get entities that were in use before, as in a game: their identity is then more than their number.
	std::vector<utils::Entity> used(8192);
	utils::EntityManager::get().create(used.size(), used.data());
	utils::EntityManager::get().destroy(used.size(), used.data());
	utils::EntityManager::get().advanceEpoch(); // Free again from here on, as no engine knows of them.
	const utils::Entity again = utils::EntityManager::get().create();
	if (again.getId() == utils::EntityManager::getIndex(again)) {
		throw std::runtime_error("entities are not used again: the table is not tried with such");
	}
	utils::EntityManager::get().destroy(again);

	filament::Engine *engine = filament::Engine::Builder().backend(filament::Engine::Backend::OPENGL).build();
	if (!engine) {
		throw std::runtime_error("Filament could not start");
	}
	struct Closing {
		filament::Engine *engine;
		~Closing() { filament::Engine::destroy(engine); }
	} closing{engine};
	engine->setAutomaticInstancingEnabled(true); // As a game would: the table is there for it.
	const auto file = [&](const char *name) {
		std::ifstream in(materials / name, std::ios::binary);
		return std::vector<char>{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	};
	const bake::LightGrid fitted = bake::light_grid(baked.probes, sun, sky_strength);
	MeshView view(*engine, scene, fitted, baked.objects, sun, sky_strength, movers, file);
	MeshView by_instances(*engine, scene, fitted, baked.objects, sun, sky_strength, movers, file, ObjectLights::Instances);
	std::size_t own = 0;
	for (const bake::Probe &o : baked.objects) {
		own += std::size_t(o.valid);
	}
	std::printf("the grid's texture: %.2f MB; %zu things with a light of their own, in a table of %.2f MB; %zu material instances\n", double(view.grid_bytes()) / 1e6, own, double(view.table_bytes()) / 1e6, view.materials());

	const bake::Tracer with(whole);
	bool good = true;
	for (const auto &[name, eye] : district_eyes(s.side)) {
		const auto from = std::chrono::steady_clock::now();
		const Reference reference = trace_picture(whole, sun, sky_strength, eye, s.width, s.height, s.paths);
		const Picture truth = sum(reference.direct, reference.bounced);
		std::printf("%s: path-traced in %.1f s\n", name, seconds_since(from));
		std::vector<char> mover(std::size_t(s.width) * std::size_t(s.height));
		std::size_t mover_pixels = 0;
		for (std::size_t i = 0; i < mover.size(); ++i) {
			const vec3 d = eye.through((float(i % std::size_t(s.width)) + 0.5f) / float(s.width) * 2 - 1, (float(i / std::size_t(s.width)) + 0.5f) / float(s.height) * 2 - 1,
				float(s.width) / float(s.height));
			const bake::Seen a = with.see(eye.from, d), b = without.see(eye.from, d);
			mover[i] = a.any && (!b.any || a.t < b.t - 1e-3f);
			mover_pixels += std::size_t(mover[i]);
		}
		MeshShot shot;
		shot.width = s.width;
		shot.height = s.height;
		shot.shadow_distance = s.side * 1.8f;
		const Picture grid = view.take_picture(eye, shot);
		shot.sun = false;
		const Picture grid_bounced = view.take_picture(eye, shot);
		const double apart = largest_difference(grid_bounced, by_instances.take_picture(eye, shot));
		shot.light = MeshLight::OneLight;
		const Picture ambient = view.take_picture(eye, shot);
		shot.light = MeshLight::Nothing;
		shot.sun = true;
		const Picture direct = view.take_picture(eye, shot);
		const vec3 level = best_level(direct, ambient, truth);
		shot.light = MeshLight::OneLight;
		shot.ambient = level;
		const Picture one_light = view.take_picture(eye, shot);
		Picture no_sun = direct;
		std::fill(no_sun.rgba.begin(), no_sun.rgba.end(), 0.0f);
		const vec3 bounced_level = best_level(no_sun, ambient, reference.bounced); // Its best for this picture.
		shot.ambient = bounced_level;
		shot.sun = false;
		const Picture one_bounced = view.take_picture(eye, shot);

		const Error e_direct = error_of(direct, reference.direct, mover), e_grid = error_of(grid, truth, mover), e_one = error_of(one_light, truth, mover);
		const Error b_grid = error_of(grid_bounced, reference.bounced, mover), b_one = error_of(one_bounced, reference.bounced, mover);
		std::printf("  error                      all      movers (%zu pixels)\n", mover_pixels);
		std::printf("  light grid                 %.4f   %.4f\n", e_grid.all, e_grid.movers);
		std::printf("  one ambient light          %.4f   %.4f   its best level %.2f %.2f %.2f\n", e_one.all, e_one.movers, double(level.x), double(level.y), double(level.z));
		std::printf("  the sun alone (shadow map) %.4f   %.4f\n", e_direct.all, e_direct.movers);
		std::printf("  bounced light: grid        %.4f   %.4f\n", b_grid.all, b_grid.movers);
		std::printf("  bounced light: ambient     %.4f   %.4f   its best level %.2f %.2f %.2f\n", b_one.all, b_one.movers, double(bounced_level.x), double(bounced_level.y), double(bounced_level.z));
		std::printf("  the table against a material instance a thing: at most %.4f apart\n", apart);
		if (own > 0 && view.materials() + own / 2 > by_instances.materials()) {
			std::printf("  FAILED: things with the table do not share material instances: they cannot be drawn in one call\n");
			good = false;
		}
		if (!(apart <= 1.0 / 255)) {
			std::printf("  FAILED: the table gives things another light than their own\n");
			good = false;
		}
		const std::string n = name;
		save(out / (n + "_reference.png"), truth, eye, scene.sky);
		save(out / (n + "_grid.png"), grid, eye, scene.sky);
		save(out / (n + "_one_light.png"), one_light, eye, scene.sky);
		save(out / (n + "_bounced_reference.png"), reference.bounced, eye, scene.sky);
		save(out / (n + "_bounced_grid.png"), grid_bounced, eye, scene.sky);
		save(out / (n + "_bounced_one_light.png"), one_bounced, eye, scene.sky);
		if (!(e_grid.all < e_one.all) || (mover_pixels > 0 && !(e_grid.movers < e_one.movers)) || !(b_grid.all < b_one.all) || (s.max_error > 0 && !(e_grid.all <= double(s.max_error)))) {
			std::printf("  FAILED: the grid is too far off\n");
			good = false;
		}
	}
	return good ? 0 : 1;
}

} // namespace

int main(int argc, char **argv)
{
	Settings s;
	bool good = argc >= 3 && argc % 2 == 1;
	for (int i = 3; good && i + 1 < argc; i += 2) {
		const std::string what = argv[i];
		const char *value = argv[i + 1];
		if (what == "--side") {
			s.side = float(std::atof(value));
		} else if (what == "--spacing") {
			s.spacing = float(std::atof(value));
		} else if (what == "--paths") {
			s.paths = std::atoi(value);
		} else if (what == "--places") {
			s.places = std::atoi(value);
		} else if (what == "--probes") {
			s.probes = std::atoi(value);
		} else if (what == "--hold") {
			s.hold = float(std::atof(value));
		} else if (what == "--rounding") {
			s.rounding = float(std::atof(value));
		} else if (what == "--objects") {
			s.objects = float(std::atof(value));
		} else if (what == "--rings") {
			s.rings = std::atoi(value);
		} else if (what == "--max-error") {
			s.max_error = float(std::atof(value));
		} else {
			good = what == "--size" && std::sscanf(value, "%dx%d", &s.width, &s.height) == 2;
		}
	}
	if (!good || s.side < 60 || s.rings < 2 || !(s.spacing > 0) || s.paths < 1 || s.places < 1 || s.probes < 1 || s.width < 1 || s.height < 1 || s.width > 8192 || s.height > 8192) {
		std::printf("district_pictures <materials folder> <out folder> [--side metres, 60 or more] [--spacing metres] [--size WxH] [--paths n] [--places n] [--probes n] [--hold x] [--objects x] [--rings n] [--max-error x]\n");
		return 2;
	}
	try {
		return run(argv[1], argv[2], s);
	} catch (const std::exception &e) {
		std::printf("%s\n", e.what());
		return 1;
	}
}
