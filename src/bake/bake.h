#pragma once
// The baker: light that has bounced, computed once on the CPU and kept in a lightmap (for what stands still) and a grid
// of probes (for what moves). No graphics API.
//
// The room is made of axis-aligned boxes with Lambert surfaces, lit by a sun (a direction) and a sky (a gradient).
// Everything baked is kept in two layers, which add up exactly because light is linear:
//   sky   the sky's light, arriving directly and after bounces, for the sky's colours as they were when baked
//   sun   the sun's light after at least one bounce, for a white sun of irradiance 1 (its direct light is left to the
//         renderer's shadow map)
// so a renderer can change the sun's colour and strength and the sky's strength without baking again. A new sun
// direction, new sky colours, or a box or colour changed needs a new bake.
//
// Values are irradiance / pi: what a white Lambert surface reflects. The colour drawn is albedo * value.
#include <rimgui/rt/math.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace aif::bake {

using rimgui::rt::vec2;
using rimgui::rt::vec3;

struct Box {
	vec3 lo, hi, albedo;
};

struct Sky {
	vec3 zenith{0.25f, 0.45f, 0.85f}, horizon{0.62f, 0.68f, 0.78f}, ground{0.22f, 0.19f, 0.16f};
	// The sky's radiance along a unit direction (shaders/room_sky.glsl has the same function).
	vec3 radiance(vec3 direction) const;
};

struct Room {
	std::vector<Box> boxes;
	vec3 sun_direction{0, 1, 0}; // Towards the sun, unit length.
	Sky sky;
	bool inside_a_box(vec3 point) const;
	// Whether anything is between a point and `distance` along the unit `direction`.
	bool blocked(vec3 point, vec3 direction, float distance = 1e30f) const;
};

struct Options {
	float texels_per_metre = 12;
	int samples = 512;        // Paths a texel; rounded down to the square of an even number.
	bool smooth = true;       // Average neighbouring texels whose difference is no more than their noise.
	int probe_samples = 1024; // Paths a probe; rounded down to a square number.
	int bounces = 8;
	float probe_spacing = 0.5f;
	vec3 probe_shift{0, 0, 0}; // Moves the grid by parts of the spacing, 0 to 1: where walls fall between probes is luck.
	// The grid as every pixel reads it (light_grid.h).
	float grid_off_surface = 0.5f; // From a surface to where its light is looked up, in parts of the spacing.
	bool grid_fit = true;          // Fit it to the light on the surfaces; off, it is the probes as they are, and leaks.
	int threads = 0; // 0: one less than the machine has.
};

// The part of the lightmap one face of one box has. Its first and last texels' centres lie on the face's edges, and one
// more texel all round repeats them, so bilinear filtering never reaches another chart.
struct Chart {
	int box = 0, face = 0; // Faces: 0 +x, 1 -x, 2 +y, 3 -y, 4 +z, 5 -z.
	int x = 0, y = 0, width = 0, height = 0;
};

struct Lightmap {
	int width = 0, height = 0;
	std::vector<vec3> sky, sun;
	std::vector<Chart> charts; // Six a box, in order: charts[box * 6 + face].
};

// Irradiance / pi round a normal n, as second-order spherical harmonics in polynomial form (Filament's order):
//   c0 + c1 y + c2 z + c3 x + c4 yx + c5 yz + c6 (3zz - 1) + c7 zx + c8 (xx - yy)
using Harmonics = std::array<vec3, 9>;
vec3 evaluate(const Harmonics &sh, vec3 normal);

struct Probe {
	Harmonics sky{}, sun{};
	bool valid = false; // False inside a box.
};

struct ProbeGrid {
	vec3 origin;
	float spacing = 1;
	int nx = 0, ny = 0, nz = 0;
	std::vector<Probe> probes; // x fastest, then y, then z.
	// The same for pixels, which cannot test what they see (light_grid.h).
	std::vector<Probe> fitted;
	float off_surface = 0; // In metres.
	vec3 position(int x, int y, int z) const;
	// The light at a point: the eight probes round it, leaving out those inside boxes and those the point cannot see
	// (through a wall), which is what keeps light from leaking between rooms.
	Probe sample(const Room &room, vec3 point) const;
};

struct Baked {
	Lightmap lightmap;
	ProbeGrid probes;
	double seconds = 0;
	std::uint64_t rays = 0;
	std::size_t fingerprint = 0; // Of the room and the options it was baked from.
	bool finished = false;       // False when cancelled.
};

std::size_t fingerprint(const Room &, const Options &);
// The same room and options always give the same result, whatever the number of threads. Throws when the probe grid would be
// too large.
Baked bake(const Room &, const Options &, const std::atomic<bool> *cancel = nullptr, std::atomic<float> *progress = nullptr);

// A face's geometry: point(u, v) for u, v in 0..1 is origin + u * edge_u + v * edge_v.
struct Face {
	vec3 origin, edge_u, edge_v, normal;
};
Face face_of(const Box &, int face); // cross(edge_u, edge_v) points along the normal.
// Where a face's corner (u, v) is in the lightmap, 0..1 across the whole map.
vec2 lightmap_uv(const Lightmap &, const Chart &, float u, float v);

// The sky's own light round a normal with nothing in the way: what one ambient light for a whole scene holds.
Harmonics open_sky(const Sky &);

} // namespace aif::bake
