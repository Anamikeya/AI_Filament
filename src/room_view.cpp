#include "room_view.h"

#include "bake/light_grid.h"

#include <filament/Camera.h>
#include <filament/ColorGrading.h>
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
#include <filament/SwapChain.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/ToneMapper.h>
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
#include <stdexcept>
#include <utility>

namespace aif {

namespace fm = filament::math;
using rimgui::rt::vec2;
using rimgui::rt::vec3;

namespace {

struct Vertex {
	fm::float3 position;
	fm::quatf tangents;
	fm::float2 lightmap;
};

// The one ambient light's level by channel: the best found on the PC against the path-traced picture (README.md).
constexpr vec3 best_ambient{0.4f, 0.25f, 0.16f};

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

bool is_baked(Look look)
{
	return look == Look::BakedTwoLayers || look == Look::BakedOneLayer || look == Look::LightGrid;
}

// The direction a cubemap's texel looks in; faces +x, -x, +y, -y, +z, -z, u and v from -1 to 1 along its rows and columns.
vec3 cube_direction(int face, float u, float v)
{
	switch (face) {
	case 0: return rimgui::rt::normalize({1, -v, -u});
	case 1: return rimgui::rt::normalize({-1, -v, u});
	case 2: return rimgui::rt::normalize({u, 1, v});
	case 3: return rimgui::rt::normalize({u, -1, -v});
	case 4: return rimgui::rt::normalize({u, -v, 1});
	default: return rimgui::rt::normalize({-u, -v, -1});
	}
}

} // namespace

const char *name_of(Look look)
{
	switch (look) {
	case Look::EngineLight: return "engine_light";
	case Look::OneLight: return "one_light";
	case Look::BakedTwoLayers: return "baked_two_layers";
	case Look::BakedOneLayer: return "baked_one_layer";
	case Look::LightGrid: return "light_grid";
	case Look::Nothing: return "nothing";
	}
	return "?";
}

struct RoomView::Impl {
	filament::Engine &engine;
	CookedRoom room;
	filament::Renderer *renderer = nullptr;
	utils::Entity camera_entity, sun;
	filament::Camera *camera = nullptr;
	filament::Material *ambient_material = nullptr, *baked_material = nullptr, *baked_one_material = nullptr, *probe_material = nullptr, *grid_material = nullptr;
	filament::VertexBuffer *box_vertices = nullptr, *ball_vertices = nullptr;
	filament::IndexBuffer *box_indices = nullptr, *ball_indices = nullptr;
	std::size_t ball_index_count = 0;
	filament::Texture *sky_layer = nullptr, *sun_layer = nullptr, *both_layers = nullptr, *grid_light = nullptr;
	bake::LightGrid grid; // Its numbers only.
	filament::Texture *sky_cube = nullptr;
	filament::IndirectLight *ambient = nullptr, *engine_ambient = nullptr;
	filament::Skybox *skybox = nullptr;
	filament::ColorGrading *grading = nullptr;

	struct Drawn {
		utils::Entity entity;
		filament::MaterialInstance *material = nullptr;
	};
	struct Set {
		filament::Scene *scene = nullptr;
		filament::View *offscreen = nullptr, *screen = nullptr;
		std::vector<Drawn> boxes, balls;
	};
	std::array<Set, look_count> sets;

	struct Target {
		int width = 0, height = 0;
		filament::Texture *color = nullptr, *depth = nullptr;
		filament::RenderTarget *target = nullptr;
	};
	std::vector<Target> targets;

	Impl(filament::Engine &e, CookedRoom r) : engine(e), room(std::move(r)) {}

	template <typename T>
	void destroy(T *&thing)
	{
		if (thing) {
			engine.destroy(thing);
			thing = nullptr;
		}
	}

	void destroy(utils::Entity &entity)
	{
		if (entity) {
			engine.destroy(entity);
			utils::EntityManager::get().destroy(entity);
			entity = {};
		}
	}

