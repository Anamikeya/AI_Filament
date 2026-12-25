#include "filament_room.h"

#include "bake/light_grid.h"

#include <filament/Camera.h>
#include <filament/Engine.h>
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
#include <math/vec3.h>
#include <utils/Entity.h>
#include <utils/EntityManager.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WGL
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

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

fm::float3 to_filament(vec3 v)
{
	return {v.x, v.y, v.z};
}

fm::mat4 to_filament(const rimgui::rt::mat4 &m)
{
	fm::mat4 out;
	for (int c = 0; c < 4; ++c) {
		for (int r = 0; r < 4; ++r) {
			out[std::size_t(c)][std::size_t(r)] = double(m.at(r, c));
		}
	}
	return out;
}

fm::quatf frame_round(vec3 normal)
{
	const vec3 n = rimgui::rt::normalize(normal);
	const vec3 t = rimgui::rt::normalize(rimgui::rt::cross(std::fabs(n.y) < 0.9f ? vec3{0, 1, 0} : vec3{1, 0, 0}, n));
	const vec3 b = rimgui::rt::cross(n, t);
	return fm::mat3f::packTangentFrame({to_filament(t), to_filament(b), to_filament(n)}, sizeof(float));
}

template <typename Descriptor = filament::backend::BufferDescriptor, typename T, typename... More>
Descriptor hand_over(std::vector<T> data, More... more)
{
	auto *kept = new std::vector<T>(std::move(data));
	return {kept->data(), kept->size() * sizeof(T), more..., [](void *, std::size_t, void *user) { delete static_cast<std::vector<T> *>(user); }, kept};
}

GLuint float_texture(int width, int height, const std::vector<vec3> &texels)
{
	GLuint id = 0;
	glGenTextures(1, &id);
	glBindTexture(GL_TEXTURE_2D, id);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	// 32 bits a texel, and every phone with OpenGL ES 3.0 can filter it.
	glTexImage2D(GL_TEXTURE_2D, 0, GL_R11F_G11F_B10F, width, height, 0, GL_RGB, GL_FLOAT, texels.data());
	for (const auto &[name, value] : {std::pair{GL_TEXTURE_MIN_FILTER, GL_LINEAR}, {GL_TEXTURE_MAG_FILTER, GL_LINEAR}, {GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE},
			 {GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE}, {GL_TEXTURE_MAX_LEVEL, 0}}) {
		glTexParameteri(GL_TEXTURE_2D, GLenum(name), value);
	}
	glBindTexture(GL_TEXTURE_2D, 0);
	return id;
}

} // namespace

struct FilamentRoom::Impl {
	filament::Engine *engine = nullptr;
	filament::Renderer *renderer = nullptr;
	std::vector<std::array<int, 5>> renderer_sizes; // Width, height, MSAA, shadow map, cascades drawn with it.
	utils::Entity camera_entity, sun;
	filament::Camera *camera = nullptr;
	filament::Material *baked_material = nullptr, *probe_material = nullptr, *ambient_material = nullptr, *grid_material = nullptr;

	// The boxes, in world space, and one ball.
	filament::VertexBuffer *box_vertices = nullptr, *ball_vertices = nullptr;
	filament::IndexBuffer *box_indices = nullptr, *ball_indices = nullptr;
	std::size_t ball_index_count = 0;
	std::vector<bake::Box> built_boxes;
	std::size_t built_bake = 0;
	bool built = false;

	GLuint lightmap_ids[2]{};
	filament::Texture *lightmaps[2]{};
	int lightmap_width = 0, lightmap_height = 0;

	// What is drawn, once a kind of lighting: its scene and the objects in it.
	struct Drawn {
		utils::Entity entity;
		filament::MaterialInstance *material = nullptr;
	};
	struct Variant {
		filament::Scene *scene = nullptr;
		filament::View *view = nullptr;
		std::vector<Drawn> boxes, balls;
		bool has_sun = false;
	};
	std::array<Variant, 3> variants;

