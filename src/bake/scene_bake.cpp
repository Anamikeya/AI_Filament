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
	int object = -1; // The placement whose own light this is for; -1: the grid's.
};

constexpr int object_places = 64; // On a thing with a light of its own.

void place_on_object(const Mesh &mesh, const Transform &to_world, float facing, bool both, int object, std::vector<Place> &places)
{
	struct Corner {
		vec3 a, b, c, n;
	};
	std::vector<Corner> triangles;
	std::vector<double> until; // The area up to and with each.
	double area = 0;
	for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
		if (std::max({mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]}) >= mesh.positions.size()) {
			continue;
		}
		const vec3 a = to_world.point(mesh.positions[mesh.indices[i]]), b = to_world.point(mesh.positions[mesh.indices[i + 1]]),
				   c = to_world.point(mesh.positions[mesh.indices[i + 2]]);
		const vec3 n = cross(b - a, c - a) * facing;
		if (!(length(n) > 0)) {
			continue;
		}
		area += double(0.5f * length(n));
		triangles.push_back({a, b, c, normalize(n)});
		until.push_back(area);
	}
	if (triangles.empty()) {
		return;
	}
	Random random(std::uint64_t(object), 4);
	for (int k = 0; k < object_places; ++k) {
		const double here = area * (double(k) + double(random.unit())) / object_places;
		const auto t = std::min(std::size_t(std::upper_bound(until.begin(), until.end(), here) - until.begin()), triangles.size() - 1);
		const float root = std::sqrt(random.unit()), r2 = random.unit();
		const Corner &c = triangles[t];
		const float side = both && (k & 1) ? -1.0f : 1.0f;
		places.push_back({c.a * (1 - root) + c.b * (root * (1 - r2)) + c.c * (root * r2), c.n * side, float(area / object_places), object});
	}
}

// Which placements are small enough for a light of their own.
std::vector<char> own_light(const Scene &scene, float largest)
{
	std::vector<char> own(scene.placements.size(), 0);
	for (std::size_t i = 0; i < own.size(); ++i) {
		const Placement &p = scene.placements[i];
		if (!(largest > 0) || p.mesh < 0 || std::size_t(p.mesh) >= scene.meshes.size() || scene.meshes[std::size_t(p.mesh)].positions.empty()) {
			continue;
		}
		vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
		for (const vec3 &v : scene.meshes[std::size_t(p.mesh)].positions) {
			const vec3 at = p.to_world.point(v);
			lo = {std::min(lo.x, at.x), std::min(lo.y, at.y), std::min(lo.z, at.z)};
			hi = {std::max(hi.x, at.x), std::max(hi.y, at.y), std::max(hi.z, at.z)};
		}
		const vec3 size = hi - lo;
		own[i] = std::max({size.x, size.y, size.z}) <= largest;
	}
	return own;
}

// The harmonics that give the light at some places back best, by the way each faces. The finer a band, the more it is
// held to nothing: what faces one way only says little of the others.
class ObjectFit {
public:
	void add(vec3 normal)
	{
		std::array<float, 9> p;
		polynomial(normal, p.data());
		facing_.push_back(p);
		for (std::size_t i = 0; i < 9; ++i) {
			for (std::size_t j = 0; j < 9; ++j) {
				a_[i][j] += double(p[i]) * double(p[j]);
			}
		}
	}
	Harmonics solve(const std::vector<vec3> &light) const
	{
		Harmonics out{};
		const auto count = double(facing_.size());
		if (facing_.empty()) {
			return out;
		}
		double m[9][12]{};
		for (std::size_t i = 0; i < 9; ++i) {
			for (std::size_t j = 0; j < 9; ++j) {
				m[i][j] = a_[i][j] / count;
			}
			m[i][i] += i == 0 ? 1e-6 : i < 4 ? 1e-3 : 5e-3;
			for (std::size_t s = 0; s < facing_.size(); ++s) {
				const double w = double(facing_[s][i]) / count;
				m[i][9] += w * double(light[s].x), m[i][10] += w * double(light[s].y), m[i][11] += w * double(light[s].z);
			}
		}
		for (std::size_t c = 0; c < 9; ++c) { // Symmetric and positive: no need to look for a pivot.
			for (std::size_t r = 0; r < 9; ++r) {
				if (r == c) {
					continue;
				}
				const double f = m[r][c] / m[c][c];
				for (std::size_t k = c; k < 12; ++k) {
					m[r][k] -= f * m[c][k];
				}
			}
		}
		for (std::size_t i = 0; i < 9; ++i) {
			out[i] = {float(m[i][9] / m[i][i]), float(m[i][10] / m[i][i]), float(m[i][11] / m[i][i])};
		}
		return out;
	}

private:
	double a_[9][9]{};
	std::vector<std::array<float, 9>> facing_;
};

