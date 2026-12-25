#pragma once
// The room drawn by Filament into the lab's own output texture: Filament's OpenGL backend runs on its own thread, in a
// context that shares textures with the lab's.
#include "bake/bake.h"
#include "room.h"

#include <rimgui/rt/lab.h>

#include <filesystem>
#include <memory>

namespace aif {

enum class Lighting {
	Baked,    // The sun in real time; the rest from the lightmap and the probes.
	OneLight, // The sun in real time; the rest from one ambient light for the whole scene, as the engine does today.
	Grid,     // The sun in real time; the rest from the grid of probes, read by every pixel at its own place.
};

struct DrawOptions {
	bool sun = true; // The sun's direct light and shadows.
	int shadow_map = 2048; // Filament goes no higher.
	int cascades = 3;
	int msaa = 4;
	rimgui::rt::vec3 ambient_level{1, 1, 1}; // Of the one ambient light, by channel, as a level's author would set it.
	bool ball_shadows = true; // Baked light is dimmed where a ball is in its way.
};

class FilamentRoom {
public:
	// `materials`: the folder with the .filamat files. The lab's OpenGL context must be current. Throws when Filament or
	// a material cannot start.
	explicit FilamentRoom(const std::filesystem::path &materials);
	~FilamentRoom();
	FilamentRoom(const FilamentRoom &) = delete;
	FilamentRoom &operator=(const FilamentRoom &) = delete;

	// Draws into frame.output's colour and waits for it. `baked` must be of the same boxes as `scene`, in number and order.
	// Alpha is 1 where something was drawn, 0 where the sky shows.
	void draw(rimgui::rt::Frame &frame, const SceneView &scene, const bake::Baked &baked, Lighting lighting, const DrawOptions &options);
	// The lightmap's textures, sky and sun layers, for the Textures panel.
	void expose(rimgui::rt::Frame &frame) const;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

} // namespace aif
