#include "scene_reference.h"

#include "bake/parts.h"
#include "bake/paths.h"

#include <algorithm>
#include <array>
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

namespace {

void add(Picture &to, const Picture &from, vec3 strength)
{
	for (std::size_t i = 0; i < to.rgba.size(); i += 4) {
		to.rgba[i] += from.rgba[i] * strength.x;
		to.rgba[i + 1] += from.rgba[i + 1] * strength.y;
		to.rgba[i + 2] += from.rgba[i + 2] * strength.z;
		to.rgba[i + 3] = from.rgba[i + 3];
	}
}

} // namespace

TracedLayers trace_layers(const bake::Scene &scene, const Eye &eye, int width, int height, int paths, std::uint32_t seed)
{
	const bake::Tracer world(scene);
	const bake::Suns suns{rimgui::rt::normalize(scene.sun_direction)};
	const int side = bake::square_root(paths);
	const float aspect = float(width) / float(height);
	const Picture black{width, height, std::vector<float>(std::size_t(width) * std::size_t(height) * 4)};
	const std::vector<bake::Lamp> lamps(scene.lamps.begin(), scene.lamps.begin() + std::ptrdiff_t(std::min(scene.lamps.size(), std::size_t(bake::max_lamps))));
	TracedLayers out{black, black, black, std::vector<TracedLayers::OfLamp>(lamps.size(), {black, black})};
	const int threads = std::max(1, int(std::thread::hardware_concurrency()) - 1);
	bake::parallel(height, threads, nullptr, [&](int y) {
		std::uint64_t rays = 0;
		for (int x = 0; x < width; ++x) {
			const std::size_t pixel = std::size_t(y) * std::size_t(width) + std::size_t(x);
			bake::Random random(pixel, seed);
			vec3 sky{0, 0, 0}, sun_direct{0, 0, 0}, sun_bounced{0, 0, 0};
			std::array<vec3, bake::max_lamps> lamp_direct{}, lamp_bounced{};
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
					sun_direct += hit.albedo * (to_sun / rimgui::rt::pi);
				}
				const float r1 = (float(s % side) + random.unit()) / float(side), r2 = (float(s / side) + random.unit()) / float(side);
				const bake::Light light = bake::incoming(world, suns, at, bake::cosine_direction(hit.normal, r1, r2), 8, random, rays, nullptr, lamps);
				sky += hit.albedo * light.sky;
				sun_bounced += hit.albedo * light.sun[0];
				for (std::size_t l = 0; l < lamps.size(); ++l) {
					lamp_bounced[l] += hit.albedo * light.lamps[l];
					lamp_direct[l] += hit.albedo * (bake::straight_from(world, lamps[l], at, hit.normal, random, rays) / rimgui::rt::pi);
				}
			}
			const float part = 1.0f / float(side * side);
			const auto put = [&](Picture &p, vec3 c) {
				const float values[4]{c.x * part, c.y * part, c.z * part, float(met) * part};
				std::copy(values, values + 4, p.rgba.begin() + std::ptrdiff_t(pixel * 4));
			};
			put(out.sky, sky);
			put(out.sun_direct, sun_direct);
			put(out.sun_bounced, sun_bounced);
			for (std::size_t l = 0; l < lamps.size(); ++l) {
				put(out.lamps[l].direct, lamp_direct[l]);
				put(out.lamps[l].bounced, lamp_bounced[l]);
			}
		}
	});
	return out;
}

Picture TracedLayers::mix(vec3 sun, float sky_strength, const std::vector<vec3> &intensities, bool only_bounced) const
{
	Picture out{sky.width, sky.height, std::vector<float>(sky.rgba.size())};
	add(out, sky, vec3{1, 1, 1} * sky_strength);
	add(out, sun_bounced, sun);
	if (!only_bounced) {
		add(out, sun_direct, sun);
	}
	for (std::size_t l = 0; l < std::min(lamps.size(), intensities.size()); ++l) {
		add(out, lamps[l].bounced, intensities[l]);
		if (!only_bounced) {
			add(out, lamps[l].direct, intensities[l]);
		}
	}
	return out;
}

Reference trace_picture(const bake::Scene &scene, vec3 sun, float sky_strength, const Eye &eye, int width, int height, int paths)
{
	bake::Scene dark = scene;
	dark.lamps.clear();
	const TracedLayers layers = trace_layers(dark, eye, width, height, paths);
	Reference out;
	out.bounced = layers.mix(sun, sky_strength, {}, true);
	out.direct = {width, height, std::vector<float>(out.bounced.rgba.size())};
	add(out.direct, layers.sun_direct, sun);
	return out;
}

} // namespace aif
