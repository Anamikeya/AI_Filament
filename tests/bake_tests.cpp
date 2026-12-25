// Each case has an answer that can be worked out by hand.
#include "bake/bake.h"
#include "bake/light_grid.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

using namespace aif::bake;
using rimgui::rt::normalize;

namespace {

int failures = 0;

void check(bool ok, const char *what)
{
	if (!ok) {
		std::printf("FAILED: %s\n", what);
		++failures;
	}
}

void near_to(float value, float expected, float tolerance, const char *what)
{
	if (!(std::fabs(value - expected) <= tolerance)) {
		std::printf("FAILED: %s: %.5f, expected %.5f +- %.5f\n", what, double(value), double(expected), double(tolerance));
		++failures;
	}
}

Sky white_sky()
{
	return {{1, 1, 1}, {1, 1, 1}, {1, 1, 1}};
}

vec3 middle(const Lightmap &map, const std::vector<vec3> &layer, int box, int face)
{
	const Chart &c = map.charts[std::size_t(box * 6 + face)];
	return layer[std::size_t(c.y + c.height / 2) * std::size_t(map.width) + std::size_t(c.x + c.width / 2)];
}

Options quick()
{
	Options o;
	o.texels_per_metre = 4;
	o.samples = 1024;
	o.probe_samples = 4096;
	o.probe_spacing = 1;
	return o;
}

// A lone box under a sky of radiance 1 sees only sky: irradiance / pi is 1 on every face, and no sun has bounced.
void open_sky_case()
{
	Room room;
	room.boxes = {{{0, 0, 0}, {1, 1, 1}, {0.5f, 0.5f, 0.5f}}};
	room.sky = white_sky();
	const Baked b = bake(room, quick());
	check(b.finished, "finished");
	for (int f = 0; f < 6; ++f) {
		near_to(middle(b.lightmap, b.lightmap.sky, 0, f).x, 1, 1e-4f, "a face under the open sky");
		near_to(middle(b.lightmap, b.lightmap.sun, 0, f).x, 0, 1e-6f, "sun bounced off nothing");
	}
}

// A white sky and white (albedo 1) surfaces: light is 1 everywhere however it bounces, less what the last bounce cuts.
void furnace_case()
{
	Room room;
	room.boxes = {{{-4, -0.2f, -4}, {4, 0, 4}, {1, 1, 1}}, {{-1, 0, -1}, {-0.8f, 2, 1}, {1, 1, 1}}, {{0.8f, 0, -1}, {1, 2, 1}, {1, 1, 1}}};
	room.sky = white_sky();
	Options o = quick();
	o.bounces = 200;
	const Baked b = bake(room, o);
	near_to(middle(b.lightmap, b.lightmap.sky, 0, 2).x, 1, 2e-3f, "the floor between two walls");
	near_to(middle(b.lightmap, b.lightmap.sky, 1, 0).x, 1, 2e-3f, "the inside of a wall");
}

// Nothing gets into a closed box.
void closed_box_case()
{
	Room room;
	const vec3 a{0.8f, 0.8f, 0.8f};
	room.boxes = {{{-2, -2, -2}, {2, -1, 2}, a}, {{-2, 1, -2}, {2, 2, 2}, a}, {{-2, -1, -2}, {-1, 1, 2}, a}, {{1, -1, -2}, {2, 1, 2}, a}, {{-1, -1, -2}, {1, 1, -1}, a}, {{-1, -1, 1}, {1, 1, 2}, a}};
	room.sky = white_sky();
	room.sun_direction = normalize({0.3f, 1, 0.2f});
	const Baked b = bake(room, quick());
	near_to(middle(b.lightmap, b.lightmap.sky, 0, 2).x, 0, 1e-6f, "sky inside a closed box");
	near_to(middle(b.lightmap, b.lightmap.sun, 0, 2).x, 0, 1e-6f, "sun inside a closed box");
}

// A wall on a very wide sunlit floor of albedo a: the floor's radiance is a / pi * sin(elevation), and it fills half of
// what the wall sees by cosine. No sky, one bounce.
void sun_bounce_case()
{
	Room room;
	room.boxes = {{{-500, -1, -500}, {500, 0, 500}, {0.6f, 0.3f, 0.1f}}, {{0, 1, 0}, {0.01f, 1.1f, 0.1f}, {0, 0, 0}}};
	room.sky = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
	room.sun_direction = {0, 1, 0};
	Options o = quick();
	o.texels_per_metre = 0.01f;
	o.samples = 16384;
	o.bounces = 1;
	o.probe_spacing = 100;
	const Baked b = bake(room, o);
	const vec3 side = middle(b.lightmap, b.lightmap.sun, 1, 0);
	near_to(side.x, 0.6f / rimgui::rt::pi * 0.5f, 2e-3f, "a wall lit by a sunlit floor, red");
	near_to(side.y, 0.3f / rimgui::rt::pi * 0.5f, 1e-3f, "a wall lit by a sunlit floor, green");
	near_to(middle(b.lightmap, b.lightmap.sky, 1, 0).x, 0, 1e-6f, "no sky");
}

// Second-order harmonics hold a sky that is constant exactly, and this gradient closely; the numerical answer is the
// cosine-weighted integral.
void harmonics_case()
{
	const Harmonics flat = open_sky(white_sky());
	const Sky gradient;
	const Harmonics sh = open_sky(gradient);
	for (const vec3 n : {vec3{0, 1, 0}, vec3{0, -1, 0}, vec3{1, 0, 0}, vec3{0, 0, -1}, normalize({1, 1, 1})}) {
		near_to(evaluate(flat, n).x, 1, 2e-3f, "a constant sky");
		double sum = 0, weight = 0;
		for (int i = 0; i < 400; ++i) {
			for (int j = 0; j < 400; ++j) {
				const float y = 1 - 2 * (float(i) + 0.5f) / 400, r = std::sqrt(1 - y * y), a = 2 * rimgui::rt::pi * (float(j) + 0.5f) / 400;
				const vec3 d{r * std::cos(a), y, r * std::sin(a)};
				const float c = dot(d, n);
				if (c > 0) {
					sum += double(gradient.radiance(d).z * c);
					weight += double(c);
				}
			}
		}
		near_to(evaluate(sh, n).z, float(sum / weight), 0.02f, "the gradient sky");
	}
	// And baked probes in the open agree with it.
	Room room;
	room.boxes = {{{0, 0, 0}, {0.1f, 0.1f, 0.1f}, {0, 0, 0}}};
	const Baked b = bake(room, quick());
	const Probe p = b.probes.sample(room, {0.5f, 0.9f, 0.5f});
	check(p.valid, "a probe in the open");
	const Room nothing;
	const Probe alone = bake(nothing, quick()).probes.sample(nothing, {3, 2, 1});
	check(alone.valid, "a probe where there are no boxes");
	near_to(evaluate(alone.sky, {0, 1, 0}).z, evaluate(sh, {0, 1, 0}).z, 0.02f, "a probe where there are no boxes, up");
	near_to(evaluate(p.sky, {0, 1, 0}).z, evaluate(sh, {0, 1, 0}).z, 0.02f, "a probe in the open, up");
	near_to(evaluate(p.sky, {1, 0, 0}).z, evaluate(sh, {1, 0, 0}).z, 0.02f, "a probe in the open, sideways");
}

// A point just behind a thin wall must not take light from the probes on its lit side.
void probe_leak_case()
{
	Room room;
	const vec3 a{0.5f, 0.5f, 0.5f};
	// A closed room, x 0..4, with walls 5 cm thick, thinner than the probes' spacing.
	room.boxes = {{{-0.05f, -0.05f, -0.05f}, {4.05f, 0, 4.05f}, a}, {{-0.05f, 4, -0.05f}, {4.05f, 4.05f, 4.05f}, a}, {{-0.05f, 0, -0.05f}, {0, 4, 4.05f}, a},
		{{4, 0, -0.05f}, {4.05f, 4, 4.05f}, a}, {{0, 0, -0.05f}, {4, 4, 0}, a}, {{0, 0, 4}, {4, 4, 4.05f}, a}, {{-3, -0.05f, 0}, {-2.9f, 0, 1}, a}};
	room.sky = white_sky();
	const Baked b = bake(room, quick());
	const Probe inside = b.probes.sample(room, {0.05f, 2, 2}), outside = b.probes.sample(room, {-0.3f, 2, 2});
	check(inside.valid && outside.valid, "both points have probes");
	near_to(evaluate(inside.sky, {-1, 0, 0}).x, 0, 1e-5f, "dark behind the wall");
	check(evaluate(outside.sky, {-1, 0, 0}).x > 0.5f, "light in front of it");
}

// How far the grid's light is from the lightmap's over every texel that lies free, as a part of the light there is; and
// the brightest it makes a face that is dark.
struct GridError {
	float overall = 0, on_dark = 0;
};
GridError grid_error(const Room &room, const Baked &b, int dark_box, int dark_face)
{
	const LightGrid grid = light_grid(b.probes, {0, 0, 0}, 1);
	double squares = 0, light = 0;
	GridError out;
	for (const Chart &c : b.lightmap.charts) {
		const Face face = face_of(room.boxes[std::size_t(c.box)], c.face);
		for (int y = 1; y + 1 < c.height; ++y) {
			for (int x = 1; x + 1 < c.width; ++x) {
				const vec3 at = face.origin + face.edge_u * (float(x) / float(c.width - 1)) + face.edge_v * (float(y) / float(c.height - 1));
				if (room.inside_a_box(at + face.normal * 1e-3f)) {
					continue;
				}
				const float baked = b.lightmap.sky[std::size_t(c.y + y) * std::size_t(b.lightmap.width) + std::size_t(c.x + x)].x;
				const float found = look_up(grid, at, face.normal).x;
				squares += double(found - baked) * double(found - baked);
				light += double(baked) * double(baked);
				if (c.box == dark_box && c.face == dark_face) {
					out.on_dark = std::max(out.on_dark, found);
				}
			}
		}
	}
	out.overall = float(std::sqrt(squares / light));
	return out;
}

// The grid that pixels read gives the lightmap's light back, and does not let light through a wall thinner than its spacing,
// which the probes as they are do.
void light_grid_case()
{
	Room room;
	const vec3 a{0.5f, 0.5f, 0.5f};
	// probe_leak's closed room: light outside, none inside.
	room.boxes = {{{-0.05f, -0.05f, -0.05f}, {4.05f, 0, 4.05f}, a}, {{-0.05f, 4, -0.05f}, {4.05f, 4.05f, 4.05f}, a}, {{-0.05f, 0, -0.05f}, {0, 4, 4.05f}, a},
		{{4, 0, -0.05f}, {4.05f, 4, 4.05f}, a}, {{0, 0, -0.05f}, {4, 4, 0}, a}, {{0, 0, 4}, {4, 4, 4.05f}, a}, {{-3, -0.05f, 0}, {-2.9f, 0, 1}, a}};
	room.sky = white_sky();
	Options fitted = quick();
	fitted.probe_spacing = 0.5f; // Ten times the walls.
	Options as_they_are = fitted;
	as_they_are.grid_fit = false;
	const int wall = 2, inner_face = 0; // The left wall's side towards the inside.
	const GridError with = grid_error(room, bake(room, fitted), wall, inner_face), without = grid_error(room, bake(room, as_they_are), wall, inner_face);
	std::printf("fitted: off by %.3f of the light, %.3f on the dark side of a wall; the probes as they are: %.3f and %.3f\n", double(with.overall),
		double(with.on_dark), double(without.overall), double(without.on_dark));
	check(with.overall < 0.05f, "the fitted grid gives the lightmap's light back");
	check(with.on_dark < 0.03f, "no light comes through the wall");
	check(without.on_dark > 0.15f && without.overall > 5 * with.overall, "the probes as they are leak, so the test can tell");
	check(fingerprint(room, fitted) != fingerprint(room, as_they_are), "fitting is part of the fingerprint");
}

// Charts, with their borders, do not overlap and stay inside the map.
void packing_case()
{
	Room room;
	for (int i = 0; i < 20; ++i) {
		const float s = 0.1f + float(i % 7) * 0.6f;
		room.boxes.push_back({{float(i) * 5, 0, 0}, {float(i) * 5 + s, 0.2f + float(i % 3), 1}, {0.5f, 0.5f, 0.5f}});
	}
	Options o = quick();
	o.samples = 1;
	o.probe_samples = 1;
	o.probe_spacing = 10;
	const Lightmap map = bake(room, o).lightmap;
	std::vector<int> owner(std::size_t(map.width) * std::size_t(map.height), 0);
	bool good = map.charts.size() == room.boxes.size() * 6;
	for (const Chart &c : map.charts) {
		for (int y = c.y - 1; y <= c.y + c.height; ++y) {
			for (int x = c.x - 1; x <= c.x + c.width; ++x) {
				good = good && x >= 0 && y >= 0 && x < map.width && y < map.height && owner[std::size_t(y) * std::size_t(map.width) + std::size_t(x)]++ == 0;
			}
		}
	}
	check(good, "charts overlap or leave the map");
}

// The same answer on one thread and on many, and a new fingerprint for a changed room.
void repeatable_case()
{
	Room room;
	room.boxes = {{{-2, -0.2f, -2}, {2, 0, 2}, {0.6f, 0.5f, 0.4f}}, {{-0.5f, 0, -0.5f}, {0.5f, 1, 0.5f}, {0.3f, 0.6f, 0.3f}}};
	room.sun_direction = normalize({1, 1, 0.5f});
	Options one = quick(), many = quick();
	one.samples = many.samples = 64;
	one.threads = 1;
	many.threads = 7;
	const Baked a = bake(room, one), b = bake(room, many);
	check(a.lightmap.sky.size() == b.lightmap.sky.size() && std::memcmp(a.lightmap.sky.data(), b.lightmap.sky.data(), a.lightmap.sky.size() * sizeof(vec3)) == 0, "the sky layer differs");
	check(std::memcmp(a.lightmap.sun.data(), b.lightmap.sun.data(), a.lightmap.sun.size() * sizeof(vec3)) == 0, "the sun layer differs");
	check(a.fingerprint == b.fingerprint, "threads must not change the fingerprint");
	room.boxes[0].albedo.x = 0.61f;
	check(fingerprint(room, one) != a.fingerprint, "a changed colour needs a new fingerprint");
	const std::atomic<bool> cancel = true;
	check(!bake(room, one, &cancel).finished, "a cancelled bake says so");
	one.probe_spacing = 0.05f;
	room.boxes[0].hi.x = 1000;
	bool threw = false;
	try {
		bake(room, one);
	} catch (const std::exception &) {
		threw = true;
	}
	check(threw, "a probe grid far too large is refused");
}

} // namespace

int main(int argc, char **argv)
{
	const struct {
		const char *name;
		void (*run)();
	} cases[]{{"open_sky", open_sky_case}, {"furnace", furnace_case}, {"closed_box", closed_box_case}, {"sun_bounce", sun_bounce_case},
		{"harmonics", harmonics_case}, {"probe_leak", probe_leak_case}, {"light_grid", light_grid_case}, {"packing", packing_case}, {"repeatable", repeatable_case}};
	int ran = 0;
	for (const auto &c : cases) {
		if (argc < 2 || std::string(argv[1]) == c.name) {
			c.run();
			++ran;
		}
	}
	if (!ran) {
		std::printf("no such case\n");
		return 2;
	}
	return failures ? 1 : 0;
}