	// The grid's texture, and what they were made of.
	filament::Texture *grid_light = nullptr;
	bake::LightGrid grid; // Its numbers only.
	std::size_t grid_bake = 0;
	int grid_sun_version = 0, built_sun_version = 0; // Of the bake's sun layers (bake::set_sun).
	vec3 grid_sun;
	float grid_sky = 0;
	filament::IndirectLight *ambient = nullptr;
	bake::Sky ambient_sky;
	vec3 ambient_strength;

	// The lab's output textures as Filament render targets: one a side of the comparison.
	struct Target {
		std::uint64_t version = 0; // The lab texture's: its name may be used again for another.
		std::uint64_t used = 0;
		filament::Texture *color = nullptr, *depth = nullptr;
		filament::RenderTarget *target = nullptr;
	};
	std::array<Target, 2> targets;
	std::uint64_t uses = 0;

	filament::Material *load(const std::filesystem::path &file)
	{
		std::ifstream in(file, std::ios::binary);
		const std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		filament::Material *m = bytes.empty() ? nullptr : filament::Material::Builder().package(bytes.data(), bytes.size()).build(*engine);
		if (!m) {
			throw std::runtime_error("Filament could not load the material " + file.string());
		}
		return m;
	}

	template <typename T>
	void destroy(T *&thing)
	{
		if (thing) {
			engine->destroy(thing);
			thing = nullptr;
		}
	}

	void destroy(std::vector<Drawn> &things)
	{
		for (Drawn &d : things) {
			engine->destroy(d.entity); // Its renderable and transform.
			utils::EntityManager::get().destroy(d.entity);
			engine->destroy(d.material);
		}
		things.clear();
	}

	void release(Target &t)
	{
		destroy(t.target);
		destroy(t.color);
		destroy(t.depth);
		t = {};
	}

	void start(const std::filesystem::path &materials)
	{
#ifdef _WIN32
		// Contexts can only be made to share while neither is in use on another thread: let go of the lab's meanwhile.
		GLFWwindow *window = glfwGetCurrentContext();
		HGLRC shared = window ? glfwGetWGLContext(window) : nullptr;
		if (!shared) {
			throw std::runtime_error("no OpenGL context to share with Filament");
		}
		glFinish();
		glfwMakeContextCurrent(nullptr);
		engine = filament::Engine::Builder().backend(filament::Engine::Backend::OPENGL).sharedContext(shared).build();
		glfwMakeContextCurrent(window);
#else
		throw std::runtime_error("sharing a context with Filament is written for Windows only");
#endif
		if (!engine) {
			throw std::runtime_error("Filament could not start");
		}
		start_renderer();
		camera_entity = utils::EntityManager::get().create();
		camera = engine->createCamera(camera_entity);
		camera->setExposure(1.0f); // The lab's units as they are: a light of 1 adds 1.
		baked_material = load(materials / "baked.filamat");
		probe_material = load(materials / "probe.filamat");
		ambient_material = load(materials / "ambient.filamat");
		grid_material = load(materials / "grid.filamat");
		sun = utils::EntityManager::get().create();
		filament::LightManager::Builder(filament::LightManager::Type::DIRECTIONAL).castShadows(true).build(*engine, sun);
		for (Variant &v : variants) {
			v.scene = engine->createScene();
			v.view = engine->createView();
			v.view->setScene(v.scene);
			v.view->setCamera(camera);
			v.view->setPostProcessingEnabled(false); // Linear HDR out: the lab tonemaps.
			v.view->setBlendMode(filament::View::BlendMode::TRANSLUCENT);
			v.view->setShadowType(filament::View::ShadowType::PCF);
		}
		make_ball();
	}

	void start_renderer()
	{
		destroy(renderer);
		renderer = engine->createRenderer();
		filament::Renderer::ClearOptions clear;
		clear.clearColor = {0, 0, 0, 0};
		clear.clear = true;
		renderer->setClearOptions(clear);
		renderer_sizes.clear();
	}

