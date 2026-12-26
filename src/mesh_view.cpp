#include "mesh_view.h"

#include "cpu_time.h"
#include "district.h"

#include <filament/Camera.h>
#include <filament/Fence.h>
#include <filament/IndexBuffer.h>
#include <filament/IndirectLight.h>
#include <filament/LightManager.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderTarget.h>
#include <filament/RenderableManager.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
#include <filament/Skybox.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/TransformManager.h>
#include <filament/VertexBuffer.h>
#include <filament/View.h>
#include <filament/Viewport.h>
#include <math/half.h>
#include <math/mat3.h>
#include <math/mat4.h>
#include <math/quat.h>
#include <utils/Entity.h>
#include <utils/EntityManager.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <deque>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>

namespace aif {

namespace fm = filament::math;
using rimgui::rt::vec3;

namespace {

struct Vertex {
	fm::float3 position;
	fm::quatf tangents;
};

fm::float3 to_filament(vec3 v)
{
	return {v.x, v.y, v.z};
}

fm::quatf frame_round(vec3 n)
{
	const vec3 t = rimgui::rt::normalize(rimgui::rt::cross(std::fabs(n.y) < 0.9f ? vec3{0, 1, 0} : vec3{1, 0, 0}, n));
	return fm::mat3f::packTangentFrame({to_filament(t), to_filament(rimgui::rt::cross(n, t)), to_filament(n)}, sizeof(float));
}

template <typename Descriptor, typename T, typename... More>
Descriptor hand_over(std::vector<T> data, More... more)
{
	auto *kept = new std::vector<T>(std::move(data));
	return {kept->data(), kept->size() * sizeof(T), more..., [](void *, std::size_t, void *user) { delete static_cast<std::vector<T> *>(user); }, kept};
}

} // namespace

struct MeshView::Impl {
	filament::Engine &engine;
	bake::LightGrid grid; // Its numbers only, once the texture is made.
	filament::Renderer *renderer = nullptr;
	utils::Entity camera_entity, sun;
	filament::Camera *camera = nullptr;
	filament::Material *grid_material = nullptr, *probe_material = nullptr, *table_material = nullptr, *ambient_material = nullptr;
	filament::Texture *grid_light = nullptr;

	// The lights of the things that have their own, seven texels each, by the number of the thing's entity.
	struct Table {
		static constexpr std::uint32_t texels = 7, in_row = 2048 / texels; // 2048: the widest that every phone can.
		filament::Texture *texture = nullptr;
		std::uint32_t first = 0, rows = 0;
	};
	Table table;
	std::vector<utils::Entity> in_table;
	std::vector<utils::Entity> lamps;
	filament::IndirectLight *ambient = nullptr;
	std::array<fm::float3, 9> open_sky{};
	filament::Skybox *skybox = nullptr; // One colour, for the window only.

	struct Shape {
		filament::VertexBuffer *vertices = nullptr;
		filament::IndexBuffer *indices = nullptr;
		std::size_t count = 0;
		filament::Box bounds;
	};
	std::vector<Shape> shapes;

	struct Set {
		filament::Scene *scene = nullptr;
		filament::View *view = nullptr;
		std::vector<utils::Entity> things; // Made all at once, so that their numbers mostly follow each other.
		std::size_t placed = 0; // How many of them stand for something.
		std::map<std::array<float, 3>, filament::MaterialInstance *> colours; // One material instance a colour.
		std::map<std::array<float, 3>, filament::MaterialInstance *> table_colours; // The same, for what the table lights.
		std::vector<filament::MaterialInstance *> own; // And one for each thing with a light of its own.
	};
	Set by_grid, by_one_light;

	filament::Texture *color = nullptr, *depth = nullptr;
	filament::RenderTarget *target = nullptr;
	filament::Texture *window = nullptr; // In a window's place, for whole frames off screen.
	filament::RenderTarget *window_target = nullptr;
	int width = 0, height = 0;

	explicit Impl(filament::Engine &e) : engine(e) {}

	template <typename T>
	void destroy(T *&thing)
	{
		if (thing) {
			engine.destroy(thing);
			thing = nullptr;
		}
	}

