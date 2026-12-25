// Each case has an answer that can be worked out by hand.
#include "bake/bake.h"
#include "bake/light_grid.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

using namespace aif::bake;
using rimgui::rt::normalize;
using rimgui::rt::pi;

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

// How far the grid's light is from the lightmap's, for a sun and a sky's strength, over every texel that lies free and all
// three colours, as a part of the light there is; the same on one face alone; and the brightest it makes that face.
struct GridError {
	float overall = 0, on_face = 0, brightest = 0, sun_part = 0;
};
GridError grid_error(const Room &room, const Baked &b, vec3 sun, float sky_strength, int box, int face_index)
{
	const LightGrid grid = light_grid(b.probes, sun, sky_strength);
	double squares = 0, light = 0, face_squares = 0, face_light = 0, from_sun = 0;
	GridError out;
	for (const Chart &c : b.lightmap.charts) {
		const Face face = face_of(room.boxes[std::size_t(c.box)], c.face);
		for (int y = 1; y + 1 < c.height; ++y) {
			for (int x = 1; x + 1 < c.width; ++x) {
				const vec3 at = face.origin + face.edge_u * (float(x) / float(c.width - 1)) + face.edge_v * (float(y) / float(c.height - 1));
				if (room.inside_a_box(at + face.normal * 1e-3f)) {
					continue;
				}
				const std::size_t texel = std::size_t(c.y + y) * std::size_t(b.lightmap.width) + std::size_t(c.x + x);
				const vec3 baked = b.lightmap.sky[texel] * sky_strength + b.lightmap.sun[texel] * sun;
				const vec3 found = look_up(grid, at, face.normal), off = found - baked;
				squares += double(dot(off, off));
				light += double(dot(baked, baked));
				from_sun += double(dot(b.lightmap.sun[texel] * sun, b.lightmap.sun[texel] * sun));
				if (c.box == box && c.face == face_index) {
					face_squares += double(dot(off, off));
					face_light += double(dot(baked, baked));
					out.brightest = std::max({out.brightest, found.x, found.y, found.z});
				}
			}
		}
	}
	out.overall = float(std::sqrt(squares / light));
	out.on_face = face_light > 0 ? float(std::sqrt(face_squares / face_light)) : 0;
	out.sun_part = float(std::sqrt(from_sun / light));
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
	const GridError with = grid_error(room, bake(room, fitted), {0, 0, 0}, 1, wall, inner_face);
	const GridError without = grid_error(room, bake(room, as_they_are), {0, 0, 0}, 1, wall, inner_face);
	std::printf("fitted: off by %.3f of the light, %.3f on the dark side of a wall; the probes as they are: %.3f and %.3f\n", double(with.overall),
		double(with.brightest), double(without.overall), double(without.brightest));
	check(with.overall < 0.05f, "the fitted grid gives the lightmap's light back");
	check(with.brightest < 0.03f, "no light comes through the wall");
	check(without.brightest > 0.15f && without.overall > 5 * with.overall, "the probes as they are leak, so the test can tell");
	check(fingerprint(room, fitted) != fingerprint(room, as_they_are), "fitting is part of the fingerprint");
}

// The same with a sun that bounces off a coloured floor, a sky of colours and strengths other than 1: both layers and all
// three colours. A thin slab lies on the floor: the floor's texels under it hold no light of their own, and must not count.
void light_grid_sun_case()
{
	Room room;
	room.boxes = {{{-2, -0.2f, -2}, {2, 0, 2}, {0.6f, 0.3f, 0.1f}}, {{-2, 0, -2.2f}, {2, 2, -2}, {0.7f, 0.7f, 0.7f}}, {{-1, 0, -1}, {0.5f, 0.1f, 0.5f}, {0.2f, 0.5f, 0.7f}}};
	room.sun_direction = normalize({0.3f, 1, 0.5f});
	Options o = quick();
	o.texels_per_metre = 8;
	o.probe_spacing = 0.5f;
	const Baked b = bake(room, o);
	const int slab = 2, top = 2;
	const GridError e = grid_error(room, b, {3, 2, 1}, 0.7f, slab, top);
	std::printf("off by %.3f of the light, of which the sun's bounce is %.3f; on the slab's top %.3f\n", double(e.overall), double(e.sun_part), double(e.on_face));
	check(e.sun_part > 0.1f, "the sun's bounce is a real part of the light");
	check(e.overall < 0.08f, "sky and sun, in three colours");
	check(e.on_face < 0.08f, "the top of a slab thinner than the lookup's distance");
	// One layer alone, so that neither can hide behind the other.
	check(grid_error(room, b, {3, 2, 1}, 0, slab, top).overall < 0.15f, "the sun's layer alone");
}