	// Filament keeps the textures it draws through, by size, and lets old ones go only at the end of a frame shown in a
	// window, which this never does. So a renderer that has drawn at several sizes is replaced, and its textures with it.
	void limit_memory(const std::array<int, 5> &sizes)
	{
		if (std::find(renderer_sizes.begin(), renderer_sizes.end(), sizes) == renderer_sizes.end()) {
			if (renderer_sizes.size() >= 4) {
				start_renderer();
			}
			renderer_sizes.push_back(sizes);
		}
	}

	void make_ball()
	{
		const auto mesh = rimgui::rt::make_sphere();
		std::vector<Vertex> vertices;
		for (const auto &v : mesh.vertices) {
			vertices.push_back({to_filament(v.position), frame_round(v.normal), {0, 0}});
		}
		ball_index_count = mesh.indices.size();
		ball_vertices = vertex_buffer(vertices);
		ball_indices = index_buffer({mesh.indices.begin(), mesh.indices.end()});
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
						   .build(*engine);
		buffer->setBufferAt(*engine, 0, hand_over(std::move(vertices)));
		return buffer;
	}

	filament::IndexBuffer *index_buffer(std::vector<std::uint32_t> indices)
	{
		auto *buffer = filament::IndexBuffer::Builder()
						   .indexCount(std::uint32_t(indices.size()))
						   .bufferType(filament::IndexBuffer::IndexType::UINT)
						   .build(*engine);
		buffer->setBuffer(*engine, hand_over(std::move(indices)));
		return buffer;
	}

	void destroy_grid_users()
	{
		destroy(variants[std::size_t(Lighting::Grid)].boxes);
	}

	// The grid for this bake, sun and sky. The two layers are added up here, so that the shader reads one.
	void build_grid(const SceneView &scene, const bake::Baked &baked)
	{
		const bool same_bake = grid_light && grid_bake == baked.fingerprint;
		if (same_bake && grid_sun_version == baked.sun_version && length(grid_sun - scene.sun) == 0 && grid_sky == scene.sky_strength) {
			return;
		}
		using filament::Texture;
		grid = bake::light_grid(baked.probes, scene.sun, scene.sky_strength);
		if (!grid.fits(Texture::getMaxTextureSize(*engine, Texture::Sampler::SAMPLER_3D))) {
			throw std::runtime_error("the light grid is too large for this graphics card's 3D textures: use a larger probe spacing");
		}
		std::vector<fm::half4> light;
		light.reserve(grid.light.size());
		for (const auto &v : grid.light) {
			light.push_back(fm::half4(fm::float4{v[0], v[1], v[2], v[3]}));
		}
		grid.light.clear();
		if (!same_bake) { // A new sun or sky only fills the texture anew.
			destroy_grid_users();
			destroy(grid_light);
			grid_light = Texture::Builder()
							 .width(std::uint32_t(grid.nx))
							 .height(std::uint32_t(grid.ny * 3))
							 .depth(std::uint32_t(grid.nz))
							 .levels(1)
							 .sampler(Texture::Sampler::SAMPLER_3D)
							 .format(Texture::InternalFormat::RGBA16F)
							 .build(*engine);
		}
		grid_light->setImage(*engine, 0, 0, 0, 0, std::uint32_t(grid.nx), std::uint32_t(grid.ny * 3), std::uint32_t(grid.nz),
			hand_over<Texture::PixelBufferDescriptor>(std::move(light), Texture::Format::RGBA, Texture::Type::HALF));
		grid_bake = baked.fingerprint;
		grid_sun_version = baked.sun_version;
		grid_sun = scene.sun;
		grid_sky = scene.sky_strength;
	}

