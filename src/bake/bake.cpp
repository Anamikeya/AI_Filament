#include "bake/bake.h"

#include "bake/light_grid.h"
#include "bake/parts.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <stdexcept>
#include <thread>

namespace aif::bake {

using rimgui::rt::cross;
using rimgui::rt::dot;
using rimgui::rt::length;
using rimgui::rt::normalize;
using rimgui::rt::pi;

namespace {

constexpr float surface_offset = 1e-3f; // Rays start this far off a surface, in metres.

using Suns = std::vector<vec3>;                 // Towards the sun, for each of its places baked.
using Layers = std::vector<std::vector<vec3> *>; // Of a lightmap.

// PCG32 (O'Neill 2014), one stream a texel, so the result does not depend on which thread got it.
struct Random {
	std::uint64_t state = 0, increment = 1;
	Random(std::uint64_t seed, std::uint64_t stream) : increment(stream << 1 | 1)
	{
		next();
		state += seed;
		next();
	}
	std::uint32_t next()
	{
		const std::uint64_t old = state;
		state = old * 6364136223846793005ull + increment;
		const auto shifted = std::uint32_t(((old >> 18) ^ old) >> 27);
		const auto turn = std::uint32_t(old >> 59);
		return shifted >> turn | shifted << ((32 - turn) & 31);
	}
	float unit() { return float(next() >> 8) * (1.0f / 16777216.0f); }
};

struct Hit {
	float t = 1e30f;
	int box = -1; // -1 with `any`: the ray started inside a box.
	vec3 normal;
	bool any = false;
};

// The span of a ray inside a box, and the axis it enters by.
bool slab(const Box &b, vec3 o, vec3 inverse, float &enter, float &leave, int &axis)
{
	const float x0 = (b.lo.x - o.x) * inverse.x, x1 = (b.hi.x - o.x) * inverse.x;
	const float y0 = (b.lo.y - o.y) * inverse.y, y1 = (b.hi.y - o.y) * inverse.y;
	const float z0 = (b.lo.z - o.z) * inverse.z, z1 = (b.hi.z - o.z) * inverse.z;
	const float ex = std::min(x0, x1), ey = std::min(y0, y1), ez = std::min(z0, z1);
	enter = ex;
	axis = 0;
	if (ey > enter) enter = ey, axis = 1;
	if (ez > enter) enter = ez, axis = 2;
	leave = std::min({std::max(x0, x1), std::max(y0, y1), std::max(z0, z1)});
	return enter < leave && leave > 0;
}

vec3 inverse_of(vec3 d)
{
	const auto one = [](float v) { return 1.0f / (std::fabs(v) > 1e-9f ? v : (v < 0 ? -1e-9f : 1e-9f)); };
	return {one(d.x), one(d.y), one(d.z)};
}

Hit trace(const Room &room, vec3 o, vec3 d)
{
	Hit hit;
	const vec3 inverse = inverse_of(d);
	for (std::size_t i = 0; i < room.boxes.size(); ++i) {
		float enter, leave;
		int axis;
		if (!slab(room.boxes[i], o, inverse, enter, leave, axis)) {
			continue;
		}
		if (enter <= 0) { // Inside a box: no light there.
			hit.any = true;
			hit.box = -1;
			hit.t = 0;
			return hit;
		}
		if (enter < hit.t) {
			hit.any = true;
			hit.t = enter;
			hit.box = int(i);
			hit.normal = axis == 0 ? vec3{d.x > 0 ? -1.0f : 1.0f, 0, 0} : axis == 1 ? vec3{0, d.y > 0 ? -1.0f : 1.0f, 0} : vec3{0, 0, d.z > 0 ? -1.0f : 1.0f};
		}
	}
	return hit;
}

void basis(vec3 n, vec3 &t, vec3 &b) // Duff et al. 2017
{
	const float sign = std::copysign(1.0f, n.z), a = -1 / (sign + n.z), c = n.x * n.y * a;
	t = {1 + sign * n.x * n.x * a, sign * c, -sign * n.x};
	b = {c, sign + n.y * n.y * a, -n.y};
}

vec3 cosine_direction(vec3 n, float r1, float r2)
{
	vec3 t, b;
	basis(n, t, b);
	const float r = std::sqrt(r1), a = 2 * pi * r2;
	return normalize(t * (r * std::cos(a)) + b * (r * std::sin(a)) + n * std::sqrt(std::max(0.0f, 1 - r1)));
}

struct Light {
	vec3 sky{0, 0, 0};
	std::array<vec3, max_sun_steps> sun{}; // One for each place of the sun.
};

// The radiance arriving at a point along `d`, by layer. One path serves every place of the sun: only the rays towards
// the sun are its own.
Light incoming(const Room &room, const Suns &suns, vec3 o, vec3 d, int bounces, Random &random, std::uint64_t &rays)
{
	Light out;
	vec3 throughput{1, 1, 1};
	for (int bounce = 0;; ++bounce) {
		++rays;
		const Hit hit = trace(room, o, d);
		if (!hit.any) {
			out.sky += throughput * room.sky.radiance(d);
			return out;
		}
		if (hit.box < 0 || bounce >= bounces) {
			return out;
		}
		throughput = throughput * room.boxes[std::size_t(hit.box)].albedo;
		o = o + d * hit.t + hit.normal * surface_offset;
		for (std::size_t s = 0; s < suns.size(); ++s) {
			const float to_sun = dot(hit.normal, suns[s]);
			if (to_sun > 0) {
				++rays;
				if (!room.blocked(o, suns[s])) {
					out.sun[s] += throughput * (to_sun / pi);
				}
			}
		}
		const float r1 = random.unit();
		d = cosine_direction(hit.normal, r1, random.unit());
	}
}

// For each polynomial: the harmonic's constant squared, times the cosine lobe's share of its band over pi (1, 2/3, 1/4).
constexpr float to_irradiance[9]{
	1 / (4 * pi),
	3 / (4 * pi) * (2.0f / 3), 3 / (4 * pi) * (2.0f / 3), 3 / (4 * pi) * (2.0f / 3),
	15 / (4 * pi) / 4, 15 / (4 * pi) / 4, 5 / (16 * pi) / 4, 15 / (4 * pi) / 4, 15 / (16 * pi) / 4};

int square_root(int samples)
{
	return std::max(1, int(std::sqrt(double(std::max(samples, 1))) + 1e-6));
}

// Shelves, tallest charts first.
void pack(Lightmap &map)
{
	std::vector<std::size_t> order(map.charts.size());
	int widest = 0;
	double area = 0;
	for (std::size_t i = 0; i < order.size(); ++i) {
		order[i] = i;
		widest = std::max(widest, map.charts[i].width + 2);
		area += double(map.charts[i].width + 2) * double(map.charts[i].height + 2);
	}
	std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return map.charts[a].height > map.charts[b].height; });
	int width = 64;
	while (width < widest || double(width) * width < area) {
		width *= 2;
	}
	int x = 0, y = 0, shelf = 0;
	for (const std::size_t i : order) {
		Chart &c = map.charts[i];
		if (x + c.width + 2 > width) {
			x = 0;
			y += shelf;
			shelf = 0;
		}
		c.x = x + 1;
		c.y = y + 1;
		x += c.width + 2;
		shelf = std::max(shelf, c.height + 2);
	}
	map.width = width;
	map.height = std::max((y + shelf + 3) / 4 * 4, 4); // Whole 4x4 blocks, for compressed formats.
}

