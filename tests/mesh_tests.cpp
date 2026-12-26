// The baker on triangles: its rays against the boxes' own, and its light against the lightmap of the same room.
#include "bake/bake.h"
#include "bake/light_grid.h"
#include "bake/paths.h"
#include "bake/scene.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

using namespace aif::bake;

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

// Numbers that are always the same.
struct Dice {
	std::uint32_t state = 12345;
	float unit()
	{
		state = state * 1664525u + 1013904223u;
		return float(state >> 8) * (1.0f / 16777216.0f);
	}
	float between(float lo, float hi) { return lo + (hi - lo) * unit(); }
	vec3 direction()
	{
		const float z = between(-1, 1), a = between(0, 2 * pi), r = std::sqrt(std::max(0.0f, 1 - z * z));
		return {r * std::cos(a), z, r * std::sin(a)};
	}
};

// A turn about the y axis and a move.
Transform turn(float angle, vec3 origin = {0, 0, 0})
{
	const float c = std::cos(angle), s = std::sin(angle);
	return {{c, 0, -s}, {0, 1, 0}, {s, 0, c}, origin};
}

Transform after(const Transform &outer, const Transform &inner)
{
	return {outer.turned(inner.x), outer.turned(inner.y), outer.turned(inner.z), outer.point(inner.origin)};
}

// A floor, two walls of a corner, a block and a thin wall that shades part of the floor.
Room yard()
{
	Room room;
	room.boxes = {{{-3, -0.2f, -3}, {3, 0, 3}, {0.6f, 0.5f, 0.4f}}, {{-3, 0, -3}, {-2.8f, 2, 3}, {0.7f, 0.7f, 0.7f}}, {{-2.8f, 0, -3}, {3, 2, -2.8f}, {0.3f, 0.5f, 0.7f}},
		{{0.2f, 0, -0.6f}, {1.4f, 1, 0.6f}, {0.7f, 0.3f, 0.3f}}, {{-1.5f, 0, 0.9f}, {-1.4f, 1.5f, 2.4f}, {0.5f, 0.5f, 0.5f}}};
	room.sun_direction = normalize({0.5f, 0.8f, 0.4f});
	return room;
}

Options quick()
{
	Options o;
	o.texels_per_metre = 8;
	o.samples = 256;
	o.probe_samples = 1024;
	o.probe_spacing = 0.5f;
	return o;
}

// The rays of the triangles and of the boxes they were made of meet the same things.
void rays_case()
{
	const Room room = yard();
	const Tracer tracer(scene_of(room));
	Dice dice;
	int differ = 0, tried = 0, hits = 0;
	for (int i = 0; i < 200000; ++i) {
		const vec3 from{dice.between(-4, 4), dice.between(-1, 3), dice.between(-4, 4)}, d = dice.direction();
		if (room.inside_a_box(from)) {
			continue;
		}
		const float distance = dice.unit() < 0.5f ? 1e30f : dice.between(0.1f, 6);
		const bool box = room.blocked(from, d, distance), triangles = tracer.blocked(from, d, distance);
		const Seen seen = tracer.see(from, d);
		// What is seen within the distance is what blocks.
		differ += box != triangles || triangles != (seen.any && seen.t < distance);
		hits += box;
		++tried;
	}
	std::printf("%d rays, %d blocked, %d differ\n", tried, hits, differ);
	check(tried > 150000 && hits > tried / 4, "the rays try something");
	check(differ * 20000 <= tried, "triangles and boxes block the same rays (but for one in 20,000, at an edge)");
}

// A cube turned an eighth and doubled: where a ray meets it, the side it meets, and its back from inside.
void turned_case()
{
	Scene scene;
	scene.meshes.push_back(cube_mesh());
	const float turned = pi / 4, root = std::sqrt(2.0f);
	Transform place = turn(turned);
	place.x = place.x * 2, place.y = place.y * 2, place.z = place.z * 2;
	place.origin = place.turned({-0.5f, -0.5f, -0.5f}); // Its middle at the origin.
	scene.placements.push_back({0, place, {0.2f, 0.4f, 0.6f}});
	const Tracer tracer(scene);
	const Seen out = tracer.see({5, 0, 0.3f}, {-1, 0, 0});
	check(out.any && !out.back && !out.dead, "met from outside");
	near_to(out.t, 5 - root + 0.3f, 1e-4f, "where a ray meets a turned cube");
	near_to(out.normal.x, 1 / root, 1e-4f, "its side's normal, x");
	near_to(out.normal.z, 1 / root, 1e-4f, "its side's normal, z");
	near_to(out.albedo.y, 0.4f, 0, "its colour");
	const Seen in = tracer.see({0, 0, 0}, {1, 0, 0});
	check(in.any && in.back, "met from inside");
	near_to(in.t, root, 1e-4f, "how far its side is from its middle");
	near_to(dot(in.normal, {1, 0, 0}), -1 / root, 1e-4f, "the normal faces the ray");
	check(!tracer.see({5, 3, 0}, {-1, 0, 0}).any, "missed above it");
	check(tracer.blocked({5, 0, 0}, {-1, 0, 0}) && !tracer.blocked({5, 0, 0}, {-1, 0, 0}, 3), "blocked only as far as it is");
	// What shuts a space in: a cube, also when its halves' corners are a hair apart; not a sheet, nor one with its own
	// back laid on it, nor a cube with a side missing.
	check(closed(cube_mesh()), "a cube is closed");
	Mesh apart = cube_mesh();
	for (std::size_t i = 0; i < apart.positions.size(); i += 2) {
		apart.positions[i].x = std::nextafter(apart.positions[i].x + 0.250005f, 2.0f) - 0.250005f;
	}
	check(closed(apart), "a cube whose corners are a hair apart is closed");
	Mesh open = cube_mesh();
	open.indices.resize(open.indices.size() - 6);
	check(!closed(open), "a cube with a side missing is not");
	const Mesh sheet{{{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}}, {0, 2, 1, 0, 3, 2}};
	Mesh doubled = sheet;
	doubled.indices = {0, 2, 1, 0, 3, 2, 0, 1, 2, 0, 2, 3};
	check(!closed(sheet) && !closed(doubled), "a sheet is not, with its back laid on it or without");
	// There and back, with a shear.
	const Transform m{{1, 0.5f, 0}, {0.2f, 2, 0}, {0, 0.3f, 3}, {4, 5, 6}};
	const vec3 p{0.3f, -0.7f, 1.1f}, back = inverse(m).point(m.point(p));
	near_to(length(back - p), 0, 1e-5f, "a transform and its inverse");
	vec3 lo, hi;
	tracer.bounds(lo, hi);
	near_to(hi.x, root, 1e-5f, "its bounds");
	near_to(lo.y, -1, 1e-5f, "its bounds, below");
}