	void set_grid(filament::MaterialInstance &m)
	{
		using filament::TextureSampler;
		m.setParameter("light", grid_light, TextureSampler(TextureSampler::MinFilter::LINEAR, TextureSampler::MagFilter::LINEAR));
		m.setParameter("gridOrigin", to_filament(grid.origin));
		m.setParameter("gridSize", fm::float3{float(grid.nx), float(grid.ny), float(grid.nz)});
		m.setParameter("gridSpacing", grid.spacing);
		m.setParameter("gridOffSurface", grid.off_surface);
	}

	void clear_boxes()
	{
		for (Variant &v : variants) {
			destroy(v.boxes);
		}
		destroy(box_vertices);
		destroy(box_indices);
		destroy_grid_users();
		destroy(grid_light);
		for (int i = 0; i < 2; ++i) {
			destroy(lightmaps[i]);
		}
		engine->flushAndWait(); // Before the lab deletes what Filament was reading.
		glDeleteTextures(2, lightmap_ids);
		lightmap_ids[0] = lightmap_ids[1] = 0;
		built = false;
	}

	// One of the lightmap's OpenGL textures, as Filament's.
	filament::Texture *imported(GLuint id)
	{
		return filament::Texture::Builder()
			.width(std::uint32_t(lightmap_width))
			.height(std::uint32_t(lightmap_height))
			.levels(1)
			.format(filament::Texture::InternalFormat::R11F_G11F_B10F)
			.usage(filament::Texture::Usage::SAMPLEABLE)
			.import(std::intptr_t(id))
			.build(*engine);
	}

	void build_boxes(const SceneView &scene, const bake::Baked &baked)
	{
		const auto same = [](const bake::Box &a, const bake::Box &b) {
			return length(a.lo - b.lo) == 0 && length(a.hi - b.hi) == 0;
		};
		if (built && built_bake == baked.fingerprint && std::equal(built_boxes.begin(), built_boxes.end(), scene.room.boxes.begin(), scene.room.boxes.end(), same)) {
			if (built_sun_version != baked.sun_version && lightmap_ids[1]) {
				// The sun has moved along its baked arc: the same texture, filled anew.
				glBindTexture(GL_TEXTURE_2D, lightmap_ids[1]);
				glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
				glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, lightmap_width, lightmap_height, GL_RGB, GL_FLOAT, baked.lightmap.sun.data());
				glBindTexture(GL_TEXTURE_2D, 0);
				glFinish();
				// Filament draws in a context of its own, which need not see the change before it binds the texture again:
				// it is handed over anew.
				destroy(lightmaps[1]);
				lightmaps[1] = imported(lightmap_ids[1]);
				const filament::TextureSampler linear(filament::TextureSampler::MinFilter::LINEAR, filament::TextureSampler::MagFilter::LINEAR);
				for (const Drawn &d : variants[std::size_t(Lighting::Baked)].boxes) {
					d.material->setParameter("lightmapSun", lightmaps[1], linear);
				}
				built_sun_version = baked.sun_version;
			}
			return;
		}
		clear_boxes();
		const auto &boxes = scene.room.boxes;
		if (boxes.empty()) {
			return;
		}
		if (baked.lightmap.charts.size() != boxes.size() * 6) {
			throw std::runtime_error("the lightmap is of another room");
		}
		std::vector<Vertex> vertices;
		std::vector<std::uint32_t> indices;
		for (std::size_t b = 0; b < boxes.size(); ++b) {
			for (int f = 0; f < 6; ++f) {
				const bake::Face face = bake::face_of(boxes[b], f);
				const auto first = std::uint32_t(vertices.size());
				for (const vec2 at : {vec2{0, 0}, vec2{1, 0}, vec2{1, 1}, vec2{0, 1}}) {
					const vec2 uv = bake::lightmap_uv(baked.lightmap, baked.lightmap.charts[b * 6 + std::size_t(f)], at.x, at.y);
					vertices.push_back({to_filament(face.origin + face.edge_u * at.x + face.edge_v * at.y), frame_round(face.normal), {uv.x, uv.y}});
				}
				for (const unsigned i : {0u, 1u, 2u, 0u, 2u, 3u}) {
					indices.push_back(first + i);
				}
			}
		}
		box_vertices = vertex_buffer(std::move(vertices));
		box_indices = index_buffer(std::move(indices));