	void put_out()
	{
		for (utils::Entity &e : lamps) {
			by_grid.scene->remove(e);
			by_one_light.scene->remove(e);
			engine.destroy(e);
			utils::EntityManager::get().destroy(e);
		}
		lamps.clear();
	}

	void light(const std::vector<LiveLamp> &live)
	{
		put_out();
		using filament::LightManager;
		for (const LiveLamp &l : live) {
			const utils::Entity e = utils::EntityManager::get().create();
			lamps.push_back(e);
			LightManager::ShadowOptions shadows;
			shadows.mapSize = std::uint32_t(l.shadow_map);
			const bool cone = l.lamp.outer > 0;
			LightManager::Builder(cone ? LightManager::Type::SPOT : LightManager::Type::POINT)
				.position(to_filament(l.lamp.at))
				.direction(to_filament(l.lamp.axis))
				.spotLightCone(l.lamp.inner, cone ? l.lamp.outer : 1.0f)
				.falloff(l.lamp.reach)
				.color(filament::LinearColor{l.intensity.x, l.intensity.y, l.intensity.z})
				.intensityCandela(1.0f)
				.castShadows(l.shadows)
				.shadowOptions(shadows)
				.build(engine, e);
			by_grid.scene->addEntity(e);
			by_one_light.scene->addEntity(e);
		}
	}

	~Impl()
	{
		if (!lamps.empty()) {
			put_out();
		}
		for (Set *s : {&by_grid, &by_one_light}) {
			for (utils::Entity &e : s->things) {
				engine.destroy(e);
				utils::EntityManager::get().destroy(e);
			}
			for (auto *colours : {&s->colours, &s->table_colours}) {
				for (auto &colour : *colours) {
					destroy(colour.second);
				}
			}
			for (filament::MaterialInstance *&m : s->own) {
				destroy(m);
			}
			destroy(s->view);
			destroy(s->scene);
		}
		free_target();
		destroy(ambient);
		destroy(skybox);
		destroy(grid_light);
		destroy(table.texture);
		for (Shape &s : shapes) {
			destroy(s.vertices);
			destroy(s.indices);
		}
		if (sun) {
			engine.destroy(sun);
			utils::EntityManager::get().destroy(sun);
		}
		if (camera) {
			engine.destroyCameraComponent(camera_entity);
			utils::EntityManager::get().destroy(camera_entity);
		}
		destroy(grid_material);
		destroy(probe_material);
		destroy(table_material);
		destroy(ambient_material);
		destroy(renderer);
		engine.flushAndWait();
	}

