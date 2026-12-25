// The bake of a scene of meshes: probes, and their fit to the light traced on the surfaces themselves. No lightmap.
#include "bake/scene.h"

#include "bake/light_grid.h"
#include "bake/parts.h"
#include "bake/paths.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <thread>

namespace aif::bake {

namespace {

// A place on a triangle where the light is traced.
struct Place {
	vec3 at, normal;
	float area = 0;
};

// Places spread over every triangle, about `across` to a metre each way; small triangles take turns, so that many of them
// together still have the places their area asks for. Always the same for the same scene.
std::vector<Place> places_on(const Scene &scene, float across)
{
	std::vector<Place> places;
	const float density = across * across;
	std::vector<char> is_closed;
	for (const Mesh &mesh : scene.meshes) {
		is_closed.push_back(closed(mesh));
	}
	std::uint64_t triangle = 0;
	for (const Placement &p : scene.placements) {
		if (p.mesh < 0 || std::size_t(p.mesh) >= scene.meshes.size()) {
			continue;
		}
		const Mesh &mesh = scene.meshes[std::size_t(p.mesh)];
		// A mirrored placement turns the corners' order round: the front is still the mesh's own.
		const float facing = dot(p.to_world.x, cross(p.to_world.y, p.to_world.z)) < 0 ? -1.0f : 1.0f;
		const bool both = p.two_sided && !is_closed[std::size_t(p.mesh)];
		for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3, ++triangle) {
			if (std::max({mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]}) >= mesh.positions.size()) {
				continue;
			}
			const vec3 a = p.to_world.point(mesh.positions[mesh.indices[i]]), b = p.to_world.point(mesh.positions[mesh.indices[i + 1]]),
					   c = p.to_world.point(mesh.positions[mesh.indices[i + 2]]);
			const vec3 n = cross(b - a, c - a) * facing;
			const float area = 0.5f * length(n);
			if (!(area > 1e-12f)) {
				continue;
			}
			Random random(triangle, 3);
			const float wanted = area * density;
			if (wanted < 1 && random.unit() >= wanted) {
				continue;
			}
			const int side = std::max(int(std::ceil(std::sqrt(wanted))), 1);
			for (int s = 0; s < side * side; ++s) {
				const float r1 = (float(s % side) + random.unit()) / float(side), r2 = (float(s / side) + random.unit()) / float(side);
				const float root = std::sqrt(r1);
				// A small triangle that had its turn stands for all the area a place has.
				const Place place{a * (1 - root) + b * (root * (1 - r2)) + c * (root * r2), n * (0.5f / area), wanted < 1 ? 1 / density : area / float(side * side)};
				places.push_back(place);
				if (both) {
					places.push_back({place.at, place.normal * -1.0f, place.area});
				}
			}
		}
	}
	return places;
}

} // namespace

std::size_t fingerprint(const Scene &scene, const Options &options)
{
	std::uint64_t h = 1469598103934665603ull;
	const auto mix = [&h](const auto &value) {
		const auto *p = reinterpret_cast<const unsigned char *>(&value);
		for (std::size_t i = 0; i < sizeof value; ++i) {
			h = (h ^ p[i]) * 1099511628211ull;
		}
	};
	for (const Mesh &mesh : scene.meshes) {
		mix(mesh.positions.size());
		for (const vec3 &v : mesh.positions) {
			mix(v);
		}
		mix(mesh.indices.size());
		for (const std::uint32_t i : mesh.indices) {
			mix(i);
		}
	}
	for (const Placement &p : scene.placements) {
		mix(p.mesh);
		mix(p.to_world.x), mix(p.to_world.y), mix(p.to_world.z), mix(p.to_world.origin);
		mix(p.albedo);
		mix(p.two_sided);
	}
	// What a room's fingerprint holds of its sun, sky and options, by way of a room with no boxes.
	Room rest;
	rest.sun_direction = scene.sun_direction;
	rest.sun_arc = scene.sun_arc;
	rest.sky = scene.sky;
	mix(fingerprint(rest, options));
	return std::size_t(h);
}