		lightmap_width = baked.lightmap.width;
		lightmap_height = baked.lightmap.height;
		lightmap_ids[0] = float_texture(lightmap_width, lightmap_height, baked.lightmap.sky);
		lightmap_ids[1] = float_texture(lightmap_width, lightmap_height, baked.lightmap.sun);
		glFinish(); // So the pixels are there when Filament's context looks.
		for (int i = 0; i < 2; ++i) {
			lightmaps[i] = imported(lightmap_ids[i]);
		}
		for (const std::size_t k : {std::size_t(Lighting::Baked), std::size_t(Lighting::OneLight)}) {
			add_boxes(k, boxes, k == std::size_t(Lighting::Baked) ? baked_material : ambient_material);
		}
		built_boxes = boxes;
		built_bake = baked.fingerprint;
		built_sun_version = baked.sun_version;
		built = true;
	}

	void add_boxes(std::size_t k, const std::vector<bake::Box> &boxes, filament::Material *material)
	{
		{
			for (std::size_t b = 0; b < boxes.size(); ++b) {
				Drawn d;
				d.entity = utils::EntityManager::get().create();
				d.material = material->createInstance();
				if (k == std::size_t(Lighting::Baked)) {
					const filament::TextureSampler linear(filament::TextureSampler::MinFilter::LINEAR, filament::TextureSampler::MagFilter::LINEAR);
					d.material->setParameter("lightmapSky", lightmaps[0], linear);
					d.material->setParameter("lightmapSun", lightmaps[1], linear);
				}
				const vec3 centre = (boxes[b].lo + boxes[b].hi) * 0.5f, half = (boxes[b].hi - boxes[b].lo) * 0.5f;
				filament::RenderableManager::Builder(1)
					.boundingBox({to_filament(centre), to_filament(half)})
					.geometry(0, filament::RenderableManager::PrimitiveType::TRIANGLES, box_vertices, box_indices, b * 36, 36)
					.material(0, d.material)
					.castShadows(true)
					.receiveShadows(true)
					.build(*engine, d.entity);
				variants[k].scene->addEntity(d.entity);
				variants[k].boxes.push_back(d);
			}
		}
	}

	void match_balls(Variant &v, std::size_t count, filament::Material *material)
	{
		if (v.balls.size() == count) {
			return;
		}
		destroy(v.balls);
		for (std::size_t i = 0; i < count; ++i) {
			Drawn d;
			d.entity = utils::EntityManager::get().create();
			d.material = material->createInstance();
			filament::RenderableManager::Builder(1)
				.boundingBox({{0, 0, 0}, {0.5f, 0.5f, 0.5f}})
				.geometry(0, filament::RenderableManager::PrimitiveType::TRIANGLES, ball_vertices, ball_indices, 0, ball_index_count)
				.material(0, d.material)
				.castShadows(true)
				.receiveShadows(true)
				.build(*engine, d.entity);
			v.scene->addEntity(d.entity);
			v.balls.push_back(d);
		}
	}

	filament::RenderTarget *target_for(const rimgui::rt::RenderTarget &output)
	{
		Target *t = &targets[0];
		for (Target &have : targets) {
			if (have.target && have.version == output.version()) {
				have.used = ++uses;
				return have.target;
			}
			if (have.used < t->used) {
				t = &have;
			}
		}
		release(*t);
		t->version = output.version();
		const auto width = std::uint32_t(output.width()), height = std::uint32_t(output.height());
		t->used = ++uses;
		using Usage = filament::Texture::Usage;
		t->color = filament::Texture::Builder()
					   .width(width)
					   .height(height)
					   .levels(1)
					   .format(filament::Texture::InternalFormat::RGBA16F)
					   .usage(Usage::COLOR_ATTACHMENT | Usage::SAMPLEABLE)
					   .import(std::intptr_t(output.color(0)))
					   .build(*engine);
		t->depth = filament::Texture::Builder()
					   .width(width)
					   .height(height)
					   .levels(1)
					   .format(filament::Texture::InternalFormat::DEPTH32F)
					   .usage(Usage::DEPTH_ATTACHMENT)
					   .build(*engine);
		t->target = filament::RenderTarget::Builder()
						.texture(filament::RenderTarget::AttachmentPoint::COLOR, t->color)
						.texture(filament::RenderTarget::AttachmentPoint::DEPTH, t->depth)
						.build(*engine);
		return t->target;
	}

	// The open sky's light as Filament's one ambient light.
	void set_ambient(const SceneView &scene, vec3 strength)
	{
		const auto same = [](vec3 a, vec3 b) { return length(a - b) == 0; };
		const bake::Sky &sky = scene.room.sky;
		if (ambient && same(strength, ambient_strength) && same(sky.zenith, ambient_sky.zenith) && same(sky.horizon, ambient_sky.horizon) &&
			same(sky.ground, ambient_sky.ground)) {
			return;
		}
		Variant &v = variants[std::size_t(Lighting::OneLight)];
		v.scene->setIndirectLight(nullptr);
		destroy(ambient);
		const bake::Harmonics open = bake::open_sky(sky);
		fm::float3 sh[9];
		for (std::size_t i = 0; i < 9; ++i) {
			sh[i] = to_filament(open[i] * strength);
		}
		ambient = filament::IndirectLight::Builder().irradiance(3, sh).intensity(1).build(*engine);
		v.scene->setIndirectLight(ambient);
		ambient_sky = sky;
		ambient_strength = strength;
	}

	~Impl()
	{
		if (!engine) {
			return;
		}
		clear_boxes();
		for (Target &t : targets) {
			release(t);
		}
		for (Variant &v : variants) {
			destroy(v.balls);
			destroy(v.view);
			destroy(v.scene);
		}
		destroy(ambient);
		destroy(ball_vertices);
		destroy(ball_indices);
		if (sun) {
			engine->destroy(sun);
			utils::EntityManager::get().destroy(sun);
		}
		if (camera) {
			engine->destroyCameraComponent(camera_entity);
			utils::EntityManager::get().destroy(camera_entity);
		}
		destroy(baked_material);
		destroy(probe_material);
		destroy(ambient_material);
		destroy(grid_material);
		destroy(renderer);
		filament::Engine::destroy(&engine);
	}
};