// A ball of rings. Its lowest ring's corners lie a ten-millionth apart, as sin(pi) leaves them: still a closed mesh.
Mesh ball_mesh(int rings)
{
	Mesh mesh;
	for (int j = 0; j <= rings; ++j) {
		for (int i = 0; i < rings * 2; ++i) {
			const float polar = pi * float(j) / float(rings), around = pi * float(i) / float(rings);
			mesh.positions.push_back({std::sin(polar) * std::cos(around), std::cos(polar), std::sin(polar) * std::sin(around)});
		}
	}
	const auto at = [rings](int j, int i) { return std::uint32_t(j * rings * 2 + i % (rings * 2)); };
	for (int j = 0; j < rings; ++j) {
		for (int i = 0; i < rings * 2; ++i) {
			for (const std::uint32_t v : {at(j, i), at(j, i + 1), at(j + 1, i + 1), at(j, i), at(j + 1, i + 1), at(j + 1, i)}) {
				mesh.indices.push_back(v);
			}
		}
	}
	return mesh;
}

// The tree over many placements of a mesh of many triangles finds what trying every triangle finds.
void tree_case()
{
	Scene scene;
	scene.meshes.push_back(ball_mesh(8));
	scene.meshes.push_back(cube_mesh());
	Dice dice;
	const int count = 300;
	for (int i = 0; i < count; ++i) {
		Transform place = turn(dice.between(0, 2 * pi), {dice.between(-40, 40), dice.between(0, 6), dice.between(-40, 40)});
		const float size = dice.between(0.3f, 2);
		place.x = place.x * size, place.y = place.y * dice.between(0.3f, 2), place.z = place.z * size;
		scene.placements.push_back({i % 2, place, {0.5f, 0.5f, 0.5f}});
	}
	const Tracer tracer(scene);
	// Every triangle, in the world.
	struct Corner {
		vec3 a, e1, e2;
	};
	std::vector<Corner> all;
	for (const Placement &p : scene.placements) {
		const Mesh &mesh = scene.meshes[std::size_t(p.mesh)];
		for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
			const vec3 a = p.to_world.point(mesh.positions[mesh.indices[i]]), b = p.to_world.point(mesh.positions[mesh.indices[i + 1]]),
					   c = p.to_world.point(mesh.positions[mesh.indices[i + 2]]);
			all.push_back({a, b - a, c - a});
		}
	}
	int differ = 0, hits = 0;
	const int tries = 3000;
	for (int i = 0; i < tries; ++i) {
		const vec3 o{dice.between(-45, 45), dice.between(0, 8), dice.between(-45, 45)}, d = dice.direction();
		float nearest = 1e30f;
		for (const Corner &t : all) {
			const vec3 pv = cross(d, t.e2);
			const float det = dot(t.e1, pv);
			if (det == 0) {
				continue;
			}
			const vec3 s = o - t.a, q = cross(s, t.e1);
			const float u = dot(s, pv) / det, v = dot(d, q) / det, at = dot(t.e2, q) / det;
			if (u >= 0 && v >= 0 && u + v <= 1 && at > 0 && at < nearest) {
				nearest = at;
			}
		}
		const Seen seen = tracer.see(o, d);
		const bool hit = nearest < 1e30f;
		hits += hit;
		differ += seen.any != hit || (hit && std::fabs(seen.t - nearest) > 1e-3f * (1 + nearest));
	}
	std::printf("%zu triangles in %d placements: %d of %d rays met one, %d differ\n", all.size(), count, hits, tries, differ);
	check(hits > tries / 20, "the rays meet something");
	check(differ <= 2, "the tree finds what trying every triangle finds");
	// How fast, on one thread.
	const auto start = std::chrono::steady_clock::now();
	const int timed = 400000;
	int met = 0;
	for (int i = 0; i < timed; ++i) {
		met += tracer.see({dice.between(-45, 45), dice.between(0, 8), dice.between(-45, 45)}, dice.direction()).any;
	}
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	std::printf("%.2f million rays a second on one thread (%d of %d met something)\n", timed / seconds / 1e6, met, timed);
}

