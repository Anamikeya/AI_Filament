#pragma once
// Baked light that every pixel can read at its own place, from one 3D texture: what the texture holds, with no graphics
// API. For what stands still, in place of a lightmap: it needs no second texture coordinates and no texture of its own a
// model. What moves takes its light from ProbeGrid::sample, as with a lightmap.
//
// A pixel cannot test which probes it can see, as ProbeGrid::sample does, so the probes as they are would leak through
// walls. The light on every surface is known, though, from the lightmap. So the grid's values are not what its probes see,
// but those with which the pixels' own lookup gives the known light back best (least squares). It works through thin walls
// because their two sides face opposite ways, and a probe holds other light for each way.
#include "bake/bake.h"

#include <array>
#include <vector>

namespace aif::bake {

struct LightGrid {
	vec3 origin;
	float spacing = 1;
	int nx = 0, ny = 0, nz = 0;
	float off_surface = 0; // Metres from a surface, along its normal, to where its light is looked up.
	// A texture of nx by 3 ny by nz texels: three slabs one above the other, red, green and blue, each as two bands of
	// harmonics, (constant, y, z, x). Upwards, because levels are wide and not tall, and a texture's sides are limited.
	std::vector<std::array<float, 4>> light;
	std::size_t texel(int x, int y, int z, int colour) const
	{
		return std::size_t(x) + std::size_t(nx) * (std::size_t(y + ny * colour) + std::size_t(3 * ny) * std::size_t(z));
	}
	// Whether a graphics card whose 3D textures may be `limit` texels a side can hold it.
	bool fits(std::size_t limit) const { return std::size_t(nx) <= limit && std::size_t(ny) * 3 <= limit && std::size_t(nz) <= limit; }
};

// The light known at a place on a surface: its two layers, and the area it stands for, in square metres.
struct SurfaceLight {
	vec3 at, normal;
	float area = 0;
	vec3 sky, sun;
};
// Makes ProbeGrid::fitted from the light on surfaces and the probes' two layers. `sun_only`: the sky's fit is not worked
// out (and what `fitted` holds of the sky is not to be used). `dark`: light below this many times the mean counts as dark.
// False when cancelled.
bool make_pixel_grid(const std::vector<SurfaceLight> &, const Options &, ProbeGrid &, int threads, const std::atomic<bool> *cancel, bool sun_only = false,
	double dark = 0.3);
// The same, with the light on the surfaces taken from a room's lightmap. `lit`: which texels hold light of their own.
// Makes ProbeGrid::fitted from the lightmap's and the probes' two layers. `lit`: which texels hold light of their own.
// `sun_only`: the sky's fit is not worked out (and what `fitted` holds of the sky is not to be used). False when cancelled.
bool make_pixel_grid(const Room &, const Options &, const Lightmap &, const std::vector<char> &lit, ProbeGrid &, int threads, const std::atomic<bool> *cancel,
	bool sun_only = false);
// Both layers added up for one sun and sky.
LightGrid light_grid(const ProbeGrid &, vec3 sun, float sky_strength);
// A scene's baked light as parts that add up, to be mixed again whenever a lamp is switched or the sun changes: what a
// program that draws it needs of a bake. The first is the sky's, the second the sun's (for the sun it is made for now),
// then each lamp's.
struct LightLayers {
	struct Layer {
		std::vector<std::array<float, 4>> grid; // As LightGrid::light.
		std::vector<Harmonics> objects;         // Of the things with a light of their own, in the order of `own`.
	};
	LightGrid shape;                // Its numbers; no light.
	std::vector<std::uint32_t> own; // Which placements those things are.
	std::vector<Layer> layers;
	// How much there is of each layer, by colour: the sky's strength, the sun's irradiance, a lamp's intensity. A layer without
	// one is left out. `grid` and `objects` are filled anew.
	void mix(const std::vector<vec3> &strengths, LightGrid &grid, std::vector<Harmonics> &objects) const;
};
LightLayers light_layers(const Baked &);
// What a pixel at a point on a surface gets, irradiance / pi: materials/grid.mat does the same.
vec3 look_up(const LightGrid &, vec3 point, vec3 normal);

} // namespace aif::bake