	~Impl()
	{
		for (Set &s : sets) {
			for (auto *things : {&s.boxes, &s.balls}) {
				for (Drawn &d : *things) {
					destroy(d.entity);
					destroy(d.material);
				}
			}
			destroy(s.offscreen);
			destroy(s.screen);
			destroy(s.scene);
		}
		for (Target &t : targets) {
			destroy(t.target);
			destroy(t.color);
			destroy(t.depth);
		}
		destroy(ambient);
		destroy(engine_ambient);
		destroy(sky_cube);
		destroy(skybox);
		destroy(grading);
		destroy(sky_layer);
		destroy(sun_layer);
		destroy(both_layers);
		destroy(grid_light);
		destroy(box_vertices);
		destroy(box_indices);
		destroy(ball_vertices);
		destroy(ball_indices);
		destroy(sun);
		if (camera) {
			engine.destroyCameraComponent(camera_entity);
			utils::EntityManager::get().destroy(camera_entity);
		}
		destroy(ambient_material);
		destroy(baked_material);
		destroy(baked_one_material);
		destroy(probe_material);
		destroy(grid_material);
		destroy(renderer);
		engine.flushAndWait();
	}

	filament::VertexBuffer *vertex_buffer(std::vector<Vertex> vertices)
	{
		using filament::VertexAttribute;
		using Type = filament::VertexBuffer::AttributeType;
		auto *buffer = filament::VertexBuffer::Builder()
						   .vertexCount(std::uint32_t(vertices.size()))
						   .bufferCount(1)
						   .attribute(VertexAttribute::POSITION, 0, Type::FLOAT3, offsetof(Vertex, position), sizeof(Vertex))
						   .attribute(VertexAttribute::TANGENTS, 0, Type::FLOAT4, offsetof(Vertex, tangents), sizeof(Vertex))
						   .attribute(VertexAttribute::UV1, 0, Type::FLOAT2, offsetof(Vertex, lightmap), sizeof(Vertex))
						   .build(engine);
		buffer->setBufferAt(engine, 0, hand_over<filament::VertexBuffer::BufferDescriptor>(std::move(vertices)));
		return buffer;
	}

	filament::IndexBuffer *index_buffer(std::vector<std::uint16_t> indices)
	{
		auto *buffer = filament::IndexBuffer::Builder()
						   .indexCount(std::uint32_t(indices.size()))
						   .bufferType(filament::IndexBuffer::IndexType::USHORT)
						   .build(engine);
		buffer->setBuffer(engine, hand_over<filament::IndexBuffer::BufferDescriptor>(std::move(indices)));
		return buffer;
	}

	filament::Texture *layer(std::vector<std::uint32_t> texels)
	{
		using filament::Texture;
		auto *texture = Texture::Builder()
							.width(std::uint32_t(room.width))
							.height(std::uint32_t(room.height))
							.levels(1)
							.format(Texture::InternalFormat::R11F_G11F_B10F)
							.build(engine);
		texture->setImage(engine, 0, hand_over<Texture::PixelBufferDescriptor>(std::move(texels), Texture::Format::RGB, Texture::Type::UINT_10F_11F_11F_REV));
		return texture;
	}

	void make_grid()
	{
		using filament::Texture;
		grid = bake::light_grid(room.probes, room.sun, room.sky_strength);
		if (!grid.fits(Texture::getMaxTextureSize(engine, Texture::Sampler::SAMPLER_3D))) {
			throw std::runtime_error("the room's light grid is too large for this graphics card's 3D textures");
		}
		std::vector<fm::half4> texels;
		texels.reserve(grid.light.size());
		for (const auto &v : grid.light) {
			texels.push_back(fm::half4(fm::float4{v[0], v[1], v[2], v[3]}));
		}
		grid.light.clear();
		grid_light = Texture::Builder()
						 .width(std::uint32_t(grid.nx))
						 .height(std::uint32_t(grid.ny * 3))
						 .depth(std::uint32_t(grid.nz))
						 .levels(1)
						 .sampler(Texture::Sampler::SAMPLER_3D)
						 .format(Texture::InternalFormat::RGBA16F)
						 .build(engine);
		grid_light->setImage(engine, 0, 0, 0, 0, std::uint32_t(grid.nx), std::uint32_t(grid.ny * 3), std::uint32_t(grid.nz),
			hand_over<Texture::PixelBufferDescriptor>(std::move(texels), Texture::Format::RGBA, Texture::Type::HALF));
	}