// How far a grid's light is from a lightmap's on the room's free surfaces, as a part of the light there is. `to`: where
// the room now stands.
float off_the_lightmap(const Room &room, const Baked &truth, const Baked &b, const Transform &to)
{
	const LightGrid grid = light_grid(b.probes, {3, 3, 3}, 1);
	double squares = 0, light = 0;
	for (const Chart &c : truth.lightmap.charts) {
		const Face face = face_of(room.boxes[std::size_t(c.box)], c.face);
		for (int y = 1; y + 1 < c.height; ++y) {
			for (int x = 1; x + 1 < c.width; ++x) {
				const vec3 at = face.origin + face.edge_u * (float(x) / float(c.width - 1)) + face.edge_v * (float(y) / float(c.height - 1));
				if (room.inside_a_box(at + face.normal * 1e-3f)) {
					continue;
				}
				const std::size_t texel = std::size_t(c.y + y) * std::size_t(truth.lightmap.width) + std::size_t(c.x + x);
				const vec3 baked = truth.lightmap.sky[texel] + truth.lightmap.sun[texel] * 3;
				const vec3 off = look_up(grid, to.point(at), to.turned(face.normal)) - baked;
				squares += double(dot(off, off));
				light += double(dot(baked, baked));
			}
		}
	}
	return float(std::sqrt(squares / light));
}

// A room baked as triangles gives the light its lightmap holds: as well as the grid fitted to that lightmap does, and
// still when the room stands turned, which boxes cannot.
void same_light_case()
{
	const Room room = yard();
	const Options options = quick();
	const Baked boxes = bake(room, options);
	const Scene scene = scene_of(room);
	const Baked triangles = bake(scene, options);
	check(boxes.finished && triangles.finished, "both finished");
	check(triangles.lightmap.sky.empty() && triangles.probes.fitted.size() == triangles.probes.probes.size(), "no lightmap, and a fit");
	check(triangles.probes.nx == boxes.probes.nx && triangles.probes.ny == boxes.probes.ny && triangles.probes.nz == boxes.probes.nz, "the same grid");
	// The probes: the same places, the same light but for noise.
	int valid_differs = 0;
	double squares = 0, light = 0;
	for (std::size_t i = 0; i < boxes.probes.probes.size() && i < triangles.probes.probes.size(); ++i) {
		const Probe &p = boxes.probes.probes[i], &q = triangles.probes.probes[i];
		valid_differs += p.valid != q.valid;
		const vec3 off = (p.sky[0] + p.sun[0]) - (q.sky[0] + q.sun[0]);
		squares += double(dot(off, off));
		light += double(dot(p.sky[0] + p.sun[0], p.sky[0] + p.sun[0]));
	}
	const float probes_off = float(std::sqrt(squares / light));
	const Transform still;
	const float from_lightmap = off_the_lightmap(room, boxes, boxes, still), from_triangles = off_the_lightmap(room, boxes, triangles, still);
	std::printf("probes: %d of %zu differ in being inside, light off by %.4f\n", valid_differs, boxes.probes.probes.size(), double(probes_off));
	std::printf("off the lightmap: the grid fitted to it %.4f, the grid fitted to triangles %.4f\n", double(from_lightmap), double(from_triangles));
	check(valid_differs == 0, "the same probes are inside things");
	check(probes_off < 0.02f, "the probes hold the same light");
	check(from_triangles < from_lightmap * 1.25f + 0.01f, "fitted to the triangles as well as to the lightmap");

	// Mirrored in x, sun and all, by placements that turn their triangles' corners round: lit as it was.
	const Transform mirror{{-1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}};
	Scene mirrored = scene;
	for (Placement &p : mirrored.placements) {
		p.to_world = after(mirror, p.to_world);
	}
	mirrored.sun_direction = mirror.turned(scene.sun_direction);
	const float when_mirrored = off_the_lightmap(room, boxes, bake(mirrored, options), mirror);
	std::printf("mirrored: %.4f\n", double(when_mirrored));
	check(when_mirrored < from_lightmap * 1.25f + 0.01f, "a mirrored room is lit as it was");

	// The same room turned 30 degrees about a point, sun and all.
	const Transform to = turn(pi / 6, {7, 0, -2});
	Scene turned = scene;
	for (Placement &p : turned.placements) {
		p.to_world = after(to, p.to_world);
	}
	turned.sun_direction = to.turned(scene.sun_direction);
	const Baked baked_turned = bake(turned, options);
	const float when_turned = off_the_lightmap(room, boxes, baked_turned, to);
	std::printf("turned 30 degrees: %.4f (%d x %d x %d probes, %d x %d x %d before)\n", double(when_turned), baked_turned.probes.nx, baked_turned.probes.ny, baked_turned.probes.nz,
		boxes.probes.nx, boxes.probes.ny, boxes.probes.nz);
	check(baked_turned.finished && when_turned < from_lightmap * 2 + 0.02f, "a turned room is lit as it was");
	check(fingerprint(turned, options) != fingerprint(scene, options), "a turned room is another bake");
}