FilamentRoom::FilamentRoom(const std::filesystem::path &materials) : impl_(std::make_unique<Impl>())
{
	impl_->start(materials);
}

FilamentRoom::~FilamentRoom() = default;

void FilamentRoom::draw(rimgui::rt::Frame &frame, const SceneView &scene, const bake::Baked &baked, Lighting lighting, const DrawOptions &options)
{
	Impl &p = *impl_;
	Impl::Variant &v = p.variants[std::size_t(lighting)];
	const bool use_bake = lighting == Lighting::Baked, use_grid = lighting == Lighting::Grid;
	p.build_boxes(scene, baked);
	if (use_grid) {
		p.build_grid(scene, baked);
		if (v.boxes.empty()) {
			p.add_boxes(std::size_t(lighting), scene.room.boxes, p.grid_material);
			for (const auto &box : v.boxes) {
				p.set_grid(*box.material);
			}
		}
	}
	p.match_balls(v, scene.balls.size(), lighting == Lighting::OneLight ? p.ambient_material : p.probe_material);
	// What the baked light does not know of: the balls, as the materials' occlusion.glsl takes them.
	fm::float4 occluders[8]{};
	const int occluder_count = options.ball_shadows ? int(std::min(scene.balls.size(), std::size_t(8))) : 0;
	for (int i = 0; i < occluder_count; ++i) {
		const Ball &ball = scene.balls[std::size_t(i)];
		occluders[i] = {ball.centre.x, ball.centre.y, ball.centre.z, ball.radius};
	}
	const auto set_occluders = [&](filament::MaterialInstance &m) {
		if (lighting != Lighting::OneLight) {
			m.setParameter("occluders", occluders, 8);
			m.setParameter("occluderCount", occluder_count);
		}
	};
	for (std::size_t i = 0; i < v.boxes.size(); ++i) {
		filament::MaterialInstance &m = *v.boxes[i].material;
		m.setParameter("baseColor", to_filament(scene.room.boxes[i].albedo));
		set_occluders(m);
		if (use_bake) {
			m.setParameter("sunColor", to_filament(scene.sun));
			m.setParameter("skyStrength", scene.sky_strength);
		}
	}
	auto &transforms = p.engine->getTransformManager();
	for (std::size_t i = 0; i < v.balls.size(); ++i) {
		const Ball &ball = scene.balls[i];
		transforms.setTransform(transforms.getInstance(v.balls[i].entity),
			fm::mat4f::translation(to_filament(ball.centre)) * fm::mat4f::scaling(ball.radius * 2));
		filament::MaterialInstance &m = *v.balls[i].material;
		m.setParameter("baseColor", to_filament(ball.albedo));
		set_occluders(m);
		if (use_bake || use_grid) {
			const bake::Probe light = baked.probes.sample(scene.room, ball.centre);
			fm::float3 sh[9];
			for (std::size_t k = 0; k < 9; ++k) {
				sh[k] = to_filament(light.sky[k] * scene.sky_strength + light.sun[k] * scene.sun);
			}
			m.setParameter("harmonics", sh, 9);
		}
	}

	if (lighting == Lighting::OneLight) {
		p.set_ambient(scene, options.ambient_level * scene.sky_strength);
	}

	auto &lights = p.engine->getLightManager();
	const auto light = lights.getInstance(p.sun);
	lights.setDirection(light, to_filament(-scene.room.sun_direction));
	lights.setColor(light, filament::LinearColor{scene.sun.x, scene.sun.y, scene.sun.z});
	lights.setIntensity(light, 1.0f);
	filament::LightManager::ShadowOptions shadows;
	shadows.mapSize = std::uint32_t(options.shadow_map);
	shadows.shadowCascades = std::uint8_t(options.cascades);
	shadows.shadowFar = 40;
	lights.setShadowOptions(light, shadows);
	if (v.has_sun != options.sun) {
		options.sun ? v.scene->addEntity(p.sun) : v.scene->remove(p.sun);
		v.has_sun = options.sun;
	}

	p.camera->setCustomProjection(to_filament(frame.projection), double(frame.camera->near_plane), double(frame.camera->far_plane));
	p.camera->setModelMatrix(inverse(to_filament(frame.view)));
	v.view->setViewport({0, 0, std::uint32_t(frame.width), std::uint32_t(frame.height)});
	v.view->setMultiSampleAntiAliasingOptions({.enabled = options.msaa > 1, .sampleCount = std::uint8_t(options.msaa)});
	v.view->setRenderTarget(p.target_for(*frame.output));

	const float nothing[4]{0, 0, 0, 0};
	frame.output->clear(nothing);
	glFinish(); // The lab's work on the shared texture first, then Filament's, then the lab's again.
	p.limit_memory({frame.width, frame.height, options.msaa, options.shadow_map, options.cascades});
	p.renderer->renderStandaloneView(v.view);
	p.renderer->skipFrame(); // The end of a frame, for Filament to take back what was destroyed: entities among it.
	p.engine->flushAndWait();
	frame.output->bind();
}

void FilamentRoom::expose(rimgui::rt::Frame &frame) const
{
	if (impl_->built) {
		frame.expose("Lightmap, sky", impl_->lightmap_ids[0], impl_->lightmap_width, impl_->lightmap_height);
		frame.expose("Lightmap, sun bounced", impl_->lightmap_ids[1], impl_->lightmap_width, impl_->lightmap_height);
	}
}

} // namespace aif