	// The sky as a cubemap of the size and format the engine's prefilter makes, from sharp to what a matte surface gets.
	filament::Texture *cube_of_sky(const bake::Harmonics &open)
	{
		using filament::Texture;
		constexpr int size = 256, levels = 5;
		auto *cube = Texture::Builder()
						 .width(size)
						 .height(size)
						 .levels(levels)
						 .sampler(Texture::Sampler::SAMPLER_CUBEMAP)
						 .format(Texture::InternalFormat::R11F_G11F_B10F)
						 .build(engine);
		for (int level = 0; level < levels; ++level) {
			const int n = size >> level;
			const float blur = float(level) / float(levels - 1);
			std::vector<std::uint32_t> texels;
			texels.reserve(std::size_t(n) * std::size_t(n) * 6);
			for (int face = 0; face < 6; ++face) {
				for (int y = 0; y < n; ++y) {
					for (int x = 0; x < n; ++x) {
						const vec3 d = cube_direction(face, (float(x) + 0.5f) / float(n) * 2 - 1, (float(y) + 0.5f) / float(n) * 2 - 1);
						const vec3 light = room.room.sky.radiance(d) * (1 - blur) + bake::evaluate(open, d) * blur;
						texels.push_back(pack_r11g11b10f(light * best_ambient * room.sky_strength));
					}
				}
			}
			cube->setImage(engine, std::size_t(level), 0, 0, 0, std::uint32_t(n), std::uint32_t(n), 6,
				hand_over<Texture::PixelBufferDescriptor>(std::move(texels), Texture::Format::RGB, Texture::Type::UINT_10F_11F_11F_REV));
		}
		return cube;
	}

	void make_boxes()
	{
		bake::Lightmap map; // Only what lightmap_uv reads.
		map.width = room.width;
		map.height = room.height;
		std::vector<Vertex> vertices;
		std::vector<std::uint16_t> indices;
		for (std::size_t b = 0; b < room.room.boxes.size(); ++b) {
			for (int f = 0; f < 6; ++f) {
				const bake::Face face = bake::face_of(room.room.boxes[b], f);
				const std::size_t first = vertices.size();
				for (const vec2 at : {vec2{0, 0}, vec2{1, 0}, vec2{1, 1}, vec2{0, 1}}) {
					const vec2 uv = bake::lightmap_uv(map, room.charts[b * 6 + std::size_t(f)], at.x, at.y);
					vertices.push_back({to_filament(face.origin + face.edge_u * at.x + face.edge_v * at.y), frame_round(face.normal), {uv.x, uv.y}});
				}
				for (const unsigned i : {0u, 1u, 2u, 0u, 2u, 3u}) {
					indices.push_back(std::uint16_t(first + i));
				}
			}
		}
		if (vertices.empty() || vertices.size() > 65535) {
			throw std::runtime_error("a room of " + std::to_string(room.room.boxes.size()) + " boxes cannot be drawn");
		}
		box_vertices = vertex_buffer(std::move(vertices));
		box_indices = index_buffer(std::move(indices));
	}

	// A sphere of diameter 1, as the lab's.
	void make_ball()
	{
		constexpr int around = 48, down = 24;
		const float pi = rimgui::rt::pi;
		std::vector<Vertex> vertices;
		std::vector<std::uint16_t> indices;
		for (int y = 0; y <= down; ++y) {
			for (int x = 0; x <= around; ++x) {
				const float a = float(x) / around * 2 * pi, e = float(y) / down * pi;
				const vec3 n{std::sin(e) * std::sin(a), std::cos(e), std::sin(e) * std::cos(a)};
				vertices.push_back({to_filament(n * 0.5f), frame_round(n), {0, 0}});
				if (x < around && y < down) {
					const int i = y * (around + 1) + x, below = i + around + 1;
					for (const int k : {i, below, below + 1, i, below + 1, i + 1}) {
						indices.push_back(std::uint16_t(k));
					}
				}
			}
		}
		ball_index_count = indices.size();
		ball_vertices = vertex_buffer(std::move(vertices));
		ball_indices = index_buffer(std::move(indices));
	}

	Drawn object(filament::Scene &scene, filament::Material &material, vec3 albedo, filament::Box bounds, filament::VertexBuffer *vertices,
		filament::IndexBuffer *indices, std::size_t first, std::size_t count)
	{
		Drawn d;
		d.entity = utils::EntityManager::get().create();
		d.material = material.createInstance();
		d.material->setParameter("baseColor", to_filament(albedo));
		filament::RenderableManager::Builder(1)
			.boundingBox(bounds)
			.geometry(0, filament::RenderableManager::PrimitiveType::TRIANGLES, vertices, indices, first, count)
			.material(0, d.material)
			.castShadows(true)
			.receiveShadows(true)
			.build(engine, d.entity);
		scene.addEntity(d.entity);
		return d;
	}