// Worked by hand: under a white sky white things are lit 1 wherever they are, and nothing gets into a closed shell.
void by_hand_case()
{
	Scene scene;
	scene.meshes.push_back(cube_mesh());
	scene.meshes.push_back(ball_mesh(6));
	scene.sky = {{1, 1, 1}, {1, 1, 1}, {1, 1, 1}};
	Transform floor;
	floor.x = {8, 0, 0}, floor.y = {0, 0.2f, 0}, floor.z = {0, 0, 8}, floor.origin = {-4, -0.2f, -4};
	Transform leaning = turn(0.5f, {-1, 0.9f, 0.5f});
	leaning.y = normalize({0.3f, 1, 0.1f}) * 1.2f;
	scene.placements = {{0, floor, {1, 1, 1}}, {0, leaning, {1, 1, 1}}, {1, {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1.5f, 1.1f, -1}}, {1, 1, 1}}};
	Options o = quick();
	o.bounces = 200;
	const Baked b = bake(scene, o);
	const LightGrid grid = light_grid(b.probes, {0, 0, 0}, 1);
	near_to(look_up(grid, {2, 0, 2}, {0, 1, 0}).x, 1, 0.02f, "the floor in the open");
	near_to(look_up(grid, {0.6f, 0, -1}, {0, 1, 0}).x, 1, 0.03f, "the floor beside the ball");
	near_to(look_up(grid, {1.5f, 2.1f, -1}, {0, 1, 0}).x, 1, 0.02f, "the top of the ball");
	int valid = 0;
	float furthest = 0;
	for (const Probe &p : b.probes.probes) {
		if (p.valid) {
			++valid;
			furthest = std::max(furthest, std::fabs(evaluate(p.sky, {0, 1, 0}).x - 1));
		}
	}
	check(valid > 100 && valid < int(b.probes.probes.size()), "some probes are in the open and some inside things");
	near_to(furthest, 0, 0.02f, "every probe in the open holds 1");

	// A room shut all round: a cube with its faces outwards, and inside it the same cube with its faces inwards. A small
	// block stands in it, under a sheet that is no solid.
	Scene shut;
	shut.meshes.push_back(cube_mesh());
	Mesh inwards = cube_mesh();
	for (std::size_t i = 0; i + 2 < inwards.indices.size(); i += 3) {
		std::swap(inwards.indices[i + 1], inwards.indices[i + 2]);
	}
	shut.meshes.push_back(inwards);
	shut.meshes.push_back({{{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}}, {0, 2, 1, 0, 3, 2}}); // Faces up.
	shut.sky = scene.sky;
	shut.sun_direction = normalize({0.3f, 1, 0.2f});
	Transform shell;
	shell.x = {4, 0, 0}, shell.y = {0, 3, 0}, shell.z = {0, 0, 4}, shell.origin = {-2, 0, -2};
	Transform lining;
	lining.x = {3.6f, 0, 0}, lining.y = {0, 2.6f, 0}, lining.z = {0, 0, 3.6f}, lining.origin = {-1.8f, 0.2f, -1.8f};
	Transform sheet;
	sheet.x = {3, 0, 0}, sheet.z = {0, 0, 3}, sheet.origin = {-1.5f, 2.2f, -1.5f};
	shut.placements = {{0, shell, {0.8f, 0.8f, 0.8f}}, {1, lining, {0.8f, 0.8f, 0.8f}}, {0, {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {-0.5f, 0.2f, -0.5f}}, {0.8f, 0.8f, 0.8f}},
		{2, sheet, {0.8f, 0.8f, 0.8f}}};
	const Tracer tracer(shut);
	check(tracer.see({0, 2, 0}, {0, 1, 0}).any && !tracer.see({0, 2, 0}, {0, 1, 0}).back, "a sheet from behind is a surface like any other");
	check(tracer.see({0, 2.9f, 0}, {0, 1, 0}).back, "in the wall, the room's outside is seen from inside");
	check(!tracer.see({0, 2.5f, 0}, {0, 1, 0}).back, "in the room, its lining is seen from its front");
	const Baked dark = bake(shut, quick());
	const LightGrid inside = light_grid(dark.probes, {5, 5, 5}, 1);
	near_to(look_up(inside, {0, 1.2f, 0}, {0, 1, 0}).x, 0, 1e-3f, "on the block in a room shut all round");
	near_to(look_up(inside, {1.2f, 0.2f, 1.2f}, {0, 1, 0}).x, 0, 1e-3f, "on its floor, under the sheet");
	check(look_up(inside, {0, 3, 0}, {0, 1, 0}).x > 0.9f, "on the room's roof");
}