// An a-trous filter (Dammertz et al. 2010) guided by each texel's own variance, as in SVGF (Schied et al. 2017): a
// neighbour counts by how likely it is that only noise separates the two, so shadows where things touch stay sharp.
void smooth_noise(const Lightmap &map, const Chart &c, const std::vector<char> &lit, std::vector<vec3> &layer, std::vector<float> &variance)
{
	constexpr float kernel[3]{0.375f, 0.25f, 0.0625f};
	const auto at = [&](int x, int y) { return std::size_t(c.y + y) * std::size_t(map.width) + std::size_t(c.x + x); };
	const std::size_t count = std::size_t(c.width) * std::size_t(c.height);
	std::vector<vec3> values(count);
	std::vector<float> variances(count), steady(count), guide(count);
	for (const int step : {1, 2, 4}) {
		// Texels are compared by the averages of 3 x 3 round them, or one far out would keep its noise to itself.
		for (int y = 0; y < c.height; ++y) {
			for (int x = 0; x < c.width; ++x) {
				float sum = 0, bright = 0;
				int n = 0;
				for (int j = std::max(y - 1, 0); j <= std::min(y + 1, c.height - 1); ++j) {
					for (int i = std::max(x - 1, 0); i <= std::min(x + 1, c.width - 1); ++i) {
						if (lit[at(i, j)]) {
							sum += variance[at(i, j)];
							bright += brightness(layer[at(i, j)]);
							++n;
						}
					}
				}
				steady[std::size_t(y * c.width + x)] = n ? sum / float(n * n) : 0;
				guide[std::size_t(y * c.width + x)] = n ? bright / float(n) : 0;
			}
		}
		for (int y = 0; y < c.height; ++y) {
			for (int x = 0; x < c.width; ++x) {
				const std::size_t here = std::size_t(y * c.width + x);
				if (!lit[at(x, y)]) {
					continue;
				}
				vec3 sum;
				float weights = 0, spread = 0;
				for (int dy = -2; dy <= 2; ++dy) {
					for (int dx = -2; dx <= 2; ++dx) {
						const int i = x + dx * step, j = y + dy * step;
						if (i < 0 || j < 0 || i >= c.width || j >= c.height || !lit[at(i, j)]) {
							continue;
						}
						const std::size_t there = std::size_t(j * c.width + i);
						const float apart = guide[there] - guide[here];
						const float noise = 2 * (steady[here] + steady[there]);
						const float w = kernel[std::abs(dx)] * kernel[std::abs(dy)] * std::exp(-apart * apart / (2 * noise + 1e-12f));
						sum += layer[at(i, j)] * w;
						weights += w;
						spread += w * w * variance[at(i, j)];
					}
				}
				values[here] = sum * (1 / weights); // The texel itself always counts.
				variances[here] = spread / (weights * weights);
			}
		}
		for (int y = 0; y < c.height; ++y) {
			for (int x = 0; x < c.width; ++x) {
				if (lit[at(x, y)]) {
					layer[at(x, y)] = values[std::size_t(y * c.width + x)];
					variance[at(x, y)] = variances[std::size_t(y * c.width + x)];
				}
			}
		}
	}
}

