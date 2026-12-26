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

// Where placements with a light of their own keep it.
enum class ObjectLights {
	Table,     // All in one texture (materials/table.mat): things of one mesh and colour can be drawn in one call.
	Instances, // Each in a material instance of its own (probe.mat), as what moves: to compare with.
};

// A lamp whose light, straight from it, is drawn in real time (bake::Lamp has what the fields mean).
struct LiveLamp {
	bake::Lamp lamp;
	rimgui::rt::vec3 intensity; // Candela, by colour.
	bool shadows = true;        // One shadow map for a cone, six for a lamp that shines all round.
	int shadow_map = 512;
};

struct MeshShot {
	MeshLight light = MeshLight::Grid;
	bool sun = true;
	rimgui::rt::vec3 ambient{1, 1, 1};
	bool shadows = true; // Of the sun.
	float shadow_distance = 120;
	int shadow_map = 2048, shadow_cascades = 4;
	int samples = 4; // A pixel; 1: no anti-aliasing.
	int width = 960, height = 540;
	// For draw_batch: above 0, the whole of a frame as `present` draws it, the picture drawn at this part of its size, then
	// FXAA, tone mapping and scaling up. 0: the picture alone.
	float finished_from = 0;
};

// What a frame costs, in milliseconds. The threads and the graphics card run beside each other in a game, so the slowest sets
// the frame rate.
struct FrameCost {
	double app = 0;     // On the thread that calls Filament: what is seen, sorted. The median of the frames.
	double backend = 0; // On Filament's own thread, which talks to the graphics driver. The median.
	double whole = 0;   // By the wall clock, a frame of many drawn in a row: about the slowest of the threads and the card.
	int frames = 0;     // How many the threads were timed in.
};

// Many frames drawn in a row, off screen: seconds, from an idle graphics card to an idle one.
struct Batch {
	double whole = 0;     // By the wall clock.
	double calling = 0;   // Of processor time on the thread that calls Filament.
	double processor = 0; // Of processor time on all threads together, the graphics driver's too: what warms a phone up.
};

class MeshView {
public:
	// `file`: the bytes of a material by name ("grid.filamat"). `sun`: its irradiance facing it. Surfaces are drawn flat, as
	// the baker takes them. `objects`: Baked::objects, for placements with a light of their own; may be empty. Throws when something cannot be
	// made, and for placements that are two-sided: not drawn yet.
	MeshView(filament::Engine &, const bake::Scene &, bake::LightGrid, const std::vector<bake::Probe> &objects, rimgui::rt::vec3 sun, float sky_strength, const std::vector<Mover> &,
		const std::function<std::vector<char>(const char *)> &file, ObjectLights = ObjectLights::Table);
	~MeshView();
	MeshView(const MeshView &) = delete;
	MeshView &operator=(const MeshView &) = delete;

	// Other baked light, of the same shape: what LightLayers::mix gives. `objects`: of the things with a light of their own, in
	// the order of their placements. Only with ObjectLights::Table. Drawn with from the next frame on.
	void set_light(const bake::LightGrid &, const std::vector<bake::Harmonics> &objects);
	void set_lamps(const std::vector<LiveLamp> &); // In place of those before.
	Picture take_picture(const Eye &, const MeshShot &);
	// The whole frame that draw_batch draws for a shot with `finished_from`: as shown on a screen, 0 to 1.
	Picture take_finished(const Eye &, const MeshShot &);
	// Draws `frames` frames, after some that do not count, each finished before the next, for the threads' times; then twice as
	// many in a row, without waiting for the card in between, for the whole. That is the graphics card's own time where it is well above the
	// threads': make the picture large enough. (The card's own clock is no use here: it counts waiting for the screen in.)
	FrameCost time_frames(filament::SwapChain *, const Eye &, const MeshShot &, int frames);
	Batch draw_batch(const Eye &, const MeshShot &, int frames);
	// One frame to a window as a game would draw it on a phone: a part of its size, FXAA and tone mapping. The shot's size
	// is the window's. False when Filament skipped the frame because the graphics card is behind.
	bool present(filament::SwapChain *, const Eye &, const MeshShot &, float scale, float exposure);
	std::size_t grid_bytes() const;
	std::size_t table_bytes() const; // Of the texture with the things' own lights; 0 without one.
	std::size_t materials() const; // Material instances the grid's picture is drawn with.

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

} // namespace aif
