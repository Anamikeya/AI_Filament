#pragma once
// A baker's scene of triangle meshes drawn by Filament, off screen: the sun in real time with its shadow map, all other
// light from the scene's light grid, or from one ambient light for the whole scene to compare with.
#include "bake/light_grid.h"
#include "bake/scene.h"
#include "picture.h"
#include "scene_reference.h"

#include <filament/Engine.h>
#include <filament/SwapChain.h>

#include <functional>
#include <memory>
#include <vector>

namespace aif {

// Something that moves: the bake does not know of it. The grid is fitted to what stands still and is wrong for it, so its
// light comes from the probes it can see (ProbeGrid::sample), once an object. It keeps some of the baked light from what is
// near it (materials/occlusion.glsl); the first eight do.
struct Mover {
	rimgui::rt::vec3 centre, albedo;
	float radius = 1;
	bake::Harmonics light{}; // Sun and sky added up.
};

enum class MeshLight {
	Grid,     // Every pixel reads the grid at its own place (materials/grid.mat); what moves, as Mover says (probe.mat).
	OneLight, // The open sky's light, the same everywhere, times `ambient`.
	Nothing,  // Only the sun.
};

struct MeshShot {
	MeshLight light = MeshLight::Grid;
	bool sun = true;
	rimgui::rt::vec3 ambient{1, 1, 1};
	float shadow_distance = 120;
	int width = 960, height = 540;
};

// What a frame costs, in milliseconds: the median of its frames, but for the graphics card. The three run beside each other in a game, so the slowest
// sets the frame rate.
struct FrameCost {
	double app = 0;     // On the thread that calls Filament: what is seen, sorted.
	double backend = 0; // On Filament's own thread, which talks to the graphics driver.
	double gpu = 0;     // On the graphics card, by its own clock: the frame a tenth of them are faster than.
	int frames = 0;     // How many of each kind were timed, the fewer of the two.
};

class MeshView {
public:
	// `file`: the bytes of a material by name ("grid.filamat"). `sun`: its irradiance facing it. Surfaces are drawn flat, as
	// the baker takes them. `objects`: Baked::objects, for placements with a light of their own; may be empty. Throws when something cannot be made, and for placements that are two-sided: not drawn yet.
	MeshView(filament::Engine &, const bake::Scene &, bake::LightGrid, const std::vector<bake::Probe> &objects, rimgui::rt::vec3 sun, float sky_strength, const std::vector<Mover> &,
		const std::function<std::vector<char>(const char *)> &file);
	~MeshView();
	MeshView(const MeshView &) = delete;
	MeshView &operator=(const MeshView &) = delete;

	Picture take_picture(const Eye &, const MeshShot &);
	// Draws `frames` frames, after some that do not count: first each finished before the next, for the threads' times; then
	// several under way at once, for the graphics card's: it slows its clock when it is let wait. Its time is only its own
	// where that is the longest of the three: make the picture large enough.
	FrameCost time_frames(filament::SwapChain *, const Eye &, const MeshShot &, int frames);
	std::size_t grid_bytes() const;
	std::size_t materials() const; // Material instances the grid's picture is drawn with.

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

} // namespace aif
