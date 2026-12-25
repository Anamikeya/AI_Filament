#pragma once
// The path tracing the baker's files share: one path's light, whatever the world is made of.
#include "bake/scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aif::bake {

constexpr float surface_offset = 1e-3f; // Rays start this far off a surface, in metres.

using Suns = std::vector<vec3>; // Towards the sun, for each of its places baked.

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

inline void basis(vec3 n, vec3 &t, vec3 &b) // Duff et al. 2017
{
	const float sign = std::copysign(1.0f, n.z), a = -1 / (sign + n.z), c = n.x * n.y * a;
	t = {1 + sign * n.x * n.x * a, sign * c, -sign * n.x};
	b = {c, sign + n.y * n.y * a, -n.y};
}

inline vec3 cosine_direction(vec3 n, float r1, float r2)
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
// the sun are its own. A World has see(o, d), blocked(o, d) and sky(d). `first_back`: set when the first thing met was a
// solid from inside, which tells a place inside something from one outside.
template <typename World>
Light incoming(const World &world, const Suns &suns, vec3 o, vec3 d, int bounces, Random &random, std::uint64_t &rays, bool *first_back = nullptr)
{
	Light out;
	vec3 throughput{1, 1, 1};
	for (int bounce = 0;; ++bounce) {
		++rays;
		const Seen hit = world.see(o, d);
		if (bounce == 0 && first_back) {
			*first_back = hit.any && (hit.back || hit.dead);
		}
		if (!hit.any) {
			out.sky += throughput * world.sky(d);
			return out;
		}
		if (hit.dead || bounce >= bounces) {
			return out;
		}
		throughput = throughput * hit.albedo;
		o = o + d * hit.t + hit.normal * surface_offset;
		for (std::size_t s = 0; s < suns.size(); ++s) {
			const float to_sun = dot(hit.normal, suns[s]);
			if (to_sun > 0) {
				++rays;
				if (!world.blocked(o, suns[s])) {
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

inline int square_root(int samples)
{
	return std::max(1, int(std::sqrt(double(std::max(samples, 1))) + 1e-6));
}

} // namespace aif::bake
