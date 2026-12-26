#include "scene_reference.h"

#include "bake/parts.h"
#include "bake/paths.h"

#include <algorithm>
#include <cmath>
#include <thread>

namespace aif {

using rimgui::rt::vec3;

vec3 Eye::through(float across, float up, float aspect) const
{
	const vec3 forward = rimgui::rt::normalize(to - from), right = rimgui::rt::normalize(rimgui::rt::cross(forward, {0, 1, 0}));
	const vec3 above = rimgui::rt::cross(right, forward);
	const float tall = std::tan(vertical_fov_degrees * rimgui::rt::pi / 360);
	return rimgui::rt::normalize(forward + right * (across * tall * aspect) + above * (up * tall));
}

Reference trace_picture(const bake::Scene &scene, vec3 sun, float sky_strength, const Eye &eye, int width, int height, int paths)
{
	const bake::Tracer world(scene);
	const bake::Suns suns{rimgui::rt::normalize(scene.sun_direction)};
	const int side = bake::square_root(paths);
	const float aspect = float(width) / float(height);
	const std::vector<float> black(std::size_t(width) * std::size_t(height) * 4);
	Reference out{{width, height, black}, {width, height, black}};
	const int threads = std::max(1, int(std::thread::hardware_concurrency()) - 1);
	bake::parallel(height, threads, nullptr, [&](int y) {
		std::uint64_t rays = 0;
		for (int x = 0; x < width; ++x) {
			const std::size_t pixel = std::size_t(y) * std::size_t(width) + std::size_t(x);
			bake::Random random(pixel, 7);
			vec3 direct{0, 0, 0}, bounced{0, 0, 0};
			int met = 0;
			for (int s = 0; s < side * side; ++s) {
				const float across = (float(x) + random.unit()) / float(width) * 2 - 1, up = (float(y) + random.unit()) / float(height) * 2 - 1;
				const vec3 d = eye.through(across, up, aspect);
				const bake::Seen hit = world.see(eye.from, d);
				if (!hit.any || hit.dead) {
					continue;
				}
				++met;
				const vec3 at = eye.from + d * hit.t + hit.normal * bake::surface_offset;
				const float to_sun = rimgui::rt::dot(hit.normal, suns[0]);
				if (to_sun > 0 && !world.blocked(at, suns[0])) {
					direct += hit.albedo * sun * (to_sun / rimgui::rt::pi);
				}
				const float r1 = (float(s % side) + random.unit()) / float(side), r2 = (float(s / side) + random.unit()) / float(side);
				const bake::Light light = bake::incoming(world, suns, at, bake::cosine_direction(hit.normal, r1, r2), 8, random, rays);
				bounced += hit.albedo * (light.sky * sky_strength + light.sun[0] * sun);
			}
			const float part = 1.0f / float(side * side);
			const auto put = [&](Picture &p, vec3 c) {
				const float values[4]{c.x * part, c.y * part, c.z * part, float(met) * part};
				std::copy(values, values + 4, p.rgba.begin() + std::ptrdiff_t(pixel * 4));
			};
			put(out.direct, direct);
			put(out.bounced, bounced);
		}
	});
	return out;
}

} // namespace aif