	Shape shape_of(const bake::Mesh &mesh)
	{
		std::vector<Vertex> vertices;
		std::vector<std::uint32_t> indices;
		fm::float3 lo{1e30f}, hi{-1e30f};
		for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
			if (std::max({mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]}) >= mesh.positions.size()) {
				continue;
			}
			const vec3 a = mesh.positions[mesh.indices[i]], b = mesh.positions[mesh.indices[i + 1]], c = mesh.positions[mesh.indices[i + 2]];
			const vec3 n = rimgui::rt::normalize(rimgui::rt::cross(b - a, c - a));
			if (rimgui::rt::length(n) == 0) {
				continue; // A triangle with no area, such as a ball's poles have.
			}
			const fm::quatf frame = frame_round(n);
			for (const vec3 p : {a, b, c}) {
				indices.push_back(std::uint32_t(vertices.size()));
				vertices.push_back({to_filament(p), frame});
				lo = min(lo, to_filament(p));
				hi = max(hi, to_filament(p));
			}
		}
		Shape s;
		if (vertices.empty()) {
			return s;
		}
		s.count = indices.size();
		s.bounds = {(lo + hi) * 0.5f, max((hi - lo) * 0.5f, fm::float3{1e-4f})};
		using filament::VertexAttribute;
		using Type = filament::VertexBuffer::AttributeType;
		s.vertices = filament::VertexBuffer::Builder()
						 .vertexCount(std::uint32_t(vertices.size()))
						 .bufferCount(1)
						 .attribute(VertexAttribute::POSITION, 0, Type::FLOAT3, offsetof(Vertex, position), sizeof(Vertex))
						 .attribute(VertexAttribute::TANGENTS, 0, Type::FLOAT4, offsetof(Vertex, tangents), sizeof(Vertex))
						 .build(engine);
		s.vertices->setBufferAt(engine, 0, hand_over<filament::VertexBuffer::BufferDescriptor>(std::move(vertices)));
		s.indices = filament::IndexBuffer::Builder().indexCount(std::uint32_t(indices.size())).bufferType(filament::IndexBuffer::IndexType::UINT).build(engine);
		s.indices->setBuffer(engine, hand_over<filament::IndexBuffer::BufferDescriptor>(std::move(indices)));
		return s;
	}

	void make_grid()
	{
		using filament::Texture;
		if (!grid.fits(Texture::getMaxTextureSize(engine, Texture::Sampler::SAMPLER_3D))) {
			throw std::runtime_error("the light grid is too large for this graphics card's 3D textures: use a larger probe spacing");
		}
		const auto nx = std::uint32_t(grid.nx), ny = std::uint32_t(grid.ny * 3), nz = std::uint32_t(grid.nz);
		grid_light = Texture::Builder().width(nx).height(ny).depth(nz).levels(1).sampler(Texture::Sampler::SAMPLER_3D).format(Texture::InternalFormat::RGBA16F).build(engine);
		fill_grid(grid.light);
		grid.light.clear();
	}

	void fill_grid(const std::vector<std::array<float, 4>> &light)
	{
		using filament::Texture;
		std::vector<fm::half4> texels;
		texels.reserve(light.size());
		for (const auto &v : light) {
			texels.push_back(fm::half4(fm::float4{v[0], v[1], v[2], v[3]}));
		}
		grid_light->setImage(engine, 0, 0, 0, 0, std::uint32_t(grid.nx), std::uint32_t(grid.ny * 3), std::uint32_t(grid.nz),
			hand_over<Texture::PixelBufferDescriptor>(std::move(texels), Texture::Format::RGBA, Texture::Type::HALF));
	}

	filament::MaterialInstance *colour(Set &set, vec3 albedo, const std::vector<Mover> &movers)
	{
		auto &known = set.colours[{albedo.x, albedo.y, albedo.z}];
		if (known) {
			return known;
		}
		known = (&set == &by_grid ? grid_material : ambient_material)->createInstance();
		known->setParameter("baseColor", to_filament(albedo));
		if (&set == &by_grid) {
			using filament::TextureSampler;
			known->setParameter("light", grid_light, TextureSampler(TextureSampler::MinFilter::LINEAR, TextureSampler::MagFilter::LINEAR));
			known->setParameter("gridOrigin", to_filament(grid.origin));
			known->setParameter("gridSize", fm::float3{float(grid.nx), float(grid.ny), float(grid.nz)});
			known->setParameter("gridSpacing", grid.spacing);
			known->setParameter("gridOffSurface", grid.off_surface);
			set_occluders(*known, movers);
		}
		return known;
	}

	static void set_occluders(filament::MaterialInstance &m, const std::vector<Mover> &movers)
	{
		fm::float4 occluders[8]{};
		const std::size_t count = std::min(movers.size(), std::size_t(8));
		for (std::size_t i = 0; i < count; ++i) {
			occluders[i] = {to_filament(movers[i].centre), movers[i].radius};
		}
		m.setParameter("occluders", occluders, 8);
		m.setParameter("occluderCount", int(count));
	}

	static std::uint32_t number(utils::Entity e)
	{
		return std::uint32_t(utils::EntityManager::getIndex(e));
	}

	// `lights`: of the things with these entities, one each. Where their numbers do not follow each other the
	// table has rows that nothing reads: 7.4 MB at the most, for all that there can be.
	void make_table(const std::vector<utils::Entity> &things, const std::vector<bake::Harmonics> &lights)
	{
		if (things.empty()) {
			return;
		}
		std::uint32_t last = 0;
		table.first = ~0u;
		for (const utils::Entity e : things) {
			table.first = std::min(table.first, number(e));
			last = std::max(last, number(e));
		}
		table.rows = (last - table.first) / Table::in_row + 1;
		in_table = things;
		constexpr std::uint32_t wide = Table::in_row * Table::texels;
		using filament::Texture;
		table.texture = Texture::Builder().width(wide).height(table.rows).levels(1).sampler(Texture::Sampler::SAMPLER_2D).format(Texture::InternalFormat::RGBA16F).build(engine);
		fill_table(lights);
		for (auto &colour : by_grid.table_colours) {
			colour.second->setParameter("lights", table.texture, filament::TextureSampler(filament::TextureSampler::MinFilter::NEAREST, filament::TextureSampler::MagFilter::NEAREST));
			colour.second->setParameter("firstThing", int(table.first));
		}
	}

	void fill_table(const std::vector<bake::Harmonics> &lights)
	{
		using filament::Texture;
		constexpr std::uint32_t wide = Table::in_row * Table::texels;
		std::vector<fm::half4> texels(std::size_t(wide) * table.rows, fm::half4(fm::float4{0}));
		for (std::size_t i = 0; i < in_table.size(); ++i) {
			const std::uint32_t at = number(in_table[i]) - table.first;
			fm::half4 *to = &texels[std::size_t(at / Table::in_row) * wide + at % Table::in_row * Table::texels];
			const bake::Harmonics &l = lights[i];
			const float left[7]{l[7].x, l[7].y, l[7].z, l[8].x, l[8].y, l[8].z, 0};
			for (std::size_t k = 0; k < Table::texels; ++k) {
				to[k] = fm::half4(fm::float4{to_filament(l[k]), left[k]});
			}
		}
		table.texture->setImage(engine, 0, hand_over<Texture::PixelBufferDescriptor>(std::move(texels), Texture::Format::RGBA, Texture::Type::HALF));
	}

	// Its table comes with make_table.
	filament::MaterialInstance *table_colour(vec3 albedo, const std::vector<Mover> &movers)
	{
		auto &known = by_grid.table_colours[{albedo.x, albedo.y, albedo.z}];
		if (!known) {
			known = table_material->createInstance();
			known->setParameter("baseColor", to_filament(albedo));
			known->setParameter("thingsInRow", int(Table::in_row));
			set_occluders(*known, movers);
		}
		return known;
	}

	filament::MaterialInstance *own_colour(Set &set, vec3 albedo, const bake::Harmonics &light, const std::vector<Mover> &movers)
	{
		auto *m = (&set == &by_grid ? probe_material : ambient_material)->createInstance();
		set.own.push_back(m);
		m->setParameter("baseColor", to_filament(albedo));
		if (&set == &by_grid) {
			fm::float3 sh[9];
			for (std::size_t k = 0; k < 9; ++k) {
				sh[k] = to_filament(light[k]);
			}
			m->setParameter("harmonics", sh, 9);
			set_occluders(*m, movers);
		}
		return m;
	}

	// The entity in the grid's scene; none for a shape with no triangles.
	template <typename Material>
	utils::Entity place(const Shape &shape, const fm::mat4f &where, const Material &material)
	{
		if (shape.count == 0) {
			return {};
		}
		for (Set *set : {&by_grid, &by_one_light}) {
			const utils::Entity e = set->things[set->placed++];
			filament::RenderableManager::Builder(1)
				.boundingBox(shape.bounds)
				.geometry(0, filament::RenderableManager::PrimitiveType::TRIANGLES, shape.vertices, shape.indices, 0, shape.count)
				.material(0, material(*set))
				.castShadows(true)
				.receiveShadows(true)
				.build(engine, e);
			auto &transforms = engine.getTransformManager();
			transforms.create(e); // Does nothing where the renderable has made one.
			transforms.setTransform(transforms.getInstance(e), where);
			set->scene->addEntity(e);
		}
		return by_grid.things[by_grid.placed - 1];
	}

	void start(const bake::Scene &scene, const std::vector<bake::Probe> &objects, vec3 sun_light, float sky_strength, const std::vector<Mover> &movers, const std::function<std::vector<char>(const char *)> &file, ObjectLights keep)
	{
		const auto material = [&](const char *name) {
			const std::vector<char> bytes = file(name);
			auto *m = bytes.empty() ? nullptr : filament::Material::Builder().package(bytes.data(), bytes.size()).build(engine);
			if (!m) {
				throw std::runtime_error(std::string("Filament could not load the material ") + name);
			}
			return m;
		};
		make_renderer();
		camera_entity = utils::EntityManager::get().create();
		camera = engine.createCamera(camera_entity);
		camera->setExposure(1.0f); // The lab's units as they are.
		grid_material = material("grid.filamat");
		probe_material = material("probe.filamat");
		table_material = material("table.filamat");
		ambient_material = material("ambient.filamat");
		make_grid();
		sun = utils::EntityManager::get().create();
		filament::LightManager::Builder(filament::LightManager::Type::DIRECTIONAL)
			.castShadows(true)
			.direction(to_filament(scene.sun_direction * -1.0f))
			.color(filament::LinearColor{sun_light.x, sun_light.y, sun_light.z})
			.intensity(1.0f)
			.build(engine, sun);
		const bake::Harmonics open = bake::open_sky(scene.sky);
		for (std::size_t i = 0; i < 9; ++i) {
			open_sky[i] = to_filament(open[i] * sky_strength);
		}
		for (Set *s : {&by_grid, &by_one_light}) {
			s->things.resize(scene.placements.size() + movers.size());
			utils::EntityManager::get().create(s->things.size(), s->things.data());
			s->scene = engine.createScene();
			s->view = engine.createView();
			s->view->setScene(s->scene);
			s->view->setCamera(camera);
			s->view->setShadowType(filament::View::ShadowType::PCF);
			s->view->setPostProcessingEnabled(false);
			s->view->setBlendMode(filament::View::BlendMode::TRANSLUCENT);
		}
		for (const bake::Mesh &mesh : scene.meshes) {
			shapes.push_back(shape_of(mesh));
		}
		std::vector<utils::Entity> tabled_things;
		std::vector<bake::Harmonics> table_lights;
		for (const bake::Placement &p : scene.placements) {
			if (p.two_sided) {
				throw std::runtime_error("two-sided placements are not drawn yet");
			}
			if (p.mesh < 0 || std::size_t(p.mesh) >= scene.meshes.size()) {
				continue;
			}
			const bake::Transform &t = p.to_world;
			const auto index = std::size_t(&p - scene.placements.data());
			const bool own = index < objects.size() && objects[index].valid;
			bake::Harmonics light{};
			for (std::size_t k = 0; own && k < 9; ++k) {
				light[k] = objects[index].sky[k] * sky_strength + objects[index].sun[k] * sun_light;
			}
			const bool tabled = own && keep == ObjectLights::Table;
			const utils::Entity e = place(shapes[std::size_t(p.mesh)],
				fm::mat4f(fm::float4{to_filament(t.x), 0}, fm::float4{to_filament(t.y), 0}, fm::float4{to_filament(t.z), 0}, fm::float4{to_filament(t.origin), 1}),
				[&](Set &set) {
					return !own || &set != &by_grid ? colour(set, p.albedo, movers) : tabled ? table_colour(p.albedo, movers) : own_colour(set, p.albedo, light, movers);
				});
			if (tabled && e) {
				tabled_things.push_back(e);
				table_lights.push_back(light);
			}
		}
		make_table(tabled_things, table_lights);
		if (!movers.empty()) {
			shapes.push_back(shape_of(ball_mesh(24)));
			const Shape ball = shapes.back();
			for (const Mover &m : movers) {
				place(ball, fm::mat4f::translation(to_filament(m.centre)) * fm::mat4f::scaling(m.radius), [&](Set &set) { return own_colour(set, m.albedo, m.light, movers); });
			}
		}
		engine.flushAndWait();
	}

	void make_renderer()
	{
		destroy(renderer);
		renderer = engine.createRenderer();
		filament::Renderer::ClearOptions clear;
		clear.clearColor = {0, 0, 0, 0};
		clear.clear = true;
		renderer->setClearOptions(clear);
	}

	void free_target()
	{
		destroy(window_target);
		destroy(window);
		destroy(target);
		destroy(color);
		destroy(depth);
	}

	void size_target(int w, int h)
	{
		if (target && w == width && h == height) {
			return;
		}
		free_target();
		using filament::RenderTarget;
		using filament::Texture;
		const auto make = [&](Texture::InternalFormat format, Texture::Usage usage) {
			return Texture::Builder().width(std::uint32_t(w)).height(std::uint32_t(h)).levels(1).format(format).usage(usage).build(engine);
		};
		color = make(Texture::InternalFormat::RGBA16F, Texture::Usage::COLOR_ATTACHMENT | Texture::Usage::SAMPLEABLE | Texture::Usage::BLIT_SRC);
		depth = make(Texture::InternalFormat::DEPTH24, Texture::Usage::DEPTH_ATTACHMENT);
		target = RenderTarget::Builder().texture(RenderTarget::AttachmentPoint::COLOR, color).texture(RenderTarget::AttachmentPoint::DEPTH, depth).build(engine);
		width = w;
		height = h;
	}

	// All a shot needs but the drawing. The sun is in the scene after it, if the shot has one: `remove` it.
	Set &set_up(const Eye &eye, const MeshShot &shot)
	{
		Set &set = shot.light == MeshLight::Grid ? by_grid : by_one_light;
		size_target(shot.width, shot.height);
		by_one_light.scene->setIndirectLight(nullptr);
		destroy(ambient);
		if (shot.light == MeshLight::OneLight) {
			fm::float3 sh[9];
			for (std::size_t i = 0; i < 9; ++i) {
				sh[i] = open_sky[i] * to_filament(shot.ambient);
			}
			ambient = filament::IndirectLight::Builder().irradiance(3, sh).intensity(1).build(engine);
			set.scene->setIndirectLight(ambient);
		}
		auto &lights = engine.getLightManager();
		filament::LightManager::ShadowOptions shadows;
		shadows.mapSize = std::uint32_t(shot.shadow_map);
		shadows.shadowCascades = std::uint8_t(shot.shadow_cascades);
		shadows.shadowFar = shot.shadow_distance;
		lights.setShadowOptions(lights.getInstance(sun), shadows);
		lights.setShadowCaster(lights.getInstance(sun), shot.shadows);
		if (shot.sun) {
			set.scene->addEntity(sun);
		}
		camera->lookAt(fm::double3(to_filament(eye.from)), fm::double3(to_filament(eye.to)), {0, 1, 0});
		camera->setProjection(double(eye.vertical_fov_degrees), double(shot.width) / double(shot.height), 0.1, 4000.0);
		set.view->setViewport({0, 0, std::uint32_t(shot.width), std::uint32_t(shot.height)});
		set.view->setRenderTarget(target);
		set.view->setMultiSampleAntiAliasingOptions({.enabled = shot.samples > 1, .sampleCount = std::uint8_t(shot.samples)});
		return set;
	}

	// A set drawn as a game shows it: a part of the size, FXAA, tone mapping and a plain sky; and as before again.
	void dress(Set &set, filament::RenderTarget *to, float scale, float exposure)
	{
		if (!skybox) {
			skybox = filament::Skybox::Builder().color({open_sky[0], 1}).build(engine);
		}
		set.view->setRenderTarget(to);
		set.view->setBlendMode(filament::View::BlendMode::OPAQUE);
		set.view->setPostProcessingEnabled(true);
		set.view->setDynamicResolutionOptions({.minScale = {scale, scale}, .maxScale = {scale, scale}, .enabled = scale < 1, .homogeneousScaling = true});
		set.scene->setSkybox(skybox);
		camera->setExposure(1 / exposure); // Filament takes how much light is wanted for white: more is darker.
	}

	void undress(Set &set)
	{
		camera->setExposure(1.0f);
		set.scene->setSkybox(nullptr);
		set.view->setDynamicResolutionOptions({.enabled = false});
		set.view->setPostProcessingEnabled(false);
		set.view->setBlendMode(filament::View::BlendMode::TRANSLUCENT);
	}

	filament::RenderTarget *in_a_windows_place()
	{
		if (!window_target) {
			using filament::RenderTarget;
			using filament::Texture;
			window = Texture::Builder().width(std::uint32_t(width)).height(std::uint32_t(height)).levels(1).format(Texture::InternalFormat::RGBA8).usage(Texture::Usage::COLOR_ATTACHMENT | Texture::Usage::SAMPLEABLE).build(engine);
			window_target = RenderTarget::Builder().texture(RenderTarget::AttachmentPoint::COLOR, window).build(engine);
		}
		return window_target;
	}

	// What was just drawn to a target of this size; bytes become 0 to 1.
	Picture read(filament::RenderTarget *from, filament::Texture::Type type)
	{
		using filament::Texture;
		const bool bytes = type == Texture::Type::UBYTE;
		const std::size_t values = std::size_t(width) * std::size_t(height) * 4;
		Picture picture{width, height, std::vector<float>(values)};
		std::vector<std::uint8_t> small(bytes ? values : 0);
		auto *done = new bool(false); // On the heap, as a read that comes too late still sets it.
		void *to = bytes ? static_cast<void *>(small.data()) : static_cast<void *>(picture.rgba.data());
		renderer->readPixels(from, 0, 0, std::uint32_t(width), std::uint32_t(height),
			Texture::PixelBufferDescriptor(to, values * (bytes ? 1 : sizeof(float)), Texture::Format::RGBA, type, [](void *, std::size_t, void *user) { *static_cast<bool *>(user) = true; }, done));
		for (int i = 0; i < 100 && !*done; ++i) {
			engine.flushAndWait();
		}
		if (!*done) {
			new std::vector<float>(std::move(picture.rgba)); // They must outlive a read that may still come: let them.
			new std::vector<std::uint8_t>(std::move(small));
			throw std::runtime_error("the picture could not be read back");
		}
		delete done;
		renderer->skipFrame();
		for (std::size_t i = 0; i < small.size(); ++i) {
			picture.rgba[i] = float(small[i]) / 255;
		}
		const std::size_t row = std::size_t(width) * 4; // Filament hands over the top row first.
		for (std::size_t y = 0; y < std::size_t(height) / 2; ++y) {
			const auto low = picture.rgba.begin() + std::ptrdiff_t(y * row), high = picture.rgba.begin() + std::ptrdiff_t((std::size_t(height) - 1 - y) * row);
			std::swap_ranges(low, low + std::ptrdiff_t(row), high);
		}
		return picture;
	}

	// Outside of beginFrame and endFrame nothing waits for the screen.
	Batch in_a_row(Set &set, int count)
	{
		std::deque<filament::Fence *> under_way; // Those Filament's thread has not come to, three at most, as in a game.
		engine.flushAndWait();
		const auto from = std::chrono::steady_clock::now();
		const double calling = thread_seconds(), processor = process_seconds();
		for (int i = 0; i < count; ++i) {
			renderer->renderStandaloneView(set.view);
			under_way.push_back(engine.createFence());
			engine.flush();
			if (under_way.size() > 3) {
				filament::Fence::waitAndDestroy(under_way.front());
				under_way.pop_front();
			}
		}
		engine.flushAndWait(); // For the card as well.
		const Batch b{std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count(), thread_seconds() - calling, process_seconds() - processor};
		for (filament::Fence *f : under_way) {
			engine.destroy(f);
		}
		return b;
	}
};

