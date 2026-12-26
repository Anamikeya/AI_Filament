// The home (home.h) by daylight and by each lamp, drawn by Filament in both ways a lamp's light can be had, and held against
// path-traced pictures of the same views. No window.
//   home_pictures <materials folder> <out folder> [--spacing metres] [--size WxH] [--paths n] [--places n] [--probes n]
//     [--max-error x]
// "baked": all of a lamp's light from the grid. "live": what bounces from the grid, what comes straight drawn in real time
// with shadow maps. Errors are root mean squares in display values, 0 to 1, without
// most of the noise of the path-traced pictures. Exit 1 when either is further off than
// --max-error in any picture.
#include "cooked_home.h"
#include "mesh_view.h"

#include <rimgui/rt/image.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace aif;
using rimgui::rt::vec3;

namespace {

struct Settings {
	float spacing = home_options().probe_spacing, max_error = 0;
	int width = 480, height = 270, paths = 49, places = home_options().samples, probes = home_options().probe_samples; // Two minutes.
};

struct Truth {
	Picture one, other; // The same view traced twice.
	Picture whole() const
	{
		Picture p = one;
		for (std::size_t i = 0; i < p.rgba.size(); ++i) {
			p.rgba[i] = (one.rgba[i] + other.rgba[i]) * 0.5f;
		}
		return p;
	}
};

// Without what the truth's own noise adds: the errors against its two halves are multiplied, and noise that has nothing to do
// with each other goes out on average, but for a little that the tone curve makes of it.
double error_of(const Picture &a, const Truth &truth)
{
	double squares = 0;
	std::size_t count = 0;
	for (std::size_t i = 0; i < a.rgba.size(); i += 4) {
		if (truth.one.rgba[i + 3] < 0.999f || truth.other.rgba[i + 3] < 0.999f) {
			continue;
		}
		for (std::size_t c = 0; c < 3; ++c) {
			const auto off = [&](const Picture &half) { return double(shown(a.rgba[i + c] * home_exposure)) - double(shown(half.rgba[i + c] * home_exposure)); };
			squares += off(truth.one) * off(truth.other);
		}
		count += 3;
	}
	return std::sqrt(std::max(squares, 0.0) / double(std::max<std::size_t>(count, 1)));
}

void save(const std::filesystem::path &file, const Picture &p, vec3 sky)
{
	const float behind[3]{sky.x, sky.y, sky.z};
	std::vector<unsigned char> out(p.rgba.size(), 255);
	for (std::size_t i = 0; i < p.rgba.size(); ++i) {
		if (i % 4 < 3) {
			out[i] = static_cast<unsigned char>(std::lround(shown((p.rgba[i] + behind[i % 4] * (1 - p.rgba[i / 4 * 4 + 3])) * home_exposure) * 255));
		}
	}
	if (!rimgui::rt::write_png_bottom_up(file.string().c_str(), p.width, p.height, out.data())) {
		throw std::runtime_error("cannot write " + file.string());
	}
}

int run(const std::filesystem::path &materials, const std::filesystem::path &out, const Settings &s)
{
	std::filesystem::create_directories(out);
	bake::Options options = home_options();
	options.probe_spacing = s.spacing;
	options.samples = s.places;
	options.probe_samples = s.probes;
	const auto begun = std::chrono::steady_clock::now();
	const bake::Scene scene = make_home();
	const CookedHome home = cook_home(options);
	const bake::LightGrid &shape = home.layers.shape;
	std::printf("%zu placements, %zu with a light of their own; %d x %d x %d probes, baked in %.1f s\n", scene.placements.size(), home.layers.own.size(), shape.nx, shape.ny, shape.nz,
		std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count());

	filament::Engine *engine = filament::Engine::Builder().backend(filament::Engine::Backend::OPENGL).build();
	if (!engine) {
		throw std::runtime_error("Filament could not start");
	}
	struct Closing {
		filament::Engine *engine;
		~Closing() { filament::Engine::destroy(engine); }
	} closing{engine};
	engine->setAutomaticInstancingEnabled(true);
	const auto file = [&](const char *name) {
		std::ifstream in(materials / name, std::ios::binary);
		return std::vector<char>{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	};
	bake::LightGrid grid;
	std::vector<bake::Harmonics> objects;
	home.light(home_moments()[0].light, true, grid, objects);
	MeshView view(*engine, scene, grid, home.objects(scene.placements.size()), home_sun, 1, {}, file);

	bool good = true;
	std::printf("%-8s %-8s %8s %8s %8s\n", "light", "view", "baked", "live", "bounced");
	for (const auto &[name, eye] : home_eyes()) {
		const auto from = std::chrono::steady_clock::now();
		const TracedLayers traced = trace_layers(scene, eye, s.width, s.height, s.paths), again = trace_layers(scene, eye, s.width, s.height, s.paths, 8);
		std::printf("%s: path-traced in %.1f s\n", name, std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count());
		for (const HomeMoment &m : home_moments()) {
			const std::vector<vec3> shine(m.light.lamps.begin(), m.light.lamps.end());
			std::vector<LiveLamp> live;
			for (std::size_t l = 0; l < shine.size(); ++l) {
				if (shine[l].x > 0) {
					live.push_back({scene.lamps[l], shine[l], true, 1024});
				}
			}
			const Truth truth{traced.mix(m.light.sun, m.light.sky, shine), again.mix(m.light.sun, m.light.sky, shine)};
			const Truth bounced{traced.mix(m.light.sun, m.light.sky, shine, true), again.mix(m.light.sun, m.light.sky, shine, true)};
			const auto use = [&](bool whole_lamps) {
				home.light(m.light, whole_lamps, grid, objects);
				view.set_light(grid, objects);
			};
			MeshShot shot;
			shot.width = s.width;
			shot.height = s.height;
			shot.shadow_distance = 20;
			shot.sun = m.light.sun.x > 0;
			use(true);
			const Picture from_grid = view.take_picture(eye, shot);
			use(false);
			view.set_lamps(live);
			const Picture in_real_time = view.take_picture(eye, shot);
			view.set_lamps({});
			shot.sun = false;
			const Picture only_bounced = view.take_picture(eye, shot);
			const double a = error_of(from_grid, truth), b = error_of(in_real_time, truth), c = error_of(only_bounced, bounced);
			const bool enough = !(s.max_error > 0) || std::max(a, b) <= double(s.max_error);
			std::printf("%-8s %-8s %8.4f %8.4f %8.4f%s\n", m.name, name, a, b, c, enough ? "" : "  FAILED: too far off");
			good = good && enough;
			const std::string n = std::string(m.name) + "_" + name;
			const vec3 sky = scene.sky.horizon * m.light.sky;
			save(out / (n + "_reference.png"), truth.whole(), sky);
			save(out / (n + "_baked.png"), from_grid, sky);
			save(out / (n + "_live.png"), in_real_time, sky);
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
		if (what == "--spacing") {
			s.spacing = float(std::atof(value));
		} else if (what == "--paths") {
			s.paths = std::atoi(value);
		} else if (what == "--places") {
			s.places = std::atoi(value);
		} else if (what == "--probes") {
			s.probes = std::atoi(value);
		} else if (what == "--max-error") {
			s.max_error = float(std::atof(value));
		} else {
			good = what == "--size" && std::sscanf(value, "%dx%d", &s.width, &s.height) == 2;
		}
	}
	if (!good || !(s.spacing > 0) || s.paths < 1 || s.places < 4 || s.probes < 1 || s.width < 1 || s.height < 1 || s.width > 8192 || s.height > 8192) {
		std::printf("home_pictures <materials folder> <out folder> [--spacing metres] [--size WxH] [--paths n] [--places n] [--probes n] [--max-error x]\n");
		return 2;
	}
	try {
		return run(argv[1], argv[2], s);
	} catch (const std::exception &e) {
		std::printf("%s\n", e.what());
		return 1;
	}
}
