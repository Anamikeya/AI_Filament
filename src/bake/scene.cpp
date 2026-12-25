#include "bake/scene.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <tuple>

namespace aif::bake {

namespace {

struct Bounds {
	vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
	void add(vec3 p)
	{
		lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
		hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
	}
	void add(const Bounds &b)
	{
		add(b.lo);
		add(b.hi);
	}
	vec3 centre() const { return (lo + hi) * 0.5f; }
};

float axis(vec3 v, int a)
{
	return a == 0 ? v.x : a == 1 ? v.y : v.z;
}

// A leaf holds `count` things from `first`; any other node's two children are at `first` and `first + 1`.
struct Node {
	Bounds box;
	std::uint32_t first = 0, count = 0;
};

// A tree over things with bounds, split at the middle thing along the longest side of their centres. `order` comes back as
// the things' order in the leaves.
std::vector<Node> build_tree(const std::vector<Bounds> &things, std::vector<std::uint32_t> &order, std::uint32_t leaf_size)
{
	order.resize(things.size());
	std::iota(order.begin(), order.end(), 0u);
	std::vector<Node> nodes(1);
	if (things.empty()) {
		return nodes;
	}
	struct Todo {
		std::uint32_t node, first, count;
	};
	std::vector<Todo> todo{{0, 0, std::uint32_t(things.size())}};
	while (!todo.empty()) {
		const Todo now = todo.back();
		todo.pop_back();
		Bounds all, centres;
		for (std::uint32_t i = now.first; i < now.first + now.count; ++i) {
			all.add(things[order[i]]);
			centres.add(things[order[i]].centre());
		}
		nodes[now.node].box = all;
		const vec3 size = centres.hi - centres.lo;
		const int a = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
		if (now.count <= leaf_size || axis(size, a) <= 0) {
			nodes[now.node].first = now.first;
			nodes[now.node].count = now.count;
			continue;
		}
		const std::uint32_t half = now.count / 2;
		const auto begin = order.begin() + now.first;
		// Ties by index, so that the tree is always the same.
		std::nth_element(begin, begin + half, begin + now.count, [&](std::uint32_t l, std::uint32_t r) {
			const float cl = axis(things[l].centre(), a), cr = axis(things[r].centre(), a);
			return cl < cr || (cl == cr && l < r);
		});
		const auto children = std::uint32_t(nodes.size());
		nodes[now.node].first = children;
		nodes[now.node].count = 0;
		nodes.resize(nodes.size() + 2);
		todo.push_back({children, now.first, half});
		todo.push_back({children + 1, now.first + half, now.count - half});
	}
	return nodes;
}

vec3 inverse_of(vec3 d)
{
	const auto one = [](float v) { return 1.0f / (std::fabs(v) > 1e-20f ? v : (v < 0 ? -1e-20f : 1e-20f)); };
	return {one(d.x), one(d.y), one(d.z)};
}

// Whether a ray meets a box before `limit`.
bool meets(const Bounds &b, vec3 o, vec3 inverse, float limit)
{
	const float x0 = (b.lo.x - o.x) * inverse.x, x1 = (b.hi.x - o.x) * inverse.x;
	const float y0 = (b.lo.y - o.y) * inverse.y, y1 = (b.hi.y - o.y) * inverse.y;
	const float z0 = (b.lo.z - o.z) * inverse.z, z1 = (b.hi.z - o.z) * inverse.z;
	const float enter = std::max({std::min(x0, x1), std::min(y0, y1), std::min(z0, z1)});
	const float leave = std::min({std::max(x0, x1), std::max(y0, y1), std::max(z0, z1)});
	return enter <= leave && leave >= 0 && enter < limit;
}

// Calls leaf(first, count) for every leaf the ray meets before `limit`, which the leaf may bring nearer; it returns true to
// stop.
template <typename Leaf>
bool walk(const std::vector<Node> &nodes, vec3 o, vec3 d, float &limit, const Leaf &leaf)
{
	const vec3 inverse = inverse_of(d);
	std::uint32_t stack[64];
	int top = 0;
	stack[top++] = 0;
	while (top > 0) {
		const Node &node = nodes[stack[--top]];
		if (!meets(node.box, o, inverse, limit)) {
			continue;
		}
		if (node.count > 0) {
			if (leaf(node.first, node.count)) {
				return true;
			}
		} else if (node.first != 0 && top + 2 <= 64) {
			stack[top++] = node.first;
			stack[top++] = node.first + 1;
		}
	}
	return false;
}

struct Triangle {
	vec3 a, e1, e2;
};

struct MeshTree {
	std::vector<Node> nodes;
	std::vector<Triangle> triangles; // In the leaves' order.
	Bounds box;
	bool closed = false;
};

} // namespace

// Corners count as at the same place within a hundred-thousandth of the mesh's size, which is what an exporter's rounding
// leaves between them. Every edge between such places must be walked once each way, and no triangle may lie on another.
bool closed(const Mesh &mesh)
{
	Bounds all;
	for (const vec3 p : mesh.positions) {
		all.add(p);
	}
	const vec3 size = all.hi - all.lo;
	const double step = std::max(double(std::max({size.x, size.y, size.z})) * 1e-5, 1e-30);
	// Corners joined by distance: each looks in the cells round its own for those before it.
	using Cell = std::tuple<long long, long long, long long>;
	std::map<Cell, std::vector<std::uint32_t>> cells;
	std::vector<std::uint32_t> place(mesh.positions.size());
	const auto root = [&place](std::uint32_t i) {
		while (place[i] != i) {
			i = place[i] = place[place[i]];
		}
		return i;
	};
	for (std::size_t i = 0; i < mesh.positions.size(); ++i) {
		place[i] = std::uint32_t(i);
		const vec3 p = mesh.positions[i] - all.lo;
		const long long cx = std::llround(double(p.x) / step), cy = std::llround(double(p.y) / step), cz = std::llround(double(p.z) / step);
		for (long long z = cz - 1; z <= cz + 1; ++z) {
			for (long long y = cy - 1; y <= cy + 1; ++y) {
				for (long long x = cx - 1; x <= cx + 1; ++x) {
					const auto found = cells.find(Cell{x, y, z});
					if (found == cells.end()) {
						continue;
					}
					for (const std::uint32_t other : found->second) {
						if (double(length(mesh.positions[other] - mesh.positions[i])) <= step) {
							const std::uint32_t a = root(other), b = root(std::uint32_t(i));
							place[std::max(a, b)] = std::min(a, b);
						}
					}
				}
			}
		}
		cells[Cell{cx, cy, cz}].push_back(std::uint32_t(i));
	}
	std::map<std::pair<std::uint32_t, std::uint32_t>, std::pair<int, int>> edges; // How often each way.
	std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, int> faces;
	for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
		if (std::max({mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]}) >= mesh.positions.size()) {
			continue;
		}
		std::uint32_t corner[3]{root(mesh.indices[i]), root(mesh.indices[i + 1]), root(mesh.indices[i + 2])};
		if (corner[0] == corner[1] || corner[1] == corner[2] || corner[2] == corner[0]) {
			continue; // It has no area.
		}
		for (int e = 0; e < 3; ++e) {
			const std::uint32_t a = corner[e], b = corner[(e + 1) % 3];
			auto &edge = edges[{std::min(a, b), std::max(a, b)}];
			++(a < b ? edge.first : edge.second);
		}
		std::sort(corner, corner + 3);
		if (++faces[{corner[0], corner[1], corner[2]}] > 1) {
			return false;
		}
	}
	for (const auto &edge : edges) {
		if (edge.second.first != 1 || edge.second.second != 1) {
			return false;
		}
	}
	return !edges.empty();
}