// The same bytes with one thread and with many; what a fingerprint holds; cancelling; nothing at all.
void repeatable_case()
{
	Scene scene = scene_of(yard());
	scene.meshes.push_back(ball_mesh(5));
	scene.placements.push_back({1, turn(1, {1.5f, 2.2f, 1.5f}), {0.4f, 0.4f, 0.4f}});
	Options one = quick(), many = quick();
	one.samples = many.samples = 64;
	one.probe_samples = many.probe_samples = 256;
	one.sun_steps = many.sun_steps = 3;
	one.object_size = many.object_size = 3;
	one.threads = 1;
	many.threads = 7;
	const Baked a = bake(scene, one), b = bake(scene, many);
	bool same = a.finished && b.finished && a.probes.probes.size() == b.probes.probes.size() && a.probes.fitted.size() == b.probes.fitted.size() &&
				a.probes.fitted_sun_steps.size() == 3 && b.probes.fitted_sun_steps.size() == 3 && a.probes.sun_steps.size() == 3 && b.probes.sun_steps.size() == 3 &&
				a.rays == b.rays;
	for (std::size_t i = 0; same && i < a.probes.probes.size(); ++i) {
		const Probe &p = a.probes.probes[i], &q = b.probes.probes[i], &f = a.probes.fitted[i], &g = b.probes.fitted[i];
		same = p.valid == q.valid && std::memcmp(p.sky.data(), q.sky.data(), sizeof p.sky) == 0 && std::memcmp(p.sun.data(), q.sun.data(), sizeof p.sun) == 0 &&
			   std::memcmp(a.probes.sun_steps[1][i].data(), b.probes.sun_steps[1][i].data(), sizeof(Harmonics)) == 0 && std::memcmp(f.sky.data(), g.sky.data(), sizeof f.sky) == 0 &&
			   std::memcmp(f.sun.data(), g.sun.data(), sizeof f.sun) == 0;
		for (std::size_t s = 0; same && s < 3; ++s) {
			same = std::memcmp(a.probes.fitted_sun_steps[s][i].data(), b.probes.fitted_sun_steps[s][i].data(), sizeof(Harmonics)) == 0;
		}
	}
	std::size_t own = 0;
	same = same && a.objects.size() == b.objects.size() && a.object_sun_steps.size() == 3 && b.object_sun_steps.size() == 3;
	for (std::size_t i = 0; same && i < a.objects.size(); ++i) {
		own += std::size_t(a.objects[i].valid);
		same = a.objects[i].valid == b.objects[i].valid && std::memcmp(a.objects[i].sky.data(), b.objects[i].sky.data(), sizeof(Harmonics)) == 0 &&
			   std::memcmp(a.objects[i].sun.data(), b.objects[i].sun.data(), sizeof(Harmonics)) == 0;
	}
	check(own > 0 && own < a.objects.size(), "some things have a light of their own");
	check(same, "the same bake with one thread and with seven");
	check(a.fingerprint == b.fingerprint && a.fingerprint == fingerprint(scene, one), "threads are not in the fingerprint");
	// A day: the sun's height may change without a new bake, and the light follows it.
	Baked day = a;
	check(set_sun(day, sun_at(day.sun_azimuth, 0.3f)), "the sun of a day's bake can be moved");
	bool follows = false;
	for (std::size_t i = 0; i < a.probes.fitted.size(); ++i) {
		follows = follows || std::memcmp(a.probes.fitted[i].sun.data(), day.probes.fitted[i].sun.data(), sizeof(Harmonics)) != 0;
	}
	check(follows, "and the fitted light follows it");
	bool objects_follow = false;
	for (std::size_t i = 0; i < a.objects.size(); ++i) {
		objects_follow = objects_follow || std::memcmp(a.objects[i].sun.data(), day.objects[i].sun.data(), sizeof(Harmonics)) != 0;
	}
	check(objects_follow, "and so does the things' own");
	Scene later = scene;
	later.sun_direction = sun_at(a.sun_azimuth, 0.3f);
	later.sun_arc = a.sun_azimuth;
	scene.sun_arc = a.sun_azimuth;
	check(fingerprint(later, one) == fingerprint(scene, one), "a sun elsewhere on its arc is the same bake");
	Scene moved = scene;
	moved.placements[3].to_world.origin.x += 0.01f;
	check(fingerprint(moved, one) != fingerprint(scene, one), "a moved thing is another bake");
	moved = scene;
	moved.meshes[1].positions[3].y += 0.01f;
	check(fingerprint(moved, one) != fingerprint(scene, one), "a changed mesh is another bake");
	moved = scene;
	moved.placements[2].albedo.x += 0.01f;
	check(fingerprint(moved, one) != fingerprint(scene, one), "a changed colour is another bake");
	moved = scene;
	moved.placements[2].two_sided = true;
	check(fingerprint(moved, one) != fingerprint(scene, one), "a thing lit from both sides is another bake");
	const std::atomic<bool> cancel = true;
	const Baked stopped = bake(scene, one, &cancel);
	check(!stopped.finished, "a cancelled bake says so");
	Baked copy = stopped;
	check(!set_sun(copy, sun_at(a.sun_azimuth, 0.3f)), "a cancelled bake's sun is not moved into what it lacks");
	// Nothing placed, a mesh with a bad index, a placement of no mesh: the open sky.
	Scene nothing;
	nothing.sky = {{1, 1, 1}, {1, 1, 1}, {1, 1, 1}};
	nothing.meshes.push_back({{{0, 0, 0}, {1, 0, 0}}, {0, 1, 7}});
	nothing.placements = {{0, {}, {}}, {5, {}, {}}, {-1, {}, {}}};
	const Baked sky = bake(nothing, quick());
	check(sky.finished && sky.probes.probes.size() == 1, "nothing to bake is the open sky");
	near_to(evaluate(sky.probes.probes[0].sky, {0, 1, 0}).x, 1, 1e-3f, "the open sky's light");
	Options huge = quick();
	huge.probe_spacing = 0.05f;
	Scene wide = scene;
	wide.placements[0].to_world.x = {1000, 0, 0};
	bool threw = false;
	try {
		bake(wide, huge);
	} catch (const std::exception &) {
		threw = true;
	}
	check(threw, "a probe grid far too large is refused");
}

// Small things strewn over flat ground have few places each where the light is known, facing all ways. Their sides must
// get about the light that falls on them, not whatever the fit left open there.
// Graphics cards round the places between a grid's points, phones' the most: that must not show. Walls that stand askew
// clip corners of cells, where the fit is free to put large values that cancel each other out.
void rounding_case()
{
	Scene scene;
	scene.meshes = {cube_mesh()};
	scene.sun_direction = normalize({0.5f, 0.8f, 0.4f});
	scene.placements.push_back({0, {{48, 0, 0}, {0, 1, 0}, {0, 0, 48}, {-24, -1, -24}}, {0.4f, 0.4f, 0.4f}});
	for (int i = 0; i < 9; ++i) {
		const float a = 0.2f + 0.31f * float(i), c = 7 * std::cos(a), s = 7 * std::sin(a);
		Transform t{{c, 0, -s}, {0, 8, 0}, {s, 0, c}, {float(i % 3 - 1) * 16, 0, float(i / 3 - 1) * 16}};
		t.origin = t.origin - (t.x + t.z) * 0.5f;
		scene.placements.push_back({0, t, {0.5f, 0.6f, 0.5f}});
	}
	Options o = quick();
	o.probe_spacing = 2;
	// The largest step that places taken down to the next 256th of a cell make on the walls, in parts of the mean light there.
	const auto largest_step = [&](float rounding) {
		o.grid_rounding = rounding;
		const Baked b = bake(scene, o);
		const LightGrid grid = light_grid(b.probes, {12, 12, 12}, 1);
		const auto down = [&](float v, float from) { return std::floor((v - from) / grid.spacing * 256) / 256 * grid.spacing + from; };
		float most = 0;
		double light = 0;
		int places = 0;
		for (std::size_t i = 1; i < scene.placements.size(); ++i) {
			const Transform &t = scene.placements[i].to_world;
			const vec3 middle = t.point({0.5f, 0.5f, 0.5f});
			for (const auto &[out, along] : {std::pair{t.x, t.z}, std::pair{t.x * -1.0f, t.z}, std::pair{t.z, t.x}, std::pair{t.z * -1.0f, t.x}}) {
				const vec3 n = normalize(out);
				for (int y = 0; y < 60; ++y) {
					for (int x = 0; x < 600; ++x) {
						const vec3 p = middle + out * 0.5f + along * ((float(x) + 0.5f) / 600 - 0.5f) + t.y * ((float(y) + 0.5f) / 60 - 0.5f) + n * grid.off_surface;
						const vec3 q{down(p.x, grid.origin.x), down(p.y, grid.origin.y), down(p.z, grid.origin.z)};
						const float exact = look_up(grid, p - n * grid.off_surface, n).y;
						most = std::max(most, std::fabs(look_up(grid, q - n * grid.off_surface, n).y - exact));
						light += double(exact);
						++places;
					}
				}
			}
		}
		return most / float(light / places);
	};
	const float now = largest_step(Options{}.grid_rounding), exact = largest_step(0);
	std::printf("rounding moves the light on walls by at most %.3f of its mean; with a fit that trusts exact sums %.3f\n", double(now), double(exact));
	check(now < 0.05f, "rounding does not show");
	check(exact > 3 * now, "it does when the fit does not count it, so the test can tell");
}