	void light_ball(std::size_t i)
	{
		const Ball &ball = room.balls[i];
		const bake::Probe light = room.probes.sample(room.room, ball.centre);
		fm::float3 sh[9];
		for (std::size_t k = 0; k < 9; ++k) {
			sh[k] = to_filament(light.sky[k] * room.sky_strength + light.sun[k] * room.sun);
		}
		auto &transforms = engine.getTransformManager();
		for (int l = 0; l < look_count; ++l) {
			if (Look(l) == Look::Nothing) {
				continue;
			}
			const Drawn &d = sets[std::size_t(l)].balls[i];
			transforms.setTransform(transforms.getInstance(d.entity), fm::mat4f::translation(to_filament(ball.centre)) * fm::mat4f::scaling(ball.radius * 2));
			if (is_baked(Look(l))) {
				d.material->setParameter("harmonics", sh, 9);
			}
		}
		set_occluders();
	}

	// The balls, for the baked light they keep from what is near them (materials/occlusion.glsl).
	void set_occluders()
	{
		fm::float4 occluders[8]{};
		const int count = int(std::min(room.balls.size(), std::size_t(8)));
		for (int i = 0; i < count; ++i) {
			const Ball &ball = room.balls[std::size_t(i)];
			occluders[i] = {ball.centre.x, ball.centre.y, ball.centre.z, ball.radius};
		}
		for (int l = 0; l < look_count; ++l) {
			if (!is_baked(Look(l))) {
				continue;
			}
			for (const auto *things : {&sets[std::size_t(l)].boxes, &sets[std::size_t(l)].balls}) {
				for (const Drawn &d : *things) {
					d.material->setParameter("occluders", occluders, 8);
					d.material->setParameter("occluderCount", count);
				}
			}
		}
	}

	void start(const std::function<std::vector<char>(const char *)> &file)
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
		camera->lookAt(fm::double3(to_filament(room.eye)), fm::double3(to_filament(room.target)), {0, 1, 0});
		ambient_material = material("ambient.filamat");
		baked_material = material("baked.filamat");
		baked_one_material = material("baked_one.filamat");
		probe_material = material("probe.filamat");
		grid_material = material("grid.filamat");

		sky_layer = layer(room.sky);
		sun_layer = layer(room.sun_bounced);
		both_layers = layer(room.both);
		make_grid();
		make_boxes();
		make_ball();

		sun = utils::EntityManager::get().create();
		filament::LightManager::Builder(filament::LightManager::Type::DIRECTIONAL)
			.castShadows(true)
			.direction(to_filament(-room.room.sun_direction))
			.color(filament::LinearColor{room.sun.x, room.sun.y, room.sun.z})
			.intensity(1.0f)
			.build(engine, sun);
		const bake::Harmonics open = bake::open_sky(room.room.sky);
		fm::float3 sh[9];
		for (std::size_t i = 0; i < 9; ++i) {
			sh[i] = to_filament(open[i] * best_ambient * room.sky_strength);
		}
		ambient = filament::IndirectLight::Builder().irradiance(3, sh).intensity(1).build(engine);
		sky_cube = cube_of_sky(open);
		// As the engine builds it. Given a cubemap for the irradiance too, Filament reads matte light from the blurred end of
		// the reflections.
		engine_ambient = filament::IndirectLight::Builder().reflections(sky_cube).irradiance(sky_cube).intensity(1).build(engine);
		const vec3 sky = room.room.sky.horizon * (room.sky_strength * room.exposure); // A plain colour, not touched by exposure.
		skybox = filament::Skybox::Builder().color({sky.x, sky.y, sky.z, 1}).build(engine);
		const filament::ACESLegacyToneMapper aces; // The curve the lab shows its pictures through.
		grading = filament::ColorGrading::Builder().toneMapper(&aces).build(engine);