MeshView::MeshView(filament::Engine &engine, const bake::Scene &scene, bake::LightGrid grid, const std::vector<bake::Probe> &objects, vec3 sun, float sky_strength, const std::vector<Mover> &movers,
	const std::function<std::vector<char>(const char *)> &file, ObjectLights keep)
	: impl_(std::make_unique<Impl>(engine))
{
	impl_->grid = std::move(grid);
	impl_->start(scene, objects, sun, sky_strength, movers, file, keep);
}

MeshView::~MeshView() = default;

void MeshView::set_light(const bake::LightGrid &grid, const std::vector<bake::Harmonics> &objects)
{
	Impl &p = *impl_;
	if (grid.nx != p.grid.nx || grid.ny != p.grid.ny || grid.nz != p.grid.nz || objects.size() != p.in_table.size()) {
		throw std::runtime_error("the new light is not of this scene's shape");
	}
	p.fill_grid(grid.light);
	if (!objects.empty()) {
		p.fill_table(objects);
	}
}

void MeshView::set_lamps(const std::vector<LiveLamp> &lamps)
{
	impl_->light(lamps);
}

Picture MeshView::take_picture(const Eye &eye, const MeshShot &shot)
{
	Impl &p = *impl_;
	Impl::Set &set = p.set_up(eye, shot);
	p.renderer->renderStandaloneView(set.view);
	set.scene->remove(p.sun);
	return p.read(p.target, filament::Texture::Type::FLOAT);
}