// Texels under other boxes take the average of their lit neighbours, ring by ring, so filtering does not pull in black.
void fill_hidden(const Lightmap &map, const Chart &c, std::vector<char> &lit, const Layers &layers)
{
	const auto at = [&](int x, int y) { return std::size_t(c.y + y) * std::size_t(map.width) + std::size_t(c.x + x); };
	std::vector<vec3> sum(layers.size());
	for (bool again = true; again;) {
		again = false;
		std::vector<std::size_t> filled;
		bool hidden = false;
		for (int y = 0; y < c.height; ++y) {
			for (int x = 0; x < c.width; ++x) {
				if (lit[at(x, y)]) {
					continue;
				}
				hidden = true;
				std::fill(sum.begin(), sum.end(), vec3{});
				int n = 0;
				for (int dy = -1; dy <= 1; ++dy) {
					for (int dx = -1; dx <= 1; ++dx) {
						const int nx = x + dx, ny = y + dy;
						if (nx >= 0 && ny >= 0 && nx < c.width && ny < c.height && lit[at(nx, ny)]) {
							for (std::size_t l = 0; l < layers.size(); ++l) {
								sum[l] += (*layers[l])[at(nx, ny)];
							}
							++n;
						}
					}
				}
				if (n > 0) {
					for (std::size_t l = 0; l < layers.size(); ++l) {
						(*layers[l])[at(x, y)] = sum[l] * (1.0f / float(n));
					}
					filled.push_back(at(x, y));
				}
			}
		}
		for (const std::size_t i : filled) {
			lit[i] = 1;
		}
		again = hidden && !filled.empty();
	}
}

// The border repeats the edge.
void repeat_edges(const Lightmap &map, const Chart &c, const Layers &layers)
{
	const auto at = [&](int x, int y) { return std::size_t(c.y + y) * std::size_t(map.width) + std::size_t(c.x + x); };
	for (int y = -1; y <= c.height; ++y) {
		for (int x = -1; x <= c.width; ++x) {
			if (x < 0 || y < 0 || x == c.width || y == c.height) {
				const std::size_t from = at(std::clamp(x, 0, c.width - 1), std::clamp(y, 0, c.height - 1));
				for (std::vector<vec3> *layer : layers) {
					(*layer)[at(x, y)] = (*layer)[from];
				}
			}
		}
	}
}

// Where the faces of two boxes lie in one plane and touch, as the parts of a wall round a window do, their charts were baked
// and smoothed apart, and a line shows between them. Each texel on a chart's edge takes the mean of itself and of the other
// chart at the same place.
void stitch(const Lightmap &map, const Room &room, const Layers &layers)
{
	std::vector<std::vector<vec3>> before;
	for (const std::vector<vec3> *layer : layers) {
		before.push_back(*layer);
	}
	for (const Chart &a : map.charts) {
		const Face mine = face_of(room.boxes[std::size_t(a.box)], a.face);
		for (const Chart &b : map.charts) {
			const Face other = face_of(room.boxes[std::size_t(b.box)], b.face);
			if (a.box == b.box || a.face != b.face || std::fabs(dot(other.origin - mine.origin, mine.normal)) > 1e-4f) {
				continue;
			}
			for (int y = 0; y < a.height; ++y) {
				for (int x = 0; x < a.width; x += (y == 0 || y == a.height - 1) ? 1 : std::max(a.width - 1, 1)) {
					const vec3 point = mine.origin + mine.edge_u * (float(x) / float(a.width - 1)) + mine.edge_v * (float(y) / float(a.height - 1));
					const float u = dot(point - other.origin, other.edge_u) / dot(other.edge_u, other.edge_u);
					const float v = dot(point - other.origin, other.edge_v) / dot(other.edge_v, other.edge_v);
					constexpr float slack = 1e-3f;
					if (u < -slack || v < -slack || u > 1 + slack || v > 1 + slack) {
						continue;
					}
					const float fx = std::clamp(u, 0.0f, 1.0f) * float(b.width - 1), fy = std::clamp(v, 0.0f, 1.0f) * float(b.height - 1);
					const int x0 = std::min(int(fx), b.width - 2), y0 = std::min(int(fy), b.height - 2);
					const float tx = fx - float(x0), ty = fy - float(y0);
					const auto theirs = [&](const std::vector<vec3> &layer) {
						const auto at = [&](int i, int j) { return layer[std::size_t(b.y + y0 + j) * std::size_t(map.width) + std::size_t(b.x + x0 + i)]; };
						return (at(0, 0) * (1 - tx) + at(1, 0) * tx) * (1 - ty) + (at(0, 1) * (1 - tx) + at(1, 1) * tx) * ty;
					};
					const std::size_t texel = std::size_t(a.y + y) * std::size_t(map.width) + std::size_t(a.x + x);
					for (std::size_t l = 0; l < layers.size(); ++l) {
						(*layers[l])[texel] = (before[l][texel] + theirs(before[l])) * 0.5f;
					}
				}
			}
		}
	}
}

} // namespace

