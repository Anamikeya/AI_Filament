#pragma once
// What the baker's rays meet when the world is made of triangles: meshes, each placed any number of times, and a tree of
// boxes over each mesh and over all the placements. Both sides of a triangle are seen. A mesh that shuts a space in is
// solid: no light is inside it. Any other is a sheet, the same from both sides.
#include "bake/bake.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace aif::bake {

struct Mesh {
	std::vector<vec3> positions;
	std::vector<std::uint32_t> indices; // Three a triangle; its front is where they run anticlockwise.
};

// Where a mesh's x, y and z axes and its origin go: any turn, size or shear.
struct Transform {
	vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, origin{0, 0, 0};
	vec3 turned(vec3 v) const { return x * v.x + y * v.y + z * v.z; }
	vec3 point(vec3 p) const { return turned(p) + origin; }
};
Transform inverse(const Transform &);

struct Placement {
	int mesh = 0;
	Transform to_world;
	vec3 albedo{0.5f, 0.5f, 0.5f};
	bool two_sided = false; // Drawn from behind as well: light is fitted to both sides of it. Not for solids.
};

// A lamp: a point that shines all round or in a cone, as Filament's point and spot lights do (surface_light_punctual.fs), so
// that a renderer may draw the light that comes straight from it. Its light is a layer of its own (Baked::lamps), baked for
// an intensity of 1 candela, white: a lamp can be switched, dimmed and coloured without baking again.
struct Lamp {
	vec3 at;
	float reach = 10; // Metres. No light from there on; it fades out before.
	vec3 axis{0, -1, 0}; // Of the cone, unit length.
	// From the axis to where the light begins to fade and to where it ends, in radians, up to a quarter turn; outer 0: all round.
	float inner = 0, outer = 0;
	float size = 0; // Radius of the ball that shines, metres. It only makes shadows soft.
	// Whether what comes straight from the lamp is in the layer as well. If not, it is the renderer's to draw, as the sun's.
	bool direct = false;
};
// How much light arrives from a lamp of 1 candela on a surface that faces it, nothing between.
float falls_on(const Lamp &, vec3 point);

struct Scene {
	std::vector<Mesh> meshes;
	std::vector<Placement> placements;
	vec3 sun_direction{0, 1, 0}; // As Room's.
	float sun_arc = -1;
	Sky sky;
	std::vector<Lamp> lamps; // Up to max_lamps.
};

// What a ray meets.
struct Seen {
	bool any = false;  // False: the open sky.
	bool dead = false; // It started inside something solid: no light there.
	bool back = false; // It met a solid from inside.
	float t = 0;
	vec3 normal, albedo; // The normal faces the ray.
};

class Tracer {
public:
	explicit Tracer(const Scene &); // Copies what it needs: the scene may go.
	~Tracer();
	Tracer(const Tracer &) = delete;
	Tracer &operator=(const Tracer &) = delete;
	Seen see(vec3 origin, vec3 direction) const;
	// Whether anything is between a point and `distance` along the unit `direction`.
	bool blocked(vec3 origin, vec3 direction, float distance = 1e30f) const;
	vec3 sky(vec3 direction) const;
	bool empty() const;
	void bounds(vec3 &lo, vec3 &hi) const; // Of everything placed.

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

// Whether a mesh shuts a space in, and so is solid: a manifold, each edge walked once each way. A sheet is not, nor a
// sheet with a copy of itself facing the other way, nor a mesh that is part sheet.
bool closed(const Mesh &);

// A cube from 0 to 1, fronts outwards; and a room of boxes as placements of it.
Mesh cube_mesh();
Scene scene_of(const Room &);

std::size_t fingerprint(const Scene &, const Options &);
// The probes and their fit for a scene of meshes, with no lightmap: the light on the surfaces is traced at points spread
// over the triangles, about four across a cell of the grid. Otherwise as bake() for a room. Throws when the places would
// be too many to hold.
Baked bake(const Scene &, const Options &, const std::atomic<bool> *cancel = nullptr, std::atomic<float> *progress = nullptr);

} // namespace aif::bake