// Places spread over every triangle, about `across` to a metre each way; small triangles take turns, so that many of them
// together still have the places their area asks for. Always the same for the same scene.
// The placements in `own` get `object_places` each, spread evenly over their area.
std::vector<Place> places_on(const Scene &scene, float across, const std::vector<char> &own)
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
		const auto index = std::size_t(&p - scene.placements.data());
		if (own[index]) {
			triangle += mesh.indices.size() / 3;
			place_on_object(mesh, p.to_world, facing, both, int(index), places);
			continue;
		}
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

float falls_on(const Lamp &lamp, vec3 point)
{
	const vec3 to = lamp.at - point;
	const float square = dot(to, to), part = square / (lamp.reach * lamp.reach), smooth = std::max(1 - part * part, 0.0f);
	float falls = smooth * smooth / std::max(square, 1e-4f);
	if (lamp.outer > 0) {
		constexpr float least = 0.5f * pi / 180;
		const float outer = std::clamp(lamp.outer, least, pi / 2), end = std::cos(outer), begin = std::cos(std::min(std::max(lamp.inner, least), outer));
		const float in = std::clamp((dot(lamp.axis, normalize(to)) * -1 - end) / std::max(begin - end, 1.0f / 1024), 0.0f, 1.0f);
		falls *= in * in;
	}
	return falls;
}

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
	for (const Lamp &lamp : scene.lamps) {
		mix(lamp.at), mix(lamp.reach), mix(lamp.axis), mix(lamp.inner), mix(lamp.outer), mix(lamp.size), mix(lamp.direct);
	}
	return std::size_t(h);
}