void small_things_case()
{
	Scene scene;
	scene.meshes = {cube_mesh()};
	scene.sun_direction = normalize({0.5f, 0.8f, 0.4f});
	scene.placements.push_back({0, {{24, 0, 0}, {0, 1, 0}, {0, 0, 24}, {-12, -1, -12}}, {0.4f, 0.4f, 0.4f}});
	scene.placements.push_back({0, {{5, 0, 2}, {0, 9, 0}, {-2, 0, 5}, {-10, 0, -8}}, {0.7f, 0.3f, 0.6f}});
	scene.placements.push_back({0, {{5, 0, -1}, {0, 6, 0}, {1, 0, 5}, {4, 0, -4}}, {0.4f, 0.8f, 0.6f}});
	Dice dice;
	for (int i = 0; i < 60; ++i) { // Small things strewn about, each turned its own way.
		const float a = dice.between(0, 2 * pi), s = dice.between(0.3f, 1);
		scene.placements.push_back({0, {{s * std::cos(a), 0, s * std::sin(a)}, {0, s, 0}, {-s * std::sin(a), 0, s * std::cos(a)}, {dice.between(-11, 11), 0, dice.between(-11, 11)}}, {0.5f, 0.45f, 0.4f}});
	}
	Options o = quick();
	o.probe_spacing = 2;
	const Tracer world(scene);
	// The light on their sides and tops, path-traced here: the same places for every bake.
	struct Known {
		vec3 at, normal, light;
		std::size_t thing;
	};
	std::vector<Known> known;
	const Suns suns{scene.sun_direction};
	std::uint64_t rays = 0;
	for (std::size_t i = 3; i < scene.placements.size(); ++i) {
		const Transform &t = scene.placements[i].to_world;
		const vec3 middle = t.point({0.5f, 0.5f, 0.5f});
		for (const vec3 side : {t.x, t.x * -1.0f, t.z, t.z * -1.0f, t.y}) {
			const vec3 n = normalize(side), at = middle + side * 0.5f + n * surface_offset;
			Random random(known.size(), 9);
			vec3 sum;
			int backs = 0;
			for (int s = 0; s < 256; ++s) {
				bool back = false;
				const Light l = incoming(world, suns, at, cosine_direction(n, (float(s % 16) + random.unit()) / 16, (float(s / 16) + random.unit()) / 16), 8, random, rays, &back);
				sum += (l.sky + l.sun[0] * 12.0f) * (1.0f / 256);
				backs += back;
			}
			if (backs < 64) { // Not inside another.
				known.push_back({at, n, sum, i});
			}
		}
	}
	const auto off_by = [&](float hold, float rounding) {
		o.grid_hold = hold;
		o.grid_rounding = rounding;
		const Baked b = bake(scene, o);
		const LightGrid grid = light_grid(b.probes, {12, 12, 12}, 1);
		double squares = 0, light = 0;
		for (const Known &k : known) {
			const vec3 d = k.light - look_up(grid, k.at, k.normal);
			squares += double(dot(d, d));
			light += double(dot(k.light, k.light));
		}
		return float(std::sqrt(squares / light));
	};
	const float held = off_by(Options{}.grid_hold, Options{}.grid_rounding), loose = off_by(1e-5f, 0); // Either holds them.
	std::printf("%zu places on small things, off by %.3f of the light; with the probes hardly held %.3f\n", known.size(), double(held), double(loose));
	check(known.size() > 200, "most sides are in the open");
	check(held < 0.2f, "small things get about their own light");
	check(loose > 1.3f * held, "hardly held they do not, so the test can tell");
	// Each with a light of its own.
	o.grid_hold = Options{}.grid_hold;
	o.grid_rounding = Options{}.grid_rounding;
	o.object_size = 1;
	const Baked b = bake(scene, o);
	check(b.objects.size() == scene.placements.size() && !b.objects[0].valid && !b.objects[1].valid && !b.objects[2].valid, "the ground and the buildings are lit from the grid");
	double squares = 0, light = 0;
	bool all = b.objects.size() == scene.placements.size();
	for (const Known &k : known) {
		all = all && b.objects[k.thing].valid;
		if (all) {
			const Probe &own = b.objects[k.thing];
			const vec3 d = k.light - (evaluate(own.sky, k.normal) + evaluate(own.sun, k.normal) * 12.0f);
			squares += double(dot(d, d));
			light += double(dot(k.light, k.light));
		}
	}
	const float by_itself = float(std::sqrt(squares / light));
	std::printf("with a light of their own %.3f\n", double(by_itself));
	check(all, "the small things have a light of their own");
	check(by_itself < 0.6f * held, "which is nearer than the grid");
	Options none = o;
	none.object_size = 0;
	check(bake(scene, none).objects.empty(), "not asked for, there are none");
	check(fingerprint(scene, o) != fingerprint(scene, none), "the size is part of the fingerprint");
	// Nothing but small things, one of them a sheet seen from both sides: nothing is left to fit the grid to.
	Scene few;
	few.sky = {{1, 1, 1}, {1, 1, 1}, {1, 1, 1}};
	few.meshes = {cube_mesh(), {{{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}}, {0, 2, 1, 0, 3, 2}}};
	// The last is buried in the first.
	few.placements = {{0, {}, {1, 1, 1}}, {1, {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 3, 0}}, {1, 1, 1}, true}, {7, {}, {}},
		{0, {{0.2f, 0, 0}, {0, 0.2f, 0}, {0, 0, 0.2f}, {0.4f, 0.4f, 0.4f}}, {1, 1, 1}}};
	Options white = o;
	white.bounces = 100;
	const Baked f = bake(few, white);
	check(f.finished && f.objects.size() == 4 && f.objects[0].valid && f.objects[1].valid && !f.objects[2].valid, "two small things and a placement of nothing");
	check(f.objects.size() == 4 && !f.objects[3].valid, "a buried thing has no light of its own");
	for (const vec3 n : {vec3{0, 1, 0}, vec3{0, -1, 0}}) {
		near_to(evaluate(f.objects[0].sky, n).x, 1, 0.02f, "a white cube in a white sky");
		near_to(evaluate(f.objects[1].sky, n).x, 1, 0.02f, "a white sheet in a white sky, both sides");
	}
	Options other = o;
	other.grid_hold = 0.5f;
	check(fingerprint(scene, o) != fingerprint(scene, other), "the hold is part of the fingerprint");
}