		const filament::TextureSampler linear(filament::TextureSampler::MinFilter::LINEAR, filament::TextureSampler::MagFilter::LINEAR);
		for (int l = 0; l < look_count; ++l) {
			const Look look = Look(l);
			Set &s = sets[std::size_t(l)];
			s.scene = engine.createScene();
			s.scene->addEntity(sun);
			for (auto **view : {&s.offscreen, &s.screen}) {
				*view = engine.createView();
				(*view)->setScene(s.scene);
				(*view)->setCamera(camera);
				(*view)->setShadowType(filament::View::ShadowType::PCF);
			}
			s.offscreen->setPostProcessingEnabled(false);
			s.offscreen->setBlendMode(filament::View::BlendMode::TRANSLUCENT);
			s.screen->setColorGrading(grading);
			s.screen->setAntiAliasing(filament::View::AntiAliasing::FXAA);
			if (look == Look::Nothing) {
				continue;
			}
			if (!is_baked(look)) {
				s.scene->setIndirectLight(look == Look::EngineLight ? engine_ambient : ambient);
			}
			filament::Material *still = !is_baked(look) ? ambient_material : look == Look::BakedTwoLayers ? baked_material : look == Look::LightGrid ? grid_material : baked_one_material;
			for (std::size_t b = 0; b < room.room.boxes.size(); ++b) {
				const bake::Box &box = room.room.boxes[b];
				const Drawn d = object(*s.scene, *still, box.albedo, {to_filament((box.lo + box.hi) * 0.5f), to_filament((box.hi - box.lo) * 0.5f)}, box_vertices,
					box_indices, b * 36, 36);
				if (look == Look::BakedTwoLayers) {
					d.material->setParameter("lightmapSky", sky_layer, linear);
					d.material->setParameter("lightmapSun", sun_layer, linear);
					d.material->setParameter("sunColor", to_filament(room.sun));
					d.material->setParameter("skyStrength", room.sky_strength);
				} else if (look == Look::BakedOneLayer) {
					d.material->setParameter("lightmap", both_layers, linear);
				} else if (look == Look::LightGrid) {
					d.material->setParameter("light", grid_light, linear);
					d.material->setParameter("gridOrigin", to_filament(grid.origin));
					d.material->setParameter("gridSize", fm::float3{float(grid.nx), float(grid.ny), float(grid.nz)});
					d.material->setParameter("gridSpacing", grid.spacing);
					d.material->setParameter("gridOffSurface", grid.off_surface);
				}
				s.boxes.push_back(d);
			}
			for (const Ball &ball : room.balls) {
				s.balls.push_back(object(*s.scene, is_baked(look) ? *probe_material : *ambient_material, ball.albedo, {{0, 0, 0}, {0.5f, 0.5f, 0.5f}},
					ball_vertices, ball_indices, 0, ball_index_count));
			}
		}
		for (std::size_t i = 0; i < room.balls.size(); ++i) {
			light_ball(i);
		}
		engine.flushAndWait(); // The lightmaps are on the graphics card from here on.
	}

	filament::RenderTarget *target(int width, int height)
	{
		for (const Target &t : targets) {
			if (t.width == width && t.height == height) {
				return t.target;
			}
		}
		using filament::RenderTarget;
		using filament::Texture;
		Target t{width, height};
		const auto make = [&](Texture::InternalFormat format, Texture::Usage usage) {
			return Texture::Builder().width(std::uint32_t(width)).height(std::uint32_t(height)).levels(1).format(format).usage(usage).build(engine);
		};
		t.color = make(Texture::InternalFormat::RGBA16F, Texture::Usage::COLOR_ATTACHMENT | Texture::Usage::SAMPLEABLE | Texture::Usage::BLIT_SRC);
		t.depth = make(Texture::InternalFormat::DEPTH24, Texture::Usage::DEPTH_ATTACHMENT);
		t.target = RenderTarget::Builder()
					   .texture(RenderTarget::AttachmentPoint::COLOR, t.color)
					   .texture(RenderTarget::AttachmentPoint::DEPTH, t.depth)
					   .build(engine);
		targets.push_back(t);
		return t.target;
	}

	void set_up(filament::View &view, const Shadows &shadows, int width, int height, int msaa)
	{
		camera->setProjection(double(room.vertical_fov_degrees), double(width) / double(height), 0.05, 200.0);
		view.setViewport({0, 0, std::uint32_t(width), std::uint32_t(height)});
		view.setMultiSampleAntiAliasingOptions({.enabled = msaa > 1, .sampleCount = std::uint8_t(msaa)});
		view.setShadowingEnabled(shadows.on);
		auto &lights = engine.getLightManager();
		filament::LightManager::ShadowOptions o;
		o.mapSize = std::uint32_t(shadows.map);
		o.shadowCascades = std::uint8_t(shadows.cascades);
		o.shadowFar = shadows.distance;
		o.stable = shadows.stable;
		if (shadows.stable) {
			o.lispsm = false; // As the engine sets them.
		}
		lights.setShadowOptions(lights.getInstance(sun), o);
	}
};