Baked bake(const Scene &scene, const Options &options, const std::atomic<bool> *cancel, std::atomic<float> *progress)
{
	const auto start = std::chrono::steady_clock::now();
	const int threads = options.threads > 0 ? options.threads : std::max(1, int(std::thread::hardware_concurrency()) - 1);
	Baked out;
	out.fingerprint = fingerprint(scene, options);
	if (scene.lamps.size() > std::size_t(max_lamps)) {
		throw std::runtime_error("the scene has more lamps than can be baked");
	}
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
	const std::vector<Lamp> &lamps = scene.lamps;
	const std::size_t steps = suns.size(), layers = 1 + steps + lamps.size(); // The sky, the sun's places, the lamps.
	const auto layer_of = [steps](const Light &l, std::size_t layer) { return layer == 0 ? l.sky : layer <= steps ? l.sun[layer - 1] : l.lamps[layer - 1 - steps]; };

	const std::vector<char> own = own_light(scene, options.object_size * grid.spacing);
	const std::vector<Place> places = places_on(scene, 4 / grid.spacing, own);
	// Each place holds a colour a layer: 2 GB of them is where this stops.
	if (places.size() * layers > 170'000'000) {
		throw std::runtime_error("the scene has too many places to light: use a larger probe spacing, fewer sun heights, or a smaller object_size where small things are many");
	}
	std::vector<vec3> sky(places.size());
	std::vector<std::vector<vec3>> sun(steps, std::vector<vec3>(places.size()));
	std::vector<std::vector<vec3>> by_lamp(lamps.size(), std::vector<vec3>(places.size()));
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

	// A thing's own light is made of many places: a quarter of the paths each is enough.
	const int place_side = std::max(square_root(options.samples), 1), object_side = std::max(place_side / 2, 1);
	const bool places_done = parallel(int(places.size()), threads, cancel, [&](int i) {
		const Place &place = places[std::size_t(i)];
		const vec3 from = place.at + place.normal * surface_offset;
		Random random(std::uint64_t(i), 1);
		std::uint64_t rays = 0;
		double sum[3 * (1 + max_sun_steps + max_lamps)]{};
		int backs = 0;
		const int side = place.object < 0 ? place_side : object_side;
		for (int s = 0; s < side * side; ++s) {
			const float r1 = (float(s % side) + random.unit()) / float(side), r2 = (float(s / side) + random.unit()) / float(side);
			bool back = false;
			Light l = incoming(world, suns, from, cosine_direction(place.normal, r1, r2), options.bounces, random, rays, &back, lamps);
			backs += back;
			for (std::size_t lamp = 0; lamp < lamps.size(); ++lamp) {
				if (lamps[lamp].direct) {
					l.lamps[lamp] += vec3{1, 1, 1} * (straight_from(world, lamps[lamp], from, place.normal, random, rays) / pi);
				}
			}
			for (std::size_t layer = 0; layer < layers; ++layer) {
				const vec3 light = layer_of(l, layer);
				sum[layer * 3] += double(light.x), sum[layer * 3 + 1] += double(light.y), sum[layer * 3 + 2] += double(light.z);
			}
		}
		// A place that mostly sees the backs of things is under or inside something: it has no light of its own.
		if (backs * 2 <= side * side) {
			const double k = 1.0 / (side * side);
			for (std::size_t layer = 0; layer < layers; ++layer) {
				(layer == 0 ? sky : layer <= steps ? sun[layer - 1] : by_lamp[layer - 1 - steps])[std::size_t(i)] = {float(sum[layer * 3] * k), float(sum[layer * 3 + 1] * k), float(sum[layer * 3 + 2] * k)};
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
	out.lamps.resize(lamps.size());
	for (LampLight &lamp : out.lamps) {
		lamp.probes.resize(grid.probes.size());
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
			const Light l = incoming(world, suns, from, d, options.bounces, random, rays, &back, lamps);
			backs += back;
			float p[9];
			polynomial(d, p);
			for (std::size_t k = 0; k < 9; ++k) {
				const float w = p[k] * to_irradiance[k] * 4 * pi / float(probe_side * probe_side);
				probe.sky[k] += l.sky * w;
				for (std::size_t s2 = 0; s2 < steps; ++s2) {
					probe_sun[s2][k] += l.sun[s2] * w;
				}
				for (std::size_t lamp = 0; lamp < lamps.size(); ++lamp) {
					out.lamps[lamp].probes[std::size_t(i)][k] += l.lamps[lamp] * w;
				}
			}
			for (std::size_t lamp = 0; lamp < lamps.size(); ++lamp) {
				if (lamps[lamp].direct) { // All of it from one direction.
					const vec3 towards = normalize(lamps[lamp].at - from);
					const float falls = straight_from(world, lamps[lamp], from, towards, random, rays) / float(probe_side * probe_side);
					polynomial(towards, p);
					for (std::size_t k = 0; k < 9; ++k) {
						out.lamps[lamp].probes[std::size_t(i)][k] += vec3{1, 1, 1} * (falls * p[k] * to_irradiance[k]);
					}
				}
			}
		}
		// A probe inside something sees backs all round; one behind a single sheet sees them on one side at most.
		probe.valid = backs * 2 <= probe_side * probe_side;
		if (!probe.valid) {
			probe.sky = {};
			probe_sun = {};
			for (LampLight &lamp : out.lamps) {
				lamp.probes[std::size_t(i)] = {};
			}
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
		if (options.object_size > 0) {
			out.objects.assign(scene.placements.size(), {});
			if (steps > 1) {
				out.object_sun_steps.assign(steps, std::vector<Harmonics>(out.objects.size()));
			}
			for (LampLight &lamp : out.lamps) {
				lamp.objects.resize(scene.placements.size());
			}
			std::vector<vec3> light;
			for (std::size_t from = 0; from < places.size();) {
				std::size_t to = from + 1;
				if (places[from].object >= 0) {
					const auto object = std::size_t(places[from].object);
					ObjectFit fit;
					for (to = from; to < places.size() && places[to].object == places[from].object; ++to) {
						if (lit[to]) {
							fit.add(places[to].normal);
						}
					}
					const auto solve = [&](const std::vector<vec3> &layer) {
						light.clear();
						for (std::size_t i = from; i < to; ++i) {
							if (lit[i]) {
								light.push_back(layer[i]);
							}
						}
						return fit.solve(light);
					};
					// One with no place in the open, buried but for a tip, is left to the grid.
					out.objects[object].valid = std::find(lit.begin() + std::ptrdiff_t(from), lit.begin() + std::ptrdiff_t(to), char(1)) != lit.begin() + std::ptrdiff_t(to);
					out.objects[object].sky = solve(sky);
					for (std::size_t lamp = 0; lamp < lamps.size(); ++lamp) {
						out.lamps[lamp].objects[object] = solve(by_lamp[lamp]);
					}
					if (steps == 1) {
						out.objects[object].sun = solve(sun[0]);
					} else {
						for (std::size_t s = 0; s < steps; ++s) {
							out.object_sun_steps[s][object] = solve(sun[s]);
						}
					}
				}
				from = to;
			}
		}
		// The light on the surfaces, for the layers to be fitted now.
		const auto surfaces = [&](const std::vector<vec3> &sun_layer) {
			std::vector<SurfaceLight> light;
			for (std::size_t i = 0; i < places.size(); ++i) {
				if (lit[i] && places[i].object < 0) {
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
		// Each lamp's fit in the sun's place, with no sky. A lamp lights one room brightly and leaves the one behind a thin wall
		// dark; with the sun's weights that darkness counted for so much that the lit wall went dark at its ends. Tried on the
		// home (home.h): the error of its pictures falls with this number and hardly any more from 10 on.
		constexpr double lamp_dark = 10;
		const std::vector<Probe> as_seen = grid.probes, as_fitted = grid.fitted;
		for (std::size_t lamp = 0; lamp < lamps.size() && out.finished; ++lamp) {
			std::vector<SurfaceLight> light = surfaces(by_lamp[lamp]);
			for (SurfaceLight &s : light) {
				s.sky = {};
			}
			for (std::size_t i = 0; i < grid.probes.size(); ++i) {
				grid.probes[i].sky = {};
				grid.probes[i].sun = out.lamps[lamp].probes[i];
			}
			out.finished = make_pixel_grid(light, options, grid, threads, cancel, true, lamp_dark);
			for (const Probe &p : grid.fitted) {
				out.lamps[lamp].fitted.push_back(p.sun);
			}
		}
		grid.probes = as_seen;
		grid.fitted = as_fitted;
	}
	out.rays = all_rays;
	out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	return out;
}

} // namespace aif::bake