Picture MeshView::take_finished(const Eye &eye, const MeshShot &shot)
{
	Impl &p = *impl_;
	Impl::Set &set = p.set_up(eye, shot);
	filament::RenderTarget *to = p.in_a_windows_place();
	p.dress(set, to, shot.finished_from, 1);
	p.renderer->renderStandaloneView(set.view);
	p.undress(set);
	set.scene->remove(p.sun);
	return p.read(to, filament::Texture::Type::UBYTE);
}

FrameCost MeshView::time_frames(filament::SwapChain *to, const Eye &eye, const MeshShot &shot, int frames)
{
	Impl &p = *impl_;
	Impl::Set &set = p.set_up(eye, shot);
	constexpr int warming = 20;
	std::map<std::uint32_t, std::array<double, 2>> times; // By the frame's number: a frame is told of more than once.
	std::uint32_t first = 0;
	for (int i = 0; i < warming + frames; ++i) {
		if (p.renderer->beginFrame(to)) {
			p.renderer->render(set.view);
			p.renderer->endFrame();
		}
		p.engine.flushAndWait();
		for (const auto &f : p.renderer->getFrameInfoHistory(p.renderer->getMaxFrameHistorySize())) {
			if (i < warming) {
				first = std::max(first, f.frameId + 1);
			} else if (f.frameId >= first && f.endFrame > f.beginFrame && f.backendEndFrame > f.backendBeginFrame) {
				times[f.frameId] = {double(f.endFrame - f.beginFrame) / 1e6, double(f.backendEndFrame - f.backendBeginFrame) / 1e6};
			}
		}
	}
	p.in_a_row(set, warming * 2); // The card's clock goes up by then.
	FrameCost cost;
	cost.whole = p.in_a_row(set, frames * 2).whole * 1000 / (frames * 2);
	cost.frames = int(times.size());
	set.scene->remove(p.sun);
	p.free_target(); // Several views at this size would fill a card's memory. The renderer keeps pictures of its own.
	p.make_renderer();
	p.engine.flushAndWait();
	if (times.empty()) {
		return cost;
	}
	const auto median = [&](std::size_t which) {
		std::vector<double> v;
		for (const auto &t : times) {
			v.push_back(t.second[which]);
		}
		const auto middle = v.begin() + std::ptrdiff_t(v.size() / 2);
		std::nth_element(v.begin(), middle, v.end());
		return *middle;
	};
	cost.app = median(0), cost.backend = median(1);
	return cost;
}

