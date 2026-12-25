#include "room.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

namespace aif {

using namespace rimgui::rt;

namespace {
const char *const box_mesh = "Room box";
const char *const ball_mesh = "Room ball";
} // namespace

void make_room(Scene &scene, bool balls)
{
	const auto cube = std::make_shared<Mesh>(make_cube(), box_mesh);
	const auto sphere = std::make_shared<Mesh>(make_sphere(), ball_mesh);
	const auto add = [&](std::string name, std::shared_ptr<Mesh> mesh, vec3 centre, vec3 size, vec3 albedo) {
		Object o;
		o.name = std::move(name);
		o.mesh = std::move(mesh);
		o.position = centre;
		o.scale = size;
		o.material.albedo = albedo;
		o.material.roughness = 1;
		scene.objects.push_back(std::move(o));
	};
	const auto box = [&](std::string name, vec3 lo, vec3 hi, vec3 albedo) { add(std::move(name), cube, (lo + hi) * 0.5f, hi - lo, albedo); };
	const vec3 white{0.75f, 0.74f, 0.70f}, wood{0.45f, 0.30f, 0.18f}, red{0.62f, 0.08f, 0.06f}, green{0.12f, 0.42f, 0.16f};
	const vec3 concrete{0.40f, 0.40f, 0.38f}, dark{0.20f, 0.13f, 0.08f};

	box("Ground", {-8, -0.4f, -9}, {9, -0.2f, 9}, concrete);
	box("Floor", {-3.2f, -0.2f, -4.2f}, {3.2f, 0, 4.2f}, wood);
	box("Ceiling", {-3.2f, 3, -4.2f}, {3.2f, 3.2f, 4.2f}, white);
	box("Left wall", {-3.2f, 0, -4.2f}, {-3, 3, 4.2f}, red);
	box("Far wall", {-3, 0, -4.2f}, {3.2f, 3, -4}, green);
	// The window's wall, towards the sun.
	box("Window wall, below", {3, 0, -4}, {3.2f, 0.8f, 4.2f}, white);
	box("Window wall, above", {3, 2.5f, -4}, {3.2f, 3, 4.2f}, white);
	box("Window wall, far", {3, 0.8f, -4}, {3.2f, 2.5f, 0.2f}, white);
	box("Window wall, near", {3, 0.8f, 2.6f}, {3.2f, 2.5f, 4.2f}, white);
	// The doorway's wall, behind the camera.
	box("Door wall, left", {-3, 0, 4}, {-0.6f, 3, 4.2f}, white);
	box("Door wall, right", {0.6f, 0, 4}, {3, 3, 4.2f}, white);
	box("Door wall, above", {-0.6f, 2.2f, 4}, {0.6f, 3, 4.2f}, white);
	// A wall across, with a gap: behind it only bounced light arrives.
	box("Partition", {-3, 0, -1.4f}, {0.8f, 3, -1.2f}, white);
	box("Crate", {-2.3f, 0, 0.2f}, {-1.4f, 0.9f, 1.1f}, dark);
	box("Table top", {0.3f, 0.72f, 1.5f}, {1.9f, 0.8f, 2.3f}, wood);
	box("Table leg 1", {0.35f, 0, 1.55f}, {0.43f, 0.72f, 1.63f}, dark);
	box("Table leg 2", {1.77f, 0, 1.55f}, {1.85f, 0.72f, 1.63f}, dark);
	box("Table leg 3", {0.35f, 0, 2.17f}, {0.43f, 0.72f, 2.25f}, dark);
	box("Table leg 4", {1.77f, 0, 2.17f}, {1.85f, 0.72f, 2.25f}, dark);
	box("Shelf", {-3, 0, -3.6f}, {-2.5f, 1.8f, -2.2f}, wood);
	box("Wall outside", {7.5f, -0.2f, -9}, {7.8f, 1.6f, 9}, white);

	const vec3 grey{0.7f, 0.7f, 0.7f};
	if (balls) {
		add("Ball in the light", sphere, {-0.4f, 0.4f, 0.4f}, {0.8f, 0.8f, 0.8f}, grey);
		add("Ball in the back room", sphere, {1.7f, 0.4f, -2.6f}, {0.8f, 0.8f, 0.8f}, grey);
		add("Ball outside", sphere, {5.2f, 0.3f, 1.2f}, {1, 1, 1}, grey);
	}

	scene.sun.azimuth_degrees = 78;
	scene.sun.elevation_degrees = 34;
	scene.sun.intensity = 12;
	scene.sun.ambient = 1;
}

void place_camera(OrbitCamera &camera, float &exposure_ev)
{
	camera.target = {0.1f, 1.25f, -1.0f};
	camera.distance = 4.7f;
	camera.yaw = 0;
	camera.pitch = 0.06f;
	camera.vertical_fov = 62 * pi / 180;
	exposure_ev = 1;
}

SceneView view_of(const Scene &scene)
{
	SceneView out;
	out.room.sun_direction = scene.sun.direction();
	out.room.sky = {scene.sun.sky, scene.sun.horizon, scene.sun.ground};
	out.sun = scene.sun.color * scene.sun.intensity;
	out.sky_strength = scene.sun.ambient;
	for (const Object &o : scene.objects) {
		if (!o.visible || !o.mesh) {
			continue;
		}
		const vec3 size{std::fabs(o.scale.x), std::fabs(o.scale.y), std::fabs(o.scale.z)};
		if (o.mesh->name() == box_mesh) {
			if (length(o.rotation_degrees) == 0 && std::min({size.x, size.y, size.z}) > 1e-3f) {
				out.room.boxes.push_back({o.position - size * 0.5f, o.position + size * 0.5f, o.material.albedo});
			}
		} else if (o.mesh->name() == ball_mesh) {
			out.balls.push_back({o.position, o.material.albedo, size.x * 0.5f});
		}
	}
	return out;
}

} // namespace aif