// Light that comes back from a lamp in a shut box, and straight from one, against sums done by hand.
void lamps_case()
{
	// The fall-off is Filament's: over the square of the distance, faded out at the reach, and in a cone by its cosine.
	Lamp lamp;
	lamp.at = {0, 2, 0};
	lamp.reach = 4;
	near_to(falls_on(lamp, {0, 0, 0}), 0.9375f * 0.9375f / 4, 1e-6f, "two metres off, of a reach of four");
	near_to(falls_on(lamp, {0, -2, 0}), 0, 1e-6f, "at the end of its reach");
	lamp.reach = 1000;
	lamp.outer = pi / 3;
	near_to(falls_on(lamp, {0, 0, 0}), 0.25f, 1e-4f, "on the axis of a cone");
	near_to(falls_on(lamp, {3, 1.9f, 0}), 0, 1e-6f, "outside the cone");
	const float c = std::cos(pi / 4), in = (c - 0.5f) / (std::cos(0.5f * pi / 180) - 0.5f);
	near_to(falls_on(lamp, {2, 0, 0}), in * in / 8, 1e-4f, "half way across the cone");

	// A grey box, 4 x 3 x 5 m, shut, reflecting half. All the light that leaves the lamp, 4 pi, is met by the walls again and
	// again: what has bounced adds up to 4 pi (1/2 + 1/4 + ...) = 4 pi, spread over the walls.
	Room box;
	const vec3 half{0.5f, 0.5f, 0.5f};
	const vec3 lo{-2, 0, -2.5f}, hi{2, 3, 2.5f};
	box.boxes = {{{-2.2f, -0.2f, -2.7f}, {2.2f, 0, 2.7f}, half}, {{-2.2f, 3, -2.7f}, {2.2f, 3.2f, 2.7f}, half}, {{-2.2f, 0, -2.7f}, {-2, 3, 2.7f}, half},
		{{2, 0, -2.7f}, {2.2f, 3, 2.7f}, half}, {{-2, 0, -2.7f}, {2, 3, -2.5f}, half}, {{-2, 0, 2.5f}, {2, 3, 2.7f}, half}};
	Scene scene = scene_of(box);
	lamp = {};
	lamp.at = {0.4f, 1.7f, -0.3f};
	lamp.reach = 1000;
	scene.lamps = {lamp, lamp};
	scene.lamps[1].direct = true;
	Options o = quick();
	o.bounces = 20;
	const Baked baked = bake(scene, o);
	check(baked.finished && baked.lamps.size() == 2, "a lamp a layer");
	if (baked.lamps.size() != 2) {
		return;
	}
	const LightLayers layers = light_layers(baked);
	check(layers.layers.size() == 4, "the sky, the sun and two lamps");
	LightGrid grid;
	std::vector<Harmonics> objects;
	const auto mean_over_walls = [&](const std::vector<vec3> &strengths) {
		layers.mix(strengths, grid, objects);
		double sum = 0, area = 0;
		constexpr int across = 40;
		for (int axis = 0; axis < 3; ++axis) {
			for (int end = 0; end < 2; ++end) {
				const vec3 size = hi - lo;
				const float wide[3]{size.x, size.y, size.z}, piece = wide[(axis + 1) % 3] * wide[(axis + 2) % 3] / (across * across);
				for (int i = 0; i < across * across; ++i) {
					float at[3], normal[3]{};
					at[axis] = end ? wide[axis] : 0;
					at[(axis + 1) % 3] = wide[(axis + 1) % 3] * (float(i % across) + 0.5f) / across;
					at[(axis + 2) % 3] = wide[(axis + 2) % 3] * (float(i / across) + 0.5f) / across;
					normal[axis] = end ? -1.0f : 1.0f;
					sum += double(look_up(grid, lo + vec3{at[0], at[1], at[2]}, {normal[0], normal[1], normal[2]}).y * piece);
					area += double(piece);
				}
			}
		}
		return float(sum / area) * pi;
	};
	const float walls = 2 * (4 * 3 + 4 * 5 + 3 * 5), once = 4 * pi / walls; // What the lamp gives straight, on average.
	const vec3 none{0, 0, 0}, one{1, 1, 1};
	near_to(mean_over_walls({none, none, one, none}) / once, 1, 0.03f, "what has bounced in a grey box");
	near_to(mean_over_walls({none, none, none, one}) / once, 2, 0.05f, "with what comes straight from the lamp");
	near_to(mean_over_walls({one, one, none, none}), 0, 2e-3f, "next to no sky or sun in a shut box");
	near_to(mean_over_walls({none, none, one * 3, {0, 2, 0}}) / once, 3 + 4, 0.2f, "lamps add up, each at its own strength");
	const Tracer world(scene);
	ProbeGrid seen = baked.probes;
	for (std::size_t i = 0; i < seen.probes.size(); ++i) {
		seen.probes[i].sun = baked.lamps[1].probes[i];
	}
	const vec3 middle{-0.6f, 1.2f, 0.9f};
	const Probe there = seen.sample([&](vec3 from, vec3 d, float distance) { return world.blocked(from, d, distance); }, middle);
	const vec3 to = lamp.at - middle, d = normalize(to);
	// Of light from one side nine numbers keep 1.0625 times what a surface facing it gets (1/4 + 1/2 + 5/16); with what bounced
	// about as much as on the walls.
	near_to(evaluate(there.sun, d).x * pi, 1.0625f / dot(to, to) + once, 0.15f / dot(to, to), "a probe facing the lamp");
}