namespace {

struct Placed {
	Transform to_world, to_mesh;
	int mesh = 0;
	vec3 albedo;
};

} // namespace

Transform inverse(const Transform &m)
{
	const vec3 a = cross(m.y, m.z), b = cross(m.z, m.x), c = cross(m.x, m.y);
	const float det = dot(m.x, a);
	const float k = std::fabs(det) > 1e-30f ? 1 / det : 0;
	Transform out;
	out.x = vec3{a.x, b.x, c.x} * k;
	out.y = vec3{a.y, b.y, c.y} * k;
	out.z = vec3{a.z, b.z, c.z} * k;
	out.origin = out.turned(m.origin) * -1.0f;
	return out;
}

struct Tracer::Impl {
	std::vector<MeshTree> meshes;
	std::vector<Placed> placed; // In the leaves' order.
	std::vector<Node> nodes;
	Sky sky;

	// The nearest triangle of one placement before `limit`.
	bool nearest(const Placed &p, vec3 origin, vec3 direction, float &limit, Seen &seen) const
	{
		const MeshTree &mesh = meshes[std::size_t(p.mesh)];
		const vec3 o = p.to_mesh.point(origin), d = p.to_mesh.turned(direction); // Not made unit: t stays the world's.
		bool found = false;
		const Triangle *which = nullptr;
		walk(mesh.nodes, o, d, limit, [&](std::uint32_t first, std::uint32_t count) {
			for (std::uint32_t i = first; i < first + count; ++i) {
				const Triangle &t = mesh.triangles[i];
				const vec3 pv = cross(d, t.e2);
				const float det = dot(t.e1, pv);
				if (det == 0) {
					continue;
				}
				const float k = 1 / det;
				const vec3 s = o - t.a;
				const float u = dot(s, pv) * k;
				if (u < 0 || u > 1) {
					continue;
				}
				const vec3 q = cross(s, t.e1);
				const float v = dot(d, q) * k;
				if (v < 0 || u + v > 1) {
					continue;
				}
				const float at = dot(t.e2, q) * k;
				if (at > 0 && at < limit) {
					limit = at;
					found = true;
					which = &t;
					seen.back = det < 0 && mesh.closed;
				}
			}
			return false;
		});
		if (found) {
			const vec3 n = normalize(cross(p.to_world.turned(which->e1), p.to_world.turned(which->e2)));
			seen.normal = dot(n, direction) > 0 ? n * -1.0f : n;
			seen.albedo = p.albedo;
			seen.t = limit;
			seen.any = true;
		}
		return found;
	}
};

