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
	const RoomLayout room = room_layout();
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
	for (const auto &[name, box] : room.boxes) {
		add(name, cube, (box.lo + box.hi) * 0.5f, box.hi - box.lo, box.albedo);
	}
	if (balls) {
		for (const auto &[name, ball] : room.balls) {
			const float size = ball.radius * 2;
			add(name, sphere, ball.centre, {size, size, size}, ball.albedo);
		}
	}
	scene.sun.azimuth_degrees = room.sun_azimuth_degrees;
	scene.sun.elevation_degrees = room.sun_elevation_degrees;
	scene.sun.color = room.sun_colour;
	scene.sun.intensity = room.sun_intensity;
	scene.sun.ambient = room.sky_strength;
}

void place_camera(OrbitCamera &camera, float &exposure_ev)
{
	const RoomLayout room = room_layout();
	camera.target = room.target;
	camera.distance = room.distance;
	camera.yaw = room.yaw;
	camera.pitch = room.pitch;
	camera.vertical_fov = room.vertical_fov_degrees * pi / 180;
	exposure_ev = room.exposure_ev;
}

SceneView view_of(const Scene &scene)
{
	SceneView out;
	out.room.sun_direction = scene.sun.direction();
	Sun level = scene.sun; // The arc the sun is on, which its direction no longer tells when it is straight overhead.
	level.elevation_degrees = 0;
	out.room.sun_arc = bake::sun_azimuth(level.direction());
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