// Layers are of one lamp each: baked beside others or alone, near or behind a wall.
void lamp_layers_case()
{
	Scene scene = scene_of(yard());
	Lamp a, b;
	a.at = {-2, 1.2f, 1.6f}; // Beside the thin wall.
	b.at = {1.8f, 1.6f, -1.5f};
	b.size = 0.1f;
	b.direct = true;
	Options o = quick();
	o.object_size = 2.5f; // The block, a metre high.
	scene.lamps = {a, b};
	const Baked both = bake(scene, o);
	scene.lamps = {a};
	const Baked first = bake(scene, o);
	scene.lamps = {b};
	const Baked second = bake(scene, o);
	scene.lamps = {};
	const Baked dark = bake(scene, o);
	check(both.finished && first.finished && second.finished && dark.lamps.empty() && light_layers(dark).layers.size() == 2, "baked");
	const LightLayers together = light_layers(both), alone[2]{light_layers(first), light_layers(second)};
	LightGrid x, y;
	std::vector<Harmonics> of_x, of_y;
	for (std::size_t l = 0; l < 2; ++l) {
		std::vector<vec3> strengths(4);
		strengths[2 + l] = {1, 1, 1};
		together.mix(strengths, x, of_x);
		alone[l].mix({{}, {}, {1, 1, 1}}, y, of_y);
		int bright = 0;
		for (int i = 0; i < 2000; ++i) {
			bright += look_up(x, {-2.7f + 0.0028f * float(i), 0, 2 - 0.002f * float(i)}, {0, 1, 0}).x > 0;
		}
		check(bright > 1000, "the lamp lights the floor");
		check(x.light.size() == y.light.size() && std::memcmp(x.light.data(), y.light.data(), x.light.size() * sizeof x.light[0]) == 0, "a lamp's layer is its own");
		check(of_x.size() == 1 && of_y.size() == 1, "the block has a light of its own");
		if (of_x.size() == 1 && of_y.size() == 1) {
			check(std::memcmp(of_x.data(), of_y.data(), sizeof of_x[0]) == 0 && evaluate(of_x[0], {0, 1, 0}).x > 0, "and so is the lamp's light on it");
		}
	}
	for (std::size_t l = 0; l < 2; ++l) {
		check(std::memcmp(together.layers[l].grid.data(), light_layers(dark).layers[l].grid.data(), x.light.size() * sizeof x.light[0]) == 0, "sky and sun are as they were without lamps");
	}
	scene.lamps = {a, b};
	Options one = o, many = o;
	one.threads = 1, many.threads = 7;
	const LightLayers p = light_layers(bake(scene, one)), q = light_layers(bake(scene, many));
	check(std::memcmp(p.layers[3].grid.data(), q.layers[3].grid.data(), p.layers[3].grid.size() * sizeof p.layers[3].grid[0]) == 0, "the same with one thread and with many");
	const std::size_t before = fingerprint(scene, o);
	scene.lamps[1].size = 0.2f;
	check(before != fingerprint(scene, o), "a lamp is part of the fingerprint");
	scene.lamps.resize(5);
	bool refused = false;
	try {
		(void)bake(scene, o);
	} catch (const std::exception &) {
		refused = true;
	}
	check(refused, "too many lamps are refused");
}

} // namespace

int main(int argc, char **argv)
{
	const struct {
		const char *name;
		void (*run)();
	} cases[]{{"rays", rays_case}, {"turned", turned_case}, {"tree", tree_case}, {"same_light", same_light_case}, {"by_hand", by_hand_case}, {"repeatable", repeatable_case},
		{"small_things", small_things_case}, {"rounding", rounding_case}, {"lamps", lamps_case}, {"lamp_layers", lamp_layers_case}};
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