void polynomial(vec3 d, float out[9])
{
	out[0] = 1;
	out[1] = d.y;
	out[2] = d.z;
	out[3] = d.x;
	out[4] = d.y * d.x;
	out[5] = d.y * d.z;
	out[6] = 3 * d.z * d.z - 1;
	out[7] = d.z * d.x;
	out[8] = d.x * d.x - d.y * d.y;
}

// Runs work(0) to work(count - 1) over the threads; false when cancelled.
bool parallel(int count, int threads, const std::atomic<bool> *cancel, const std::function<void(int)> &work)
{
	std::atomic<int> next{0};
	const auto run = [&] {
		for (int i; (i = next.fetch_add(1)) < count && !(cancel && cancel->load());) {
			work(i);
		}
	};
	std::vector<std::thread> others;
	for (int i = 1; i < threads; ++i) {
		others.emplace_back(run);
	}
	run();
	for (auto &t : others) {
		t.join();
	}
	return !(cancel && cancel->load());
}

vec3 Sky::radiance(vec3 d) const
{
	const float t = std::pow(std::min(std::fabs(d.y), 1.0f), d.y > 0 ? 0.5f : 0.4f);
	return horizon * (1 - t) + (d.y > 0 ? zenith : ground) * t;
}

bool Room::inside_a_box(vec3 p) const
{
	return std::any_of(boxes.begin(), boxes.end(), [&](const Box &b) {
		return p.x > b.lo.x && p.x < b.hi.x && p.y > b.lo.y && p.y < b.hi.y && p.z > b.lo.z && p.z < b.hi.z;
	});
}

bool Room::blocked(vec3 o, vec3 d, float distance) const
{
	const vec3 inverse = inverse_of(d);
	for (const Box &b : boxes) {
		float enter, leave;
		int axis;
		if (slab(b, o, inverse, enter, leave, axis) && enter < distance) {
			return true;
		}
	}
	return false;
}

vec3 evaluate(const Harmonics &sh, vec3 n)
{
	float p[9];
	polynomial(n, p);
	vec3 sum;
	for (std::size_t i = 0; i < 9; ++i) {
		sum += sh[i] * p[i];
	}
	return {std::max(sum.x, 0.0f), std::max(sum.y, 0.0f), std::max(sum.z, 0.0f)};
}

vec3 ProbeGrid::position(int x, int y, int z) const
{
	return origin + vec3{float(x), float(y), float(z)} * spacing;
}

Probe ProbeGrid::sample(const Room &room, vec3 point) const
{
	Probe out;
	if (probes.empty()) {
		return out;
	}
	const vec3 g = (point - origin) * (1 / spacing);
	const float gx = std::clamp(g.x, 0.0f, float(nx - 1)), gy = std::clamp(g.y, 0.0f, float(ny - 1)), gz = std::clamp(g.z, 0.0f, float(nz - 1));
	const int x0 = std::min(int(gx), std::max(nx - 2, 0)), y0 = std::min(int(gy), std::max(ny - 2, 0)), z0 = std::min(int(gz), std::max(nz - 2, 0));
	// Twice: with only the probes the point can see, then, if there are none, with any valid one.
	for (const bool must_see : {true, false}) {
		float total = 0;
		out = {};
		for (int i = 0; i < 8; ++i) {
			const int x = std::min(x0 + (i & 1), nx - 1), y = std::min(y0 + (i >> 1 & 1), ny - 1), z = std::min(z0 + (i >> 2 & 1), nz - 1);
			const Probe &p = probes[std::size_t(x + nx * (y + ny * z))];
			if (!p.valid) {
				continue;
			}
			const vec3 to = position(x, y, z) - point;
			const float distance = length(to);
			if (must_see && distance > 1e-4f && room.blocked(point, to * (1 / distance), distance)) {
				continue;
			}
			const float fx = gx - float(x0), fy = gy - float(y0), fz = gz - float(z0);
			const float w = ((i & 1) ? fx : 1 - fx) * ((i & 2) ? fy : 1 - fy) * ((i & 4) ? fz : 1 - fz) + 1e-4f;
			for (std::size_t k = 0; k < 9; ++k) {
				out.sky[k] += p.sky[k] * w;
				out.sun[k] += p.sun[k] * w;
			}
			total += w;
		}
		if (total > 0) {
			for (std::size_t k = 0; k < 9; ++k) {
				out.sky[k] = out.sky[k] * (1 / total);
				out.sun[k] = out.sun[k] * (1 / total);
			}
			out.valid = true;
			return out;
		}
	}
	return out;
}

