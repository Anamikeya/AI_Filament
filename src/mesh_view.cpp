#include "mesh_view.h"

#include "district.h"

#include <filament/Camera.h>
#include <filament/IndexBuffer.h>
#include <filament/IndirectLight.h>
#include <filament/LightManager.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderTarget.h>
#include <filament/RenderableManager.h>
#include <filament/Renderer.h>
#include <filament/Scene.h>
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
#include <cmath>
#include <cstddef>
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
	filament::Material *grid_material = nullptr, *probe_material = nullptr, *ambient_material = nullptr;
	filament::Texture *grid_light = nullptr;
	filament::IndirectLight *ambient = nullptr;
	std::array<fm::float3, 9> open_sky{};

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
		std::vector<utils::Entity> things;
		std::map<std::array<float, 3>, filament::MaterialInstance *> colours; // One material instance a colour.
		std::vector<filament::MaterialInstance *> own; // And one for each thing with a light of its own.
	};
	Set by_grid, by_one_light;

	filament::Texture *color = nullptr, *depth = nullptr;
	filament::RenderTarget *target = nullptr;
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

	~Impl()
	{
		for (Set *s : {&by_grid, &by_one_light}) {
			for (utils::Entity &e : s->things) {
				engine.destroy(e);
				utils::EntityManager::get().destroy(e);
			}
			for (auto &colour : s->colours) {
				destroy(colour.second);
			}
			for (filament::MaterialInstance *&m : s->own) {
				destroy(m);
			}
			destroy(s->view);
			destroy(s->scene);
		}
		destroy(target);
		destroy(color);
		destroy(depth);
		destroy(ambient);
		destroy(grid_light);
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
		std::vector<fm::half4> texels;
		texels.reserve(grid.light.size());
		for (const auto &v : grid.light) {
			texels.push_back(fm::half4(fm::float4{v[0], v[1], v[2], v[3]}));
		}
		grid.light.clear();
		const auto nx = std::uint32_t(grid.nx), ny = std::uint32_t(grid.ny * 3), nz = std::uint32_t(grid.nz);
		grid_light = Texture::Builder().width(nx).height(ny).depth(nz).levels(1).sampler(Texture::Sampler::SAMPLER_3D).format(Texture::InternalFormat::RGBA16F).build(engine);
		grid_light->setImage(engine, 0, 0, 0, 0, nx, ny, nz, hand_over<Texture::PixelBufferDescriptor>(std::move(texels), Texture::Format::RGBA, Texture::Type::HALF));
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

	template <typename Material>
	void place(const Shape &shape, const fm::mat4f &where, const Material &material)
	{
		if (shape.count == 0) {
			return;
		}
		for (Set *set : {&by_grid, &by_one_light}) {
			const utils::Entity e = utils::EntityManager::get().create();
			filament::RenderableManager::Builder(1)
				.boundingBox(shape.bounds)
				.geometry(0, filament::RenderableManager::PrimitiveType::TRIANGLES, shape.vertices, shape.indices, 0, shape.count)
				.material(0, material(*set))
				.castShadows(true)
				.receiveShadows(true)
				.build(engine, e);
			set->things.push_back(e);
			auto &transforms = engine.getTransformManager();
			transforms.create(e); // Does nothing where the renderable has made one.
			transforms.setTransform(transforms.getInstance(e), where);
			set->scene->addEntity(e);
		}
	}

	void start(const bake::Scene &scene, const std::vector<bake::Probe> &objects, vec3 sun_light, float sky_strength, const std::vector<Mover> &movers, const std::function<std::vector<char>(const char *)> &file)
	{
		const auto material = [&](const char *name) {
			const std::vector<char> bytes = file(name);
			auto *m = bytes.empty() ? nullptr : filament::Material::Builder().package(bytes.data(), bytes.size()).build(engine);
			if (!m) {
				throw std::runtime_error(std::string("Filament could not load the material ") + name);
			}
			return m;
		};
		renderer = engine.createRenderer();
		filament::Renderer::ClearOptions clear;
		clear.clearColor = {0, 0, 0, 0};
		clear.clear = true;
		renderer->setClearOptions(clear);
		camera_entity = utils::EntityManager::get().create();
		camera = engine.createCamera(camera_entity);
		camera->setExposure(1.0f); // The lab's units as they are.
		grid_material = material("grid.filamat");
		probe_material = material("probe.filamat");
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
			s->scene = engine.createScene();
			s->view = engine.createView();
			s->view->setScene(s->scene);
			s->view->setCamera(camera);
			s->view->setShadowType(filament::View::ShadowType::PCF);
			s->view->setPostProcessingEnabled(false);
			s->view->setBlendMode(filament::View::BlendMode::TRANSLUCENT);
			s->view->setMultiSampleAntiAliasingOptions({.enabled = true, .sampleCount = 4});
		}
		for (const bake::Mesh &mesh : scene.meshes) {
			shapes.push_back(shape_of(mesh));
		}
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
			place(shapes[std::size_t(p.mesh)],
				fm::mat4f(fm::float4{to_filament(t.x), 0}, fm::float4{to_filament(t.y), 0}, fm::float4{to_filament(t.z), 0}, fm::float4{to_filament(t.origin), 1}), 
				[&](Set &set) { return own && &set == &by_grid ? own_colour(set, p.albedo, light, movers) : colour(set, p.albedo, movers); });
		}
		if (!movers.empty()) {
			shapes.push_back(shape_of(ball_mesh(24)));
			const Shape ball = shapes.back();
			for (const Mover &m : movers) {
				place(ball, fm::mat4f::translation(to_filament(m.centre)) * fm::mat4f::scaling(m.radius), [&](Set &set) { return own_colour(set, m.albedo, m.light, movers); });
			}
		}
		engine.flushAndWait();
	}

	void size_target(int w, int h)
	{
		if (target && w == width && h == height) {
			return;
		}
		destroy(target);
		destroy(color);
		destroy(depth);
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
		shadows.mapSize = 2048;
		shadows.shadowCascades = 4;
		shadows.shadowFar = shot.shadow_distance;
		lights.setShadowOptions(lights.getInstance(sun), shadows);
		if (shot.sun) {
			set.scene->addEntity(sun);
		}
		camera->lookAt(fm::double3(to_filament(eye.from)), fm::double3(to_filament(eye.to)), {0, 1, 0});
		camera->setProjection(double(eye.vertical_fov_degrees), double(shot.width) / double(shot.height), 0.1, 4000.0);
		set.view->setViewport({0, 0, std::uint32_t(shot.width), std::uint32_t(shot.height)});
		set.view->setRenderTarget(target);
		return set;
	}
};