RoomView::RoomView(filament::Engine &engine, CookedRoom room, const std::function<std::vector<char>(const char *)> &file)
	: impl_(std::make_unique<Impl>(engine, std::move(room)))
{
	impl_->start(file);
}

RoomView::~RoomView() = default;

const CookedRoom &RoomView::room() const
{
	return impl_->room;
}

double RoomView::draw_offscreen(Look look, const Shadows &shadows, int width, int height, int times)
{
	Impl &p = *impl_;
	filament::View &view = *p.sets[std::size_t(look)].offscreen;
	p.set_up(view, shadows, width, height, 1);
	p.camera->setExposure(1.0f);
	view.setRenderTarget(p.target(width, height));
	p.engine.flushAndWait();
	const auto from = std::chrono::steady_clock::now();
	for (int i = 0; i < times; ++i) {
		p.renderer->renderStandaloneView(&view);
	}
	p.engine.flushAndWait();
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
	p.renderer->skipFrame(); // The end of a frame, for Filament to take back what it no longer needs.
	return seconds;
}

Picture RoomView::take_picture(Look look, int width, int height)
{
	Impl &p = *impl_;
	filament::View &view = *p.sets[std::size_t(look)].offscreen;
	p.set_up(view, {true, 2048, 3, 40, false}, width, height, 4);
	p.camera->setExposure(1.0f);
	filament::RenderTarget *target = p.target(width, height);
	view.setRenderTarget(target);
	p.renderer->renderStandaloneView(&view);
	Picture picture{width, height, std::vector<float>(std::size_t(width) * std::size_t(height) * 4)};
	auto *done = new bool(false); // On the heap, as a read that comes too late still sets it.
	using filament::Texture;
	p.renderer->readPixels(target, 0, 0, std::uint32_t(width), std::uint32_t(height),
		Texture::PixelBufferDescriptor(picture.rgba.data(), picture.rgba.size() * sizeof(float), Texture::Format::RGBA, Texture::Type::FLOAT,
			[](void *, std::size_t, void *user) { *static_cast<bool *>(user) = true; }, done));
	for (int i = 0; i < 100 && !*done; ++i) {
		p.engine.flushAndWait(); // Runs the callback once the pixels are here.
	}
	if (!*done) {
		// The buffer must outlive a read that may still come: let it.
		new std::vector<float>(std::move(picture.rgba));
		throw std::runtime_error("the picture could not be read back");
	}
	delete done;
	p.renderer->skipFrame();
	// Filament hands over the top row first.
	const std::size_t row = std::size_t(width) * 4;
	for (std::size_t y = 0; y < std::size_t(height) / 2; ++y) {
		const auto low = picture.rgba.begin() + std::ptrdiff_t(y * row), high = picture.rgba.begin() + std::ptrdiff_t((std::size_t(height) - 1 - y) * row);
		std::swap_ranges(low, low + std::ptrdiff_t(row), high);
	}
	return picture;
}

bool RoomView::present(filament::SwapChain *to, Look look, int width, int height, float scale)
{
	Impl &p = *impl_;
	Impl::Set &s = p.sets[std::size_t(look)];
	p.set_up(*s.screen, {}, width, height, 1);
	p.camera->setExposure(1 / p.room.exposure); // Filament takes how much light is wanted for white: more is darker.
	s.screen->setDynamicResolutionOptions({.minScale = {scale, scale}, .maxScale = {scale, scale}, .enabled = scale < 1, .homogeneousScaling = true});
	s.scene->setSkybox(p.skybox);
	const bool begun = p.renderer->beginFrame(to);
	if (begun) {
		p.renderer->render(s.screen);
		p.renderer->endFrame();
	}
	s.scene->setSkybox(nullptr); // The offscreen pictures are of the room alone.
	return begun;
}

void RoomView::move_ball(std::size_t ball, vec3 centre)
{
	impl_->room.balls.at(ball).centre = centre;
	impl_->light_ball(ball);
}

std::size_t RoomView::texture_bytes(Look look) const
{
	const std::size_t one = impl_->both_layers ? std::size_t(impl_->room.width) * std::size_t(impl_->room.height) * 4 : 0;
	const bake::LightGrid &g = impl_->grid;
	const std::size_t grid = std::size_t(g.nx) * std::size_t(g.ny) * std::size_t(g.nz) * 3 * 8; // Four half floats a texel.
	return look == Look::BakedTwoLayers ? 2 * one : look == Look::BakedOneLayer ? one : look == Look::LightGrid ? grid : 0;
}

} // namespace aif