Face face_of(const Box &b, int face)
{
	const vec3 s = b.hi - b.lo;
	switch (face) {
	case 0: return {{b.hi.x, b.lo.y, b.hi.z}, {0, 0, -s.z}, {0, s.y, 0}, {1, 0, 0}};
	case 1: return {{b.lo.x, b.lo.y, b.lo.z}, {0, 0, s.z}, {0, s.y, 0}, {-1, 0, 0}};
	case 2: return {{b.lo.x, b.hi.y, b.hi.z}, {s.x, 0, 0}, {0, 0, -s.z}, {0, 1, 0}};
	case 3: return {{b.lo.x, b.lo.y, b.lo.z}, {s.x, 0, 0}, {0, 0, s.z}, {0, -1, 0}};
	case 4: return {{b.lo.x, b.lo.y, b.hi.z}, {s.x, 0, 0}, {0, s.y, 0}, {0, 0, 1}};
	default: return {{b.hi.x, b.lo.y, b.lo.z}, {-s.x, 0, 0}, {0, s.y, 0}, {0, 0, -1}};
	}
}

vec2 lightmap_uv(const Lightmap &map, const Chart &c, float u, float v)
{
	return {(float(c.x) + 0.5f + u * float(c.width - 1)) / float(map.width), (float(c.y) + 0.5f + v * float(c.height - 1)) / float(map.height)};
}

Harmonics open_sky(const Sky &sky)
{
	Harmonics out{};
	constexpr int rows = 256, columns = 8; // The gradient changes only with height; columns integrate the azimuth terms.
	for (int row = 0; row < rows; ++row) {
		const float y = 1 - 2 * (float(row) + 0.5f) / rows, r = std::sqrt(1 - y * y);
		for (int column = 0; column < columns; ++column) {
			const float a = 2 * pi * (float(column) + 0.5f) / columns;
			const vec3 d{r * std::cos(a), y, r * std::sin(a)};
			float p[9];
			polynomial(d, p);
			for (std::size_t k = 0; k < 9; ++k) {
				out[k] += sky.radiance(d) * (p[k] * to_irradiance[k] * 4 * pi / (rows * columns));
			}
		}
	}
	return out;
}

namespace {

float arc_of(const Room &room)
{
	return room.sun_arc >= 0 ? room.sun_arc : sun_azimuth(room.sun_direction);
}

} // namespace

float sun_azimuth(vec3 direction)
{
	if (std::fabs(direction.x) + std::fabs(direction.z) < 1e-6f) {
		return 0; // Straight up is on every arc.
	}
	// In hundredths of a degree, so that the same arc always gives the same number, and within half a turn.
	long steps = std::lround(std::atan2(direction.z, direction.x) * (18000 / pi));
	steps = ((steps % 18000) + 18000) % 18000;
	return float(steps) * (pi / 18000);
}

vec3 sun_at(float azimuth, float angle)
{
	return {std::cos(azimuth) * std::cos(angle), std::sin(angle), std::sin(azimuth) * std::cos(angle)};
}

float sun_angle(float azimuth, vec3 direction)
{
	const float along = direction.x * std::cos(azimuth) + direction.z * std::sin(azimuth);
	if (direction.y <= 0) {
		return along >= 0 ? 0 : pi; // Below the horizon: the nearer end.
	}
	return std::atan2(direction.y, along);
}