// Two boxes that make one wall: along the line where they meet, both charts hold the same light, so no line shows.
void stitch_case()
{
	Room room;
	const vec3 a{0.5f, 0.5f, 0.5f};
	room.boxes = {{{0, 0, 0}, {2, 1, 0.2f}, a}, {{0, 1, 0}, {2, 3, 0.2f}, a}, {{-1, -0.2f, -1}, {3, 0, 3}, {0.7f, 0.2f, 0.2f}}};
	room.sky = white_sky();
	Options o = quick();
	o.samples = 16; // Noisy, so that charts baked apart would differ.
	const Lightmap map = bake(room, o).lightmap;
	const int towards_z = 4;
	const Chart &lower = map.charts[std::size_t(0 * 6 + towards_z)], &upper = map.charts[std::size_t(1 * 6 + towards_z)];
	check(lower.width == upper.width, "the two charts are as wide");
	float apart = 0, along = 0;
	for (int x = 0; x < lower.width && x < upper.width; ++x) {
		const vec3 below = map.sky[std::size_t(lower.y + lower.height - 1) * std::size_t(map.width) + std::size_t(lower.x + x)];
		const vec3 above = map.sky[std::size_t(upper.y) * std::size_t(map.width) + std::size_t(upper.x + x)];
		const vec3 inside = map.sky[std::size_t(upper.y + 1) * std::size_t(map.width) + std::size_t(upper.x + x)];
		apart = std::max(apart, std::fabs(below.x - above.x));
		along = std::max(along, std::fabs(inside.x - above.x));
	}
	std::printf("across the line %.5f, beside it %.5f\n", double(apart), double(along));
	check(apart < 1e-4f, "the charts agree where they meet");
	check(along > 10 * apart, "and differ elsewhere, so the test can tell");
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

// Baked for a day: at a height that was baked the layers are those of a bake for that sun alone; between two heights they
// lie between; and the sun's height is no part of the fingerprint, while the arc's azimuth is.
void day_case()
{
	Room room;
	room.boxes = {{{-2, -0.2f, -2}, {2, 0, 2}, {0.6f, 0.5f, 0.4f}}, {{-2, 0, -2.2f}, {2, 2, -2}, {0.7f, 0.7f, 0.7f}}, {{-0.5f, 0, -0.5f}, {0.5f, 1, 0.5f}, {0.3f, 0.6f, 0.3f}}};
	Options day = quick();
	day.samples = 64;
	day.probe_samples = 256;
	day.probe_spacing = 0.5f;
	Options once = day;
	day.sun_steps = 5; // The horizons, 45, 90 and 135 degrees.
	const float azimuth = 0.6f;
	room.sun_direction = sun_at(azimuth, pi / 4);
	Baked whole = bake(room, day);
	check(whole.finished && whole.sun_angles.size() == 5 && whole.lightmap.sun_steps.size() == 5 && whole.probes.fitted_sun_steps.size() == 5, "five heights are kept");
	check(whole.sun_version == 1 && !set_sun(whole, room.sun_direction), "made for the room's sun, and not again for the same");
	room.sun_direction = sun_at(whole.sun_azimuth, whole.sun_angles[1]);
	const Baked alone = bake(room, once);
	check(alone.sun_angles.empty() && alone.lightmap.sun_steps.empty(), "one direction keeps no steps");
	check(set_sun(whole, room.sun_direction), "the sun moved");
	// How far two layers are apart, as a part of the second.
	const auto apart = [](const std::vector<vec3> &a, const std::vector<vec3> &b) {
		double squares = 0, light = 0;
		for (std::size_t i = 0; i < a.size(); ++i) {
			squares += double(dot(a[i] - b[i], a[i] - b[i]));
			light += double(dot(b[i], b[i]));
		}
		return light > 0 ? float(std::sqrt(squares / light)) : 1.0f;
	};
	const auto fitted_sun = [](const Baked &b) {
		std::vector<vec3> out;
		for (const Probe &p : b.probes.fitted) {
			out.insert(out.end(), p.sun.begin(), p.sun.begin() + 4);
		}
		return out;
	};
	const float lightmap_off = apart(whole.lightmap.sun, alone.lightmap.sun), fit_off = apart(fitted_sun(whole), fitted_sun(alone));
	std::printf("at a baked height: the lightmap's sun layer off by %.5f, the fitted grid's by %.5f\n", double(lightmap_off), double(fit_off));
	check(lightmap_off < 0.01f, "the lightmap's sun layer is the one baked for that sun");
	check(fit_off < 0.02f, "and so is the grid's");
	check(fingerprint(room, day) == whole.fingerprint, "the sun's height is no part of a day's fingerprint");
	check(fingerprint(room, once) != fingerprint(room, day), "the steps are");
	// Half way between two heights: half of each.
	Room between = room;
	between.sun_direction = sun_at(whole.sun_azimuth, (whole.sun_angles[1] + whole.sun_angles[2]) / 2);
	check(set_sun(whole, between.sun_direction) && whole.sun_version == 3, "moved again");
	std::vector<vec3> half(whole.lightmap.sun.size());
	for (std::size_t i = 0; i < half.size(); ++i) {
		half[i] = (whole.lightmap.sun_steps[1][i] + whole.lightmap.sun_steps[2][i]) * 0.5f;
	}
	check(apart(whole.lightmap.sun, half) < 1e-4f, "between two heights the layer is between them");
	const Baked true_between = bake(between, once);
	const float blend_off = apart(whole.lightmap.sun, true_between.lightmap.sun), nearest_off = apart(whole.lightmap.sun_steps[1], true_between.lightmap.sun);
	std::printf("half way between heights 45 degrees apart: off by %.3f of the light; the nearer height alone by %.3f\n", double(blend_off), double(nearest_off));
	check(blend_off < nearest_off, "blending is nearer the truth than the nearest height");
	// Below the horizon the nearer end is taken; another azimuth is another arc.
	check(std::fabs(sun_angle(azimuth, {std::cos(azimuth), -0.2f, std::sin(azimuth)})) < 1e-6f, "set below the horizon");
	Room turned = room;
	turned.sun_direction = sun_at(azimuth + 0.3f, pi / 4);
	check(fingerprint(turned, day) != whole.fingerprint, "another azimuth needs a new bake");
	// Straight overhead the direction does not tell the arc: the room does.
	Room named = room, overhead = room;
	named.sun_arc = overhead.sun_arc = whole.sun_azimuth;
	overhead.sun_direction = {0, 1, 0};
	check(fingerprint(named, day) == whole.fingerprint && fingerprint(overhead, day) == whole.fingerprint, "a sun overhead is on the room's arc");
	// A cancelled bake has no layers to make the sun's of.
	const std::atomic<bool> cancel = true;
	Baked cancelled = bake(room, day, &cancel);
	check(!cancelled.finished && !set_sun(cancelled, between.sun_direction), "a cancelled bake is left alone");
	Room opposite = room;
	opposite.sun_direction = sun_at(whole.sun_azimuth + pi, pi / 4);
	check(fingerprint(opposite, day) == whole.fingerprint, "the opposite azimuth is the same arc");
}

// The same answer on one thread and on many, and a new fingerprint for a changed room.
void repeatable_case()
{
	Room room;
	room.boxes = {{{-2, -0.2f, -2}, {2, 0, 2}, {0.6f, 0.5f, 0.4f}}, {{-0.5f, 0, -0.5f}, {0.5f, 1, 0.5f}, {0.3f, 0.6f, 0.3f}}};
	room.sun_direction = normalize({1, 1, 0.5f});
	Options one = quick(), many = quick();
	one.samples = many.samples = 64;
	one.probe_spacing = many.probe_spacing = 0.5f;
	one.threads = 1;
	many.threads = 7;
	const Baked a = bake(room, one), b = bake(room, many);
	check(a.lightmap.sky.size() == b.lightmap.sky.size() && std::memcmp(a.lightmap.sky.data(), b.lightmap.sky.data(), a.lightmap.sky.size() * sizeof(vec3)) == 0, "the sky layer differs");
	check(std::memcmp(a.lightmap.sun.data(), b.lightmap.sun.data(), a.lightmap.sun.size() * sizeof(vec3)) == 0, "the sun layer differs");
	check(a.fingerprint == b.fingerprint, "threads must not change the fingerprint");
	// The probes and the fit made of them, value by value (a Probe has padding, which may differ).
	bool same = a.probes.probes.size() == b.probes.probes.size() && a.probes.fitted.size() == b.probes.fitted.size() && a.probes.fitted.size() == a.probes.probes.size();
	bool fitted = false;
	for (std::size_t i = 0; same && i < a.probes.probes.size(); ++i) {
		const Probe &p = a.probes.probes[i], &q = b.probes.probes[i], &f = a.probes.fitted[i], &g = b.probes.fitted[i];
		same = std::memcmp(p.sky.data(), q.sky.data(), sizeof p.sky) == 0 && std::memcmp(p.sun.data(), q.sun.data(), sizeof p.sun) == 0 &&
			   std::memcmp(f.sky.data(), g.sky.data(), sizeof f.sky) == 0 && std::memcmp(f.sun.data(), g.sun.data(), sizeof f.sun) == 0;
		fitted = fitted || std::memcmp(f.sun.data(), p.sun.data(), sizeof f.sun) != 0;
	}
	check(same, "the probes or their fit differ with the number of threads");
	check(fitted && a.probes.nz >= 4, "the fit ran, over several slices");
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
		{"harmonics", harmonics_case}, {"probe_leak", probe_leak_case}, {"light_grid", light_grid_case}, {"light_grid_sun", light_grid_sun_case}, {"stitch", stitch_case}, {"day", day_case}, {"packing", packing_case}, {"repeatable", repeatable_case}};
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