Tracer::Tracer(const Scene &scene) : impl_(std::make_unique<Impl>())
{
	impl_->sky = scene.sky;
	for (const Mesh &mesh : scene.meshes) {
		MeshTree tree;
		tree.closed = closed(mesh);
		std::vector<Bounds> boxes;
		std::vector<Triangle> triangles;
		for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
			const std::uint32_t ia = mesh.indices[i], ib = mesh.indices[i + 1], ic = mesh.indices[i + 2];
			if (std::max({ia, ib, ic}) >= mesh.positions.size()) {
				continue;
			}
			const vec3 a = mesh.positions[ia], b = mesh.positions[ib], c = mesh.positions[ic];
			Bounds box;
			box.add(a);
			box.add(b);
			box.add(c);
			boxes.push_back(box);
			triangles.push_back({a, b - a, c - a});
			tree.box.add(box);
		}
		std::vector<std::uint32_t> order;
		tree.nodes = build_tree(boxes, order, 4);
		for (const std::uint32_t i : order) {
			tree.triangles.push_back(triangles[i]);
		}
		impl_->meshes.push_back(std::move(tree));
	}
	std::vector<Placed> placed;
	std::vector<Bounds> boxes;
	for (const Placement &p : scene.placements) {
		if (p.mesh < 0 || std::size_t(p.mesh) >= impl_->meshes.size() || impl_->meshes[std::size_t(p.mesh)].triangles.empty()) {
			continue;
		}
		const Bounds &local = impl_->meshes[std::size_t(p.mesh)].box;
		Bounds box;
		for (int corner = 0; corner < 8; ++corner) {
			box.add(p.to_world.point({corner & 1 ? local.hi.x : local.lo.x, corner & 2 ? local.hi.y : local.lo.y, corner & 4 ? local.hi.z : local.lo.z}));
		}
		boxes.push_back(box);
		placed.push_back({p.to_world, inverse(p.to_world), p.mesh, p.albedo});
	}
	std::vector<std::uint32_t> order;
	impl_->nodes = build_tree(boxes, order, 2);
	for (const std::uint32_t i : order) {
		impl_->placed.push_back(placed[i]);
	}
}

Tracer::~Tracer() = default;

bool Tracer::empty() const
{
	return impl_->placed.empty();
}

void Tracer::bounds(vec3 &lo, vec3 &hi) const
{
	lo = impl_->nodes[0].box.lo;
	hi = impl_->nodes[0].box.hi;
}

vec3 Tracer::sky(vec3 direction) const
{
	return impl_->sky.radiance(direction);
}

Seen Tracer::see(vec3 origin, vec3 direction) const
{
	Seen seen;
	float limit = 1e30f;
	walk(impl_->nodes, origin, direction, limit, [&](std::uint32_t first, std::uint32_t count) {
		for (std::uint32_t i = first; i < first + count; ++i) {
			impl_->nearest(impl_->placed[i], origin, direction, limit, seen);
		}
		return false;
	});
	return seen;
}

bool Tracer::blocked(vec3 origin, vec3 direction, float distance) const
{
	float limit = distance;
	return walk(impl_->nodes, origin, direction, limit, [&](std::uint32_t first, std::uint32_t count) {
		for (std::uint32_t i = first; i < first + count; ++i) {
			Seen seen;
			if (impl_->nearest(impl_->placed[i], origin, direction, limit, seen)) {
				return true;
			}
		}
		return false;
	});
}

Mesh cube_mesh()
{
	Mesh mesh;
	const Box unit{{0, 0, 0}, {1, 1, 1}, {}};
	for (int f = 0; f < 6; ++f) {
		const Face face = face_of(unit, f);
		const auto first = std::uint32_t(mesh.positions.size());
		for (const vec3 corner : {face.origin, face.origin + face.edge_u, face.origin + face.edge_u + face.edge_v, face.origin + face.edge_v}) {
			mesh.positions.push_back(corner);
		}
		for (const std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) {
			mesh.indices.push_back(first + i);
		}
	}
	return mesh;
}

Scene scene_of(const Room &room)
{
	Scene scene;
	scene.meshes.push_back(cube_mesh());
	for (const Box &b : room.boxes) {
		const vec3 size = b.hi - b.lo;
		scene.placements.push_back({0, {{size.x, 0, 0}, {0, size.y, 0}, {0, 0, size.z}, b.lo}, b.albedo});
	}
	scene.sun_direction = room.sun_direction;
	scene.sun_arc = room.sun_arc;
	scene.sky = room.sky;
	return scene;
}

} // namespace aif::bake