bool set_sun(Baked &baked, vec3 direction)
{
	const std::vector<float> &angles = baked.sun_angles;
	const ProbeGrid &whole = baked.probes;
	// A cancelled bake has the heights and not all of the layers.
	if (angles.size() < 2 || baked.lightmap.sun_steps.size() != angles.size() || whole.sun_steps.size() != angles.size() ||
		whole.fitted_sun_steps.size() != angles.size() || whole.fitted.size() != whole.probes.size()) {
		return false;
	}
	if (baked.sun_version > 0 && length(direction - baked.sun_direction) == 0) {
		return false;
	}
	const float angle = std::clamp(sun_angle(baked.sun_azimuth, direction), angles.front(), angles.back());
	std::size_t from = 0;
	while (from + 2 < angles.size() && angles[from + 1] <= angle) {
		++from;
	}
	const float t = (angle - angles[from]) / (angles[from + 1] - angles[from]);
	Lightmap &map = baked.lightmap;
	for (std::size_t i = 0; i < map.sun.size(); ++i) {
		map.sun[i] = map.sun_steps[from][i] * (1 - t) + map.sun_steps[from + 1][i] * t;
	}
	ProbeGrid &grid = baked.probes;
	for (std::size_t i = 0; i < grid.probes.size(); ++i) {
		for (std::size_t k = 0; k < 9; ++k) {
			grid.probes[i].sun[k] = grid.sun_steps[from][i][k] * (1 - t) + grid.sun_steps[from + 1][i][k] * t;
			grid.fitted[i].sun[k] = grid.fitted_sun_steps[from][i][k] * (1 - t) + grid.fitted_sun_steps[from + 1][i][k] * t;
		}
	}
	baked.sun_direction = direction;
	++baked.sun_version;
	return true;
}

std::size_t fingerprint(const Room &room, const Options &options)
{
	std::uint64_t h = 1469598103934665603ull;
	const auto mix = [&h](const auto &value) {
		const auto *p = reinterpret_cast<const unsigned char *>(&value);
		for (std::size_t i = 0; i < sizeof value; ++i) {
			h = (h ^ p[i]) * 1099511628211ull;
		}
	};
	for (const Box &b : room.boxes) {
		mix(b.lo);
		mix(b.hi);
		mix(b.albedo);
	}
	if (options.sun_steps > 1) {
		mix(arc_of(room)); // Where on its arc the sun is does not matter.
	} else {
		mix(room.sun_direction);
	}
	mix(std::clamp(options.sun_steps, 1, max_sun_steps));
	mix(room.sky.zenith);
	mix(room.sky.horizon);
	mix(room.sky.ground);
	mix(options.texels_per_metre);
	mix(options.samples);
	mix(options.smooth);
	mix(options.probe_samples);
	mix(options.bounces);
	mix(options.probe_spacing);
	mix(options.probe_shift);
	mix(options.grid_off_surface);
	mix(options.grid_fit);
	return std::size_t(h);
}

