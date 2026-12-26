#include "district.h"

#include <cmath>
#include <cstdint>

namespace aif {

using namespace bake;

namespace {

struct Dice {
	std::uint32_t state = 2024;
	float unit()
	{
		state = state * 1664525u + 1013904223u;
		return float(state >> 8) * (1.0f / 16777216.0f);
	}
	float between(float lo, float hi) { return lo + (hi - lo) * unit(); }
};

} // namespace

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

Scene make_district(float side, int rings)
{
	Scene scene;
	scene.meshes = {cube_mesh(), ball_mesh(rings)};
	scene.sun_direction = normalize({0.5f, 0.8f, 0.4f});
	Dice dice;
	const float half = side / 2;
	scene.placements.push_back({0, {{side, 0, 0}, {0, 1, 0}, {0, 0, side}, {-half, -1, -half}}, {0.4f, 0.4f, 0.4f}});
	// A block of buildings every 30 m, each turned its own way; 20,000 small things between them on a district 300 m wide.
	const int blocks = int(side / 30);
	for (int z = 0; z < blocks; ++z) {
		for (int x = 0; x < blocks; ++x) {
			const float a = dice.between(0, 2 * pi), w = dice.between(10, 20), d = dice.between(10, 20), h = dice.between(6, 45);
			const float c = std::cos(a), s = std::sin(a);
			Transform t{{c * w, 0, -s * w}, {0, h, 0}, {s * d, 0, c * d}, {-half + 15 + 30 * float(x), 0, -half + 15 + 30 * float(z)}};
			t.origin = t.origin - (t.x + t.z) * 0.5f;
			scene.placements.push_back({0, t, {dice.between(0.3f, 0.8f), dice.between(0.3f, 0.8f), dice.between(0.3f, 0.8f)}});
		}
	}
	const int things = int(20000 * double(side) * double(side) / 90000);
	for (int i = 0; i < things; ++i) {
		const float r = dice.between(0.2f, 0.8f);
		scene.placements.push_back({1, {{r, 0, 0}, {0, r, 0}, {0, 0, r}, {dice.between(-half, half), r * 0.8f, dice.between(-half, half)}}, {0.5f, 0.45f, 0.4f}});
	}
	return scene;
}

} // namespace aif
