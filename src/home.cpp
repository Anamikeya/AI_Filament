#include "home.h"

#include "district.h"

namespace aif {

using namespace bake;

Scene make_home()
{
	Scene scene;
	scene.meshes = {cube_mesh(), ball_mesh(8)};
	scene.sun_direction = normalize({0.6f, 0.55f, 0.25f}); // Through the window, on to the floor.
	const auto box = [&](vec3 lo, vec3 hi, vec3 albedo) {
		const vec3 size = hi - lo;
		scene.placements.push_back({0, {{size.x, 0, 0}, {0, size.y, 0}, {0, 0, size.z}, lo}, albedo});
	};
	const vec3 plaster{0.75f, 0.73f, 0.68f}, wood{0.45f, 0.30f, 0.18f}, dark{0.20f, 0.13f, 0.08f}, blue{0.16f, 0.26f, 0.42f}, green{0.25f, 0.42f, 0.26f}, concrete{0.4f, 0.4f, 0.38f};

	box({-7, -0.4f, -8}, {8, -0.2f, 8}, concrete); // Outside.
	box({-3.2f, -0.2f, -4.2f}, {3.2f, 0, 4.35f}, wood);
	box({-3.2f, 2.7f, -4.2f}, {3.2f, 2.9f, 4.35f}, plaster);
	box({-3.2f, 0, -4.2f}, {-3, 2.7f, 4.35f}, plaster);
	box({-3, 0, -4.2f}, {3, 2.7f, -4}, green);
	box({-3, 0, 4.15f}, {3, 2.7f, 4.35f}, plaster);
	// The window's wall, towards the sun: a window 2 m wide.
	box({3, 0, -4.2f}, {3.2f, 0.9f, 4.35f}, plaster);
	box({3, 2.2f, -4.2f}, {3.2f, 2.7f, 4.35f}, plaster);
	box({3, 0.9f, -4.2f}, {3.2f, 2.2f, -2.6f}, plaster);
	box({3, 0.9f, -0.6f}, {3.2f, 2.2f, 4.35f}, plaster);
	// Between the rooms, with the doorway.
	box({-3, 0, 1}, {-0.5f, 2.7f, 1.15f}, plaster);
	box({0.4f, 0, 1}, {3, 2.7f, 1.15f}, plaster);
	box({-0.5f, 2.05f, 1}, {0.4f, 2.7f, 1.15f}, plaster);

	// The living room.
	box({-2.6f, 0, -1.6f}, {-1.8f, 0.42f, 0.3f}, blue); // A sofa against the left wall.
	box({-2.98f, 0, -1.6f}, {-2.6f, 0.85f, 0.3f}, blue);
	box({-0.7f, 0.42f, -1.3f}, {0.5f, 0.48f, -0.6f}, wood); // A low table.
	for (const float x : {-0.66f, 0.40f}) {
		for (const float z : {-1.26f, -0.70f}) {
			box({x, 0, z}, {x + 0.06f, 0.42f, z + 0.06f}, dark);
		}
	}
	box({-1.2f, 0, -3.98f}, {0.2f, 0.9f, -3.5f}, wood); // The chest.
	box({-2.9f, 0, -3.9f}, {-2.3f, 0.6f, -3.3f}, dark); // The small table with the lamp.
	box({1.2f, 0, -3.98f}, {2.6f, 0.04f, -3.65f}, wood); // Shelves.
	for (const float y : {0.6f, 1.2f, 1.8f}) {
		box({1.2f, y, -3.98f}, {2.6f, y + 0.04f, -3.65f}, wood);
	}
	box({1.16f, 0, -3.98f}, {1.2f, 1.84f, -3.65f}, wood);
	box({2.6f, 0, -3.98f}, {2.64f, 1.84f, -3.65f}, wood);
	// The store room.
	box({-2.9f, 0, 3.4f}, {-2.1f, 0.8f, 4.1f}, dark);
	box({1.4f, 0, 2.9f}, {2.2f, 0.7f, 3.7f}, wood);
	box({1.55f, 0.7f, 3.05f}, {2.05f, 1.15f, 3.5f}, dark);
	scene.placements.push_back({1, {{0.25f, 0, 0}, {0, 0.25f, 0}, {0, 0, 0.25f}, {-0.9f, 0.25f, 3.2f}}, {0.62f, 0.1f, 0.07f}});

	Lamp ceiling;
	ceiling.at = {0, 2.2f, -1.4f};
	ceiling.size = 0.12f;
	Lamp table;
	table.at = {-2.6f, 1.0f, -3.6f};
	table.reach = 7;
	table.size = 0.08f;
	scene.lamps = {ceiling, table};
	return scene;
}

} // namespace aif