Baked bake(const Room &room, const Options &options, const std::atomic<bool> *cancel, std::atomic<float> *progress)
{
	const auto start = std::chrono::steady_clock::now();
	const int threads = options.threads > 0 ? options.threads : std::max(1, int(std::thread::hardware_concurrency()) - 1);
	Baked out;
	out.fingerprint = fingerprint(room, options);
	std::atomic<std::uint64_t> all_rays{0};

	// The lightmap: a chart a face, and the texels of all of them.
	Lightmap &map = out.lightmap;
	for (std::size_t b = 0; b < room.boxes.size(); ++b) {
		for (int f = 0; f < 6; ++f) {
			const Face face = face_of(room.boxes[b], f);
			Chart c;
			c.box = int(b);
			c.face = f;
			c.width = std::clamp(int(std::ceil(length(face.edge_u) * options.texels_per_metre)) + 1, 2, 1022);
			c.height = std::clamp(int(std::ceil(length(face.edge_v) * options.texels_per_metre)) + 1, 2, 1022);
			map.charts.push_back(c);
		}
	}
	pack(map);
	const std::size_t texels = std::size_t(map.width) * std::size_t(map.height);
	map.sky.assign(texels, {});
	std::vector<char> lit(texels, 0);
	// The sun's places: where it is, or its heights through a day.
	const auto steps = std::size_t(std::clamp(options.sun_steps, 1, max_sun_steps));
	Suns suns{room.sun_direction};
	if (steps > 1) {
		out.sun_azimuth = arc_of(room);
		suns.clear();
		for (std::size_t s = 0; s < steps; ++s) {
			// Not quite from the horizon itself, where the sun lights nothing that lies flat.
			out.sun_angles.push_back(std::clamp(pi * float(s) / float(steps - 1), 0.05f, pi - 0.05f));
			suns.push_back(sun_at(out.sun_azimuth, out.sun_angles.back()));
		}
	}
	std::vector<std::vector<vec3>> sun_layers(steps, std::vector<vec3>(texels));
	// Of each texel's brightness; the sky's first.
	std::vector<std::vector<float>> variance(steps + 1, std::vector<float>(texels, 0.0f));
	struct Row {
		std::size_t chart;
		int y;
	};
	std::vector<Row> rows;
	for (std::size_t c = 0; c < map.charts.size(); ++c) {
		for (int y = 0; y < map.charts[c].height; ++y) {
			rows.push_back({c, y});
		}
	}

	// The probes' grid, over everything, from just above the lowest floor.
	ProbeGrid &grid = out.probes;
	grid.spacing = std::max(options.probe_spacing, 0.05f);
	if (room.boxes.empty()) {
		grid.nx = grid.ny = grid.nz = 1; // The open sky.
		grid.probes.resize(1);
	} else {
		vec3 lo = room.boxes[0].lo, hi = room.boxes[0].hi;
		for (const Box &b : room.boxes) {
			lo = {std::min(lo.x, b.lo.x), std::min(lo.y, b.lo.y), std::min(lo.z, b.lo.z)};
			hi = {std::max(hi.x, b.hi.x), std::max(hi.y, b.hi.y), std::max(hi.z, b.hi.z)};
		}
		// A shifted grid starts a step earlier, so that it still covers everything.
		const auto before = [&](float shift) { return shift > 0 ? (shift - 1) * grid.spacing : 0.0f; };
		lo += vec3{before(options.probe_shift.x), before(options.probe_shift.y), before(options.probe_shift.z)};
		const vec3 size = hi - lo;
		grid.nx = int(std::ceil(size.x / grid.spacing)) + 1;
		grid.ny = int(std::ceil(size.y / grid.spacing)) + 1;
		grid.nz = int(std::ceil(size.z / grid.spacing)) + 1;
		if (std::int64_t(grid.nx) * grid.ny * grid.nz > 1'000'000) {
			throw std::runtime_error("the probe grid would have over a million probes: use a larger spacing");
		}
		grid.origin = lo + vec3{0.013f, 0.31f, 0.017f}; // Off the boxes' faces, which lie on round numbers.
		grid.probes.resize(std::size_t(grid.nx) * std::size_t(grid.ny) * std::size_t(grid.nz));
	}

	const int total = int(rows.size() + grid.probes.size());
	std::atomic<int> done{0};
	const auto step = [&](std::uint64_t rays) {
		all_rays += rays;
		const int n = ++done;
		if (progress) {
			progress->store(float(n) / float(total));
		}
	};

	// An even number of strata across, so that neighbouring ones can be paired to measure the noise.
	const int side = std::max(square_root(options.samples) / 2 * 2, 2);
	const bool texels_done = parallel(int(rows.size()), threads, cancel, [&](int i) {
		const Row row = rows[std::size_t(i)];
		const Chart &c = map.charts[row.chart];
		const Face face = face_of(room.boxes[std::size_t(c.box)], c.face);
		// Edge texels look from a millimetre inside the face's edge, not from the edge itself.
		const float inset_u = std::min(1e-3f / std::max(length(face.edge_u), 1e-6f), 0.5f), inset_v = std::min(1e-3f / std::max(length(face.edge_v), 1e-6f), 0.5f);
		std::uint64_t rays = 0;
		for (int x = 0; x < c.width; ++x) {
			const float u = std::clamp(float(x) / float(c.width - 1), inset_u, 1 - inset_u);
			const float v = std::clamp(float(row.y) / float(c.height - 1), inset_v, 1 - inset_v);
			const vec3 from = face.origin + face.edge_u * u + face.edge_v * v + face.normal * surface_offset;
			const std::size_t texel = std::size_t(c.y + row.y) * std::size_t(map.width) + std::size_t(c.x + x);
			if (room.inside_a_box(from)) {
				continue; // Under another box.
			}
			Random random(texel, 1);
			double sum[3 + 3 * max_sun_steps]{}, squares[1 + max_sun_steps]{};
			float before[1 + max_sun_steps]{};
			for (int s = 0; s < side * side; ++s) {
				const float r1 = (float(s % side) + random.unit()) / float(side);
				const float r2 = (float(s / side) + random.unit()) / float(side);
				const Light l = incoming(room, suns, from, cosine_direction(face.normal, r1, r2), options.bounces, random, rays);
				// The strata take away most of the variance the paths have as a whole: what is left is seen between
				// neighbouring strata.
				for (std::size_t layer = 0; layer <= steps; ++layer) {
					const vec3 light = layer == 0 ? l.sky : l.sun[layer - 1];
					sum[layer * 3] += double(light.x), sum[layer * 3 + 1] += double(light.y), sum[layer * 3 + 2] += double(light.z);
					const float now = brightness(light);
					if (s % 2 == 1) {
						squares[layer] += double(now - before[layer]) * double(now - before[layer]);
					}
					before[layer] = now;
				}
			}
			const double k = 1.0 / (side * side);
			for (std::size_t layer = 0; layer <= steps; ++layer) {
				(layer == 0 ? map.sky : sun_layers[layer - 1])[texel] = {float(sum[layer * 3] * k), float(sum[layer * 3 + 1] * k), float(sum[layer * 3 + 2] * k)};
				variance[layer][texel] = float(squares[layer] * k * k);
			}
			lit[texel] = 1;
		}
		step(rays);
	});
	if (!texels_done) {
		return out;
	}
	std::vector<char> filled = lit; // `lit` stays what has light of its own.
	Layers layers{&map.sky};
	for (std::vector<vec3> &layer : sun_layers) {
		layers.push_back(&layer);
	}
	parallel(int(map.charts.size()), threads, nullptr, [&](int i) {
		const Chart &c = map.charts[std::size_t(i)];
		if (options.smooth) {
			for (std::size_t layer = 0; layer < layers.size(); ++layer) {
				smooth_noise(map, c, lit, *layers[layer], variance[layer]);
			}
		}
		fill_hidden(map, c, filled, layers);
	});
	stitch(map, room, layers);
	for (const Chart &c : map.charts) {
		repeat_edges(map, c, layers);
	}
	if (steps == 1) {
		map.sun = std::move(sun_layers[0]);
	} else {
		map.sun.assign(texels, {});
		map.sun_steps = std::move(sun_layers);
		grid.sun_steps.assign(steps, std::vector<Harmonics>(grid.probes.size()));
	}

	const int probe_side = square_root(options.probe_samples);
	const bool probes_done = parallel(int(grid.probes.size()), threads, cancel, [&](int i) {
		Probe &probe = grid.probes[std::size_t(i)];
		const vec3 from = grid.position(i % grid.nx, i / grid.nx % grid.ny, i / grid.nx / grid.ny);
		std::uint64_t rays = 0;
		if (!room.inside_a_box(from)) {
			probe.valid = true;
			Random random(std::uint64_t(i), 2);
			std::array<Harmonics, max_sun_steps> sun{};
			for (int s = 0; s < probe_side * probe_side; ++s) {
				const float z = 1 - 2 * (float(s % probe_side) + random.unit()) / float(probe_side);
				const float a = 2 * pi * (float(s / probe_side) + random.unit()) / float(probe_side);
				const float r = std::sqrt(std::max(0.0f, 1 - z * z));
				const vec3 d{r * std::cos(a), z, r * std::sin(a)};
				const Light l = incoming(room, suns, from, d, options.bounces, random, rays);
				float p[9];
				polynomial(d, p);
				for (std::size_t k = 0; k < 9; ++k) {
					const float w = p[k] * to_irradiance[k] * 4 * pi / float(probe_side * probe_side);
					probe.sky[k] += l.sky * w;
					for (std::size_t place = 0; place < steps; ++place) {
						sun[place][k] += l.sun[place] * w;
					}
				}
			}
			if (steps == 1) {
				probe.sun = sun[0];
			} else {
				for (std::size_t s = 0; s < steps; ++s) {
					grid.sun_steps[s][std::size_t(i)] = sun[s];
				}
			}
		}
		step(rays);
	});
	if (probes_done && steps == 1) {
		out.finished = make_pixel_grid(room, options, map, lit, grid, threads, cancel);
	} else if (probes_done) {
		// The sky's fit weighs each place by all the light there: with the sun's, averaged over the day.
		const auto take = [&](const std::vector<vec3> &texel_layer, const std::vector<Harmonics> &probe_layer) {
			map.sun = texel_layer;
			for (std::size_t i = 0; i < grid.probes.size(); ++i) {
				grid.probes[i].sun = probe_layer[i];
			}
		};
		std::vector<vec3> mean(texels);
		std::vector<Harmonics> probe_mean(grid.probes.size());
		for (std::size_t s = 0; s < steps; ++s) {
			for (std::size_t i = 0; i < texels; ++i) {
				mean[i] += map.sun_steps[s][i] * (1.0f / float(steps));
			}
			for (std::size_t i = 0; i < probe_mean.size(); ++i) {
				for (std::size_t k = 0; k < 9; ++k) {
					probe_mean[i][k] += grid.sun_steps[s][i][k] * (1.0f / float(steps));
				}
			}
		}
		take(mean, probe_mean);
		bool whole = make_pixel_grid(room, options, map, lit, grid, threads, cancel);
		const std::vector<Probe> sky = grid.fitted;
		grid.fitted_sun_steps.assign(steps, std::vector<Harmonics>(grid.probes.size()));
		for (std::size_t s = 0; s < steps && whole; ++s) {
			take(map.sun_steps[s], grid.sun_steps[s]);
			whole = make_pixel_grid(room, options, map, lit, grid, threads, cancel, true);
			for (std::size_t i = 0; i < grid.probes.size(); ++i) {
				grid.fitted_sun_steps[s][i] = grid.fitted[i].sun;
			}
		}
		grid.fitted = sky;
		set_sun(out, room.sun_direction);
		out.finished = whole;
	}
	out.rays = all_rays;
	out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	return out;
}

} // namespace aif::bake