Batch MeshView::draw_batch(const Eye &eye, const MeshShot &shot, int frames)
{
	Impl &p = *impl_;
	Impl::Set &set = p.set_up(eye, shot);
	if (shot.finished_from > 0) {
		p.dress(set, p.in_a_windows_place(), shot.finished_from, 1);
	}
	const Batch b = p.in_a_row(set, frames);
	if (shot.finished_from > 0) {
		p.undress(set);
	}
	set.scene->remove(p.sun);
	p.renderer->skipFrame(); // The end of a frame, for Filament to take back what it no longer needs.
	return b;
}

bool MeshView::present(filament::SwapChain *to, const Eye &eye, const MeshShot &shot, float scale, float exposure)
{
	Impl &p = *impl_;
	Impl::Set &set = p.set_up(eye, shot);
	p.dress(set, nullptr, scale, exposure);
	const bool begun = p.renderer->beginFrame(to);
	if (begun) {
		p.renderer->render(set.view);
		p.renderer->endFrame();
	}
	p.undress(set);
	set.scene->remove(p.sun);
	return begun;
}

std::size_t MeshView::materials() const
{
	return impl_->by_grid.colours.size() + impl_->by_grid.table_colours.size() + impl_->by_grid.own.size();
}

std::size_t MeshView::table_bytes() const
{
	return std::size_t(impl_->table.rows) * Impl::Table::in_row * Impl::Table::texels * 8;
}

std::size_t MeshView::grid_bytes() const
{
	const bake::LightGrid &g = impl_->grid;
	return std::size_t(g.nx) * std::size_t(g.ny) * std::size_t(g.nz) * 3 * 8; // Four half floats a texel.
}

} // namespace aif