Baked bake(const Scene &scene, const Options &options, const std::atomic<bool> *cancel, std::atomic<float> *progress)
{
	const auto start = std::chrono::steady_clock::now();
	const int threads = options.threads > 0 ? options.threads : std::max(1, int(std::thread::hardware_concurrency()) - 1);
	Baked out;
	out.fingerprint = fingerprint(scene, options);
	const Tracer world(scene);
	std::atomic<std::uint64_t> all_rays{0};

	ProbeGrid &grid = out.probes;
	if (world.empty()) {
		grid.spacing = std::max(options.probe_spacing, 0.05f);
		grid.nx = grid.ny = grid.nz = 1; // The open sky.
		grid.probes.resize(1);
	} else {
		vec3 lo, hi;
		world.bounds(lo, hi);
		lay_grid(lo, hi, options, grid);
	}
	const float arc = scene.sun_arc >= 0 ? scene.sun_arc : sun_azimuth(scene.sun_direction);
	const Suns suns = sun_places(arc, scene.sun_direction, options, out);
	const std::size_t steps = suns.size();

	const std::vector<Place> places = places_on(scene, 4 / grid.spacing);
	// Each place holds a colour a layer: 2 GB of them is where this stops.
	if (places.size() * (steps + 1) > 170'000'000) {
		throw std::runtime_error("the scene has too many places to light: use a larger probe spacing or fewer sun heights");
	}
	std::vector<vec3> sky(places.size());
	std::vector<std::vector<vec3>> sun(steps, std::vector<vec3>(places.size()));
	std::vector<char> lit(places.size(), 0);

	const int total = int(places.size() + grid.probes.size());
	std::atomic<int> done{0};
	const auto step = [&](std::uint64_t rays) {
		all_rays += rays;
		const int n = ++done;
		if (progress) {
			progress->store(float(n) / float(std::max(total, 1)));
		}
	};

	const int side = std::max(square_root(options.samples), 1);
	const bool places_done = parallel(int(places.size()), threads, cancel, [&](int i) {
		const Place &place = places[std::size_t(i)];
		const vec3 from = place.at + place.normal * surface_offset;
		Random random(std::uint64_t(i), 1);
		std::uint64_t rays = 0;
		double sum[3 + 3 * max_sun_steps]{};
		int backs = 0;
		for (int s = 0; s < side * side; ++s) {
			const float r1 = (float(s % side) + random.unit()) / float(side), r2 = (float(s / side) + random.unit()) / float(side);
			bool back = false;
			const Light l = incoming(world, suns, from, cosine_direction(place.normal, r1, r2), options.bounces, random, rays, &back);
			backs += back;
			for (std::size_t layer = 0; layer <= steps; ++layer) {
				const vec3 light = layer == 0 ? l.sky : l.sun[layer - 1];
				sum[layer * 3] += double(light.x), sum[layer * 3 + 1] += double(light.y), sum[layer * 3 + 2] += double(light.z);
			}
		}
		// A place that mostly sees the backs of things is under or inside something: it has no light of its own.
		if (backs * 2 <= side * side) {
			const double k = 1.0 / (side * side);
			for (std::size_t layer = 0; layer <= steps; ++layer) {
				(layer == 0 ? sky : sun[layer - 1])[std::size_t(i)] = {float(sum[layer * 3] * k), float(sum[layer * 3 + 1] * k), float(sum[layer * 3 + 2] * k)};
			}
			lit[std::size_t(i)] = 1;
		}
		step(rays);
	});
	if (!places_done) {
		return out;
	}

	if (steps > 1) {
		grid.sun_steps.assign(steps, std::vector<Harmonics>(grid.probes.size()));
	}
	const int probe_side = square_root(options.probe_samples);
	const bool probes_done = parallel(int(grid.probes.size()), threads, cancel, [&](int i) {
		Probe &probe = grid.probes[std::size_t(i)];
		const vec3 from = grid.position(i % grid.nx, i / grid.nx % grid.ny, i / grid.nx / grid.ny);
		std::uint64_t rays = 0;
		Random random(std::uint64_t(i), 2);
		std::array<Harmonics, max_sun_steps> probe_sun{};
		int backs = 0;
		for (int s = 0; s < probe_side * probe_side; ++s) {
			const float z = 1 - 2 * (float(s % probe_side) + random.unit()) / float(probe_side);
			const float a = 2 * pi * (float(s / probe_side) + random.unit()) / float(probe_side);
			const float r = std::sqrt(std::max(0.0f, 1 - z * z));
			const vec3 d{r * std::cos(a), z, r * std::sin(a)};
			bool back = false;
			const Light l = incoming(world, suns, from, d, options.bounces, random, rays, &back);
			backs += back;
			float p[9];
			polynomial(d, p);
			for (std::size_t k = 0; k < 9; ++k) {
				const float w = p[k] * to_irradiance[k] * 4 * pi / float(probe_side * probe_side);
				probe.sky[k] += l.sky * w;
				for (std::size_t s2 = 0; s2 < steps; ++s2) {
					probe_sun[s2][k] += l.sun[s2] * w;
				}
			}
		}
		// A probe inside something sees backs all round; one behind a single sheet sees them on one side at most.
		probe.valid = backs * 2 <= probe_side * probe_side;
		if (!probe.valid) {
			probe.sky = {};
			probe_sun = {};
		}
		if (steps == 1) {
			probe.sun = probe_sun[0];
		} else {
			for (std::size_t s2 = 0; s2 < steps; ++s2) {
				grid.sun_steps[s2][std::size_t(i)] = probe_sun[s2];
			}
		}
		step(rays);
	});
	if (probes_done) {
		// The light on the surfaces, for the layers to be fitted now.
		const auto surfaces = [&](const std::vector<vec3> &sun_layer) {
			std::vector<SurfaceLight> light;
			for (std::size_t i = 0; i < places.size(); ++i) {
				if (lit[i]) {
					light.push_back({places[i].at, places[i].normal, places[i].area, sky[i], sun_layer[i]});
				}
			}
			return light;
		};
		if (steps == 1) {
			out.finished = make_pixel_grid(surfaces(sun[0]), options, grid, threads, cancel);
		} else {
			// As for a room: the sky's fit with the sun's light averaged over the day, then each height's own.
			std::vector<vec3> mean(places.size());
			std::vector<Harmonics> probe_mean(grid.probes.size());
			for (std::size_t s = 0; s < steps; ++s) {
				for (std::size_t i = 0; i < mean.size(); ++i) {
					mean[i] += sun[s][i] * (1.0f / float(steps));
				}
				for (std::size_t i = 0; i < probe_mean.size(); ++i) {
					for (std::size_t k = 0; k < 9; ++k) {
						probe_mean[i][k] += grid.sun_steps[s][i][k] * (1.0f / float(steps));
					}
				}
			}
			const auto take = [&](const std::vector<Harmonics> &probe_layer) {
				for (std::size_t i = 0; i < grid.probes.size(); ++i) {
					grid.probes[i].sun = probe_layer[i];
				}
			};
			take(probe_mean);
			bool whole = make_pixel_grid(surfaces(mean), options, grid, threads, cancel);
			const std::vector<Probe> sky_fit = grid.fitted;
			grid.fitted_sun_steps.assign(steps, std::vector<Harmonics>(grid.probes.size()));
			for (std::size_t s = 0; s < steps && whole; ++s) {
				take(grid.sun_steps[s]);
				whole = make_pixel_grid(surfaces(sun[s]), options, grid, threads, cancel, true);
				for (std::size_t i = 0; i < grid.probes.size(); ++i) {
					grid.fitted_sun_steps[s][i] = grid.fitted[i].sun;
				}
			}
			grid.fitted = sky_fit;
			out.lightmap.sun_steps.assign(steps, {}); // No lightmap: its layers are empty, one a height.
			set_sun(out, scene.sun_direction);
			out.finished = whole;
		}
	}
	out.rays = all_rays;
	out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	return out;
}

} // namespace aif::bake
