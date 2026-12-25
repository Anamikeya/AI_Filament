#pragma once
// A cooked room drawn by Filament on its own, with nothing from the lab: what the phone's app and its rehearsal on the PC
// share. Everything here is called from the one thread that made the engine.
#include "cooked_room.h"

#include <filament/Engine.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace aif {

enum class Look {
	EngineLight,    // One ambient light for the whole scene, as the engine makes it: read from a cubemap of the sky.
	OneLight,       // The same as nine numbers (spherical harmonics) and no cubemap: the cheapest ambient light there is.
	BakedTwoLayers, // Lightmap and probes; the sun's and the sky's strength can change.
	BakedOneLayer,  // The same with the layers added up beforehand.
	LightGrid,      // No lightmap: every pixel reads the probes' grid, a 3D texture, at its own place (bake/light_grid.h).
	Nothing,        // An empty scene: what a picture costs before anything is in it.
};
inline constexpr int look_count = 6;
const char *name_of(Look look);

struct Shadows {
	bool on = true;
	int map = 1024, cascades = 1; // The engine's low quality, which is what its games use on the phone.
	float distance = 30;
	bool stable = true;
	bool operator==(const Shadows &) const = default;
};

// Linear colours, bottom row first, four floats a pixel; alpha is 0 where the sky shows.
struct Picture {
	int width = 0, height = 0;
	std::vector<float> rgba;
};

class RoomView {
public:
	// `file`: the bytes of a material by name ("baked.filamat"). Throws when something cannot be made.
	RoomView(filament::Engine &engine, CookedRoom room, const std::function<std::vector<char>(const char *)> &file);
	~RoomView();
	RoomView(const RoomView &) = delete;
	RoomView &operator=(const RoomView &) = delete;

	const CookedRoom &room() const;
	// Draws the picture `times` times off screen, without post-processing, and waits until the graphics card is done. The
	// seconds that took, from an idle card to an idle card.
	double draw_offscreen(Look look, const Shadows &shadows, int width, int height, int times);
	// One picture read back, at the lab's quality (4x MSAA, 2048 shadows in 3 cascades), in the lab's units before exposure.
	Picture take_picture(Look look, int width, int height);
	// One frame to a window as a game would draw it on a phone: a part of its size, FXAA and tone mapping. False when
	// Filament skipped the frame because the graphics card is behind.
	bool present(filament::SwapChain *to, Look look, int width, int height, float scale);
	// Moves a ball, and lights it from the probes anew.
	void move_ball(std::size_t ball, rimgui::rt::vec3 centre);
	std::size_t texture_bytes(Look look) const;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

} // namespace aif