MeshView::MeshView(filament::Engine &engine, const bake::Scene &scene, bake::LightGrid grid, const std::vector<bake::Probe> &objects, vec3 sun, float sky_strength, const std::vector<Mover> &movers,
	const std::function<std::vector<char>(const char *)> &file)
	: impl_(std::make_unique<Impl>(engine))
{
	impl_->grid = std::move(grid);
	impl_->start(scene, objects, sun, sky_strength, movers, file);
}

MeshView::~MeshView() = default;

Picture MeshView::take_picture(const Eye &eye, const MeshShot &shot)
{
	Impl &p = *impl_;
	Impl::Set &set = p.set_up(eye, shot);
	p.renderer->renderStandaloneView(set.view);

	Picture picture{shot.width, shot.height, std::vector<float>(std::size_t(shot.width) * std::size_t(shot.height) * 4)};
	auto *done = new bool(false); // On the heap, as a read that comes too late still sets it.
	using filament::Texture;
	p.renderer->readPixels(p.target, 0, 0, std::uint32_t(shot.width), std::uint32_t(shot.height),
		Texture::PixelBufferDescriptor(picture.rgba.data(), picture.rgba.size() * sizeof(float), Texture::Format::RGBA, Texture::Type::FLOAT,
			[](void *, std::size_t, void *user) { *static_cast<bool *>(user) = true; }, done));
	for (int i = 0; i < 100 && !*done; ++i) {
		p.engine.flushAndWait();
	}
	set.scene->remove(p.sun);
	if (!*done) {
		new std::vector<float>(std::move(picture.rgba)); // It must outlive a read that may still come: let it.
		throw std::runtime_error("the picture could not be read back");
	}
	delete done;
	p.renderer->skipFrame();
	const std::size_t row = std::size_t(shot.width) * 4; // Filament hands over the top row first.
	for (std::size_t y = 0; y < std::size_t(shot.height) / 2; ++y) {
		const auto low = picture.rgba.begin() + std::ptrdiff_t(y * row), high = picture.rgba.begin() + std::ptrdiff_t((std::size_t(shot.height) - 1 - y) * row);
		std::swap_ranges(low, low + std::ptrdiff_t(row), high);
	}
	return picture;
}

FrameCost MeshView::time_frames(filament::SwapChain *to, const Eye &eye, const MeshShot &shot, int frames)
{
	Impl &p = *impl_;
	Impl::Set &set = p.set_up(eye, shot);
	constexpr int warming = 20;
	std::map<std::uint32_t, std::array<double, 3>> times[2]; // By the frame's number: a frame is told of more than once.
	for (const int under_way : {1, 3}) {
		auto &those = times[under_way > 1];
		std::uint32_t first = 0;
		for (int i = 0; i < warming + frames; ++i) {
			if (p.renderer->beginFrame(to)) {
				p.renderer->render(set.view);
				p.renderer->endFrame();
			}
			if ((i + 1) % under_way == 0 || i + 1 == warming + frames) {
				p.engine.flushAndWait();
			}
			for (const auto &f : p.renderer->getFrameInfoHistory(p.renderer->getMaxFrameHistorySize())) {
				if (i < warming) {
					first = std::max(first, f.frameId + 1);
				} else if (f.frameId >= first && f.gpuFrameDuration > 0 && f.endFrame > f.beginFrame && f.backendEndFrame > f.backendBeginFrame) {
					those[f.frameId] = {double(f.endFrame - f.beginFrame) / 1e6, double(f.backendEndFrame - f.backendBeginFrame) / 1e6, double(f.gpuFrameDuration) / 1e6};
				}
			}
		}
	}
	set.scene->remove(p.sun);
	FrameCost cost;
	cost.frames = int(std::min(times[0].size(), times[1].size()));
	if (cost.frames == 0) {
		return cost;
	}
	const auto rank = [](const auto &those, std::size_t which, std::size_t of_ten) {
		std::vector<double> v;
		for (const auto &t : those) {
			v.push_back(t.second[which]);
		}
		const std::size_t at = v.size() * of_ten / 10;
		std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(at), v.end());
		return v[at];
	};
	// The graphics card's clock runs on while it waits for the driver, as in the first frame after a pause: the frames that
	// took least are those in which it did not.
	cost.app = rank(times[0], 0, 5), cost.backend = rank(times[0], 1, 5), cost.gpu = rank(times[1], 2, 1);
	return cost;
}

std::size_t MeshView::materials() const
{
	return impl_->by_grid.colours.size() + impl_->by_grid.own.size();
}

std::size_t MeshView::grid_bytes() const
{
	const bake::LightGrid &g = impl_->grid;
	return std::size_t(g.nx) * std::size_t(g.ny) * std::size_t(g.nz) * 3 * 8; // Four half floats a texel.
}

} // namespace aif
