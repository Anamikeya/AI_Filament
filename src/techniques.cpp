#include "techniques.h"

#include "bake/bake.h"
#include "filament_room.h"
#include "room.h"

#include <imgui.h>
#include <rimgui/widgets.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace aif {

using namespace rimgui::rt;

namespace {

std::filesystem::path program_folder()
{
#ifdef _WIN32
	wchar_t path[MAX_PATH] = L"";
	const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
	return n ? std::filesystem::path(std::wstring(path, n)).parent_path() : std::filesystem::current_path();
#else
	return std::filesystem::current_path();
#endif
}

// Bakes on other threads. The first bake is waited for, so the first picture is already right.
class Baker {
public:
	bake::Options options;
	bool automatic = true;

	~Baker() { stop(); }

	const bake::Baked &latest(const bake::Room &room)
	{
		options.probe_spacing = std::max(options.probe_spacing, 0.25f);
		const std::size_t wanted = bake::fingerprint(room, options);
		if (!baked_) {
			baked_ = bake::bake(room, options);
			boxes_ = room.boxes.size();
		}
		if (worker_.joinable() && done_) {
			worker_.join();
			if (!error_.empty()) {
				error_shown_ = error_;
				failed_ = working_on_; // Not again by itself; "Bake now" still tries.
			} else if (result_.finished && baked_->fingerprint != wanted) {
				baked_ = std::move(result_);
				boxes_ = working_boxes_;
			}
		}
		// Boxes added or taken away: the old lightmap does not fit, so this one is waited for too.
		if (boxes_ != room.boxes.size()) {
			stop();
			baked_ = bake::bake(room, options);
			boxes_ = room.boxes.size();
		}
		stale_ = baked_->fingerprint != wanted;
		if (!stale_) {
			stop(); // Changed and changed back: what is being baked is no longer wanted.
		}
		// Once whatever is being changed has held still for a few frames.
		still_ = wanted == last_wanted_ ? still_ + 1 : 0;
		last_wanted_ = wanted;
		if (stale_ && (asked_ || (automatic && still_ > 15 && failed_ != wanted)) && !(worker_.joinable() && working_on_ == wanted)) {
			stop();
			working_on_ = wanted;
			working_boxes_ = room.boxes.size();
			cancel_ = false;
			done_ = false;
			progress_ = 0;
			error_.clear();
			worker_ = std::thread([this, room, chosen = options] {
				try {
					result_ = bake::bake(room, chosen, &cancel_, &progress_);
				} catch (const std::exception &e) {
					error_ = e.what(); // Read once done_ is set and the thread joined.
				}
				done_ = true;
			});
		}
		asked_ = false;
		bake::set_sun(*baked_, room.sun_direction); // Baked for a day: the layers for where the sun is now.
		return *baked_;
	}

	void settings()
	{
		ImGui::SliderFloat("Texels a metre", &options.texels_per_metre, 2, 32, "%.0f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderInt("Paths a texel", &options.samples, 16, 4096, "%d", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
		ImGui::Checkbox("Smooth out noise", &options.smooth);
		ImGui::SliderInt("Bounces", &options.bounces, 0, 16, "%d", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderFloat("Probe spacing", &options.probe_spacing, 0.25f, 3, "%.2f m", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderInt("Sun heights baked", &options.sun_steps, 1, bake::max_sun_steps, "%d", ImGuiSliderFlags_AlwaysClamp);
		ImGui::SetItemTooltip("1: baked for where the sun is; moving it needs a new bake. More: baked for that many heights of the sun from one horizon over the zenith to the other, and its elevation can then change freely.");
		ImGui::Checkbox("Bake when something changes", &automatic);
		if (rimgui::button("Bake now", rimgui::Tone::Accent, stale_ && !worker_.joinable(), "Bake the room as it is now")) {
			asked_ = true;
		}
		if (worker_.joinable()) {
			ImGui::ProgressBar(progress_);
		} else if (stale_ && failed_ == last_wanted_ && !error_shown_.empty()) {
			rimgui::text_warning(("The bake failed: " + error_shown_).c_str());
		} else if (stale_) {
			rimgui::text_warning("The baked light is of the room as it was.");
		}
		if (baked_) {
			const bake::Lightmap &m = baked_->lightmap;
			ImGui::TextWrapped("Lightmap %d x %d, %d layers; %d probes; %.1f million rays in %.2f s", m.width, m.height, 2 + int(m.sun_steps.size()), int(baked_->probes.probes.size()),
				double(baked_->rays) / 1e6, baked_->seconds);
		}
	}

private:
	void stop()
	{
		if (worker_.joinable()) {
			cancel_ = true;
			worker_.join();
		}
	}

	std::optional<bake::Baked> baked_;
	bake::Baked result_;
	std::string error_, error_shown_; // The worker's, and its last failure's.
	std::size_t failed_ = 0;
	std::thread worker_;
	std::atomic<bool> cancel_ = false, done_ = false;
	std::atomic<float> progress_ = 0.0f;
	std::size_t working_on_ = 0, last_wanted_ = 0, boxes_ = 0, working_boxes_ = 0;
	int still_ = 0;
	bool stale_ = false, asked_ = false;
};

// Shared by the techniques: one Filament engine, one bake, one set of choices, so a comparison is of the lighting alone.
struct Shared {
	Baker baker;
	DrawOptions options;
	std::unique_ptr<FilamentRoom> filament;
	std::vector<std::function<void()>> command_line;

	void serialize(Settings &s)
	{
		s.value("sun", options.sun);
		s.value("shadow_map", options.shadow_map);
		s.value("cascades", options.cascades);
		s.value("msaa", options.msaa);
		s.value("ambient_level", options.ambient_level);
		s.value("ball_shadows", options.ball_shadows);
		s.value("grid_fit", baker.options.grid_fit);
		s.value("sun_steps", baker.options.sun_steps);
		s.value("grid_off_surface", baker.options.grid_off_surface);
		s.value("grid_hold", baker.options.grid_hold);
		s.value("smooth", baker.options.smooth);
		s.value("texels_per_metre", baker.options.texels_per_metre);
		s.value("samples", baker.options.samples);
		s.value("bounces", baker.options.bounces);
		s.value("probe_spacing", baker.options.probe_spacing);
		s.value("automatic", baker.automatic);
		if (s.loading()) { // The command line goes over what was saved.
			for (const auto &set : command_line) {
				set();
			}
		}
		for (float *level : {&options.ambient_level.x, &options.ambient_level.y, &options.ambient_level.z}) {
			*level = std::clamp(*level, 0.0f, 10.0f);
		}
		options.shadow_map = std::clamp(options.shadow_map, 256, 2048);
		options.cascades = std::clamp(options.cascades, 1, 4);
		baker.options.grid_off_surface = std::clamp(baker.options.grid_off_surface, 0.0f, 0.5f);
		baker.options.grid_hold = std::clamp(baker.options.grid_hold, 0.0f, 1.0f);
		options.msaa = options.msaa >= 4 ? 4 : options.msaa >= 2 ? 2 : 1;
		baker.options.texels_per_metre = std::clamp(baker.options.texels_per_metre, 1.0f, 64.0f);
		baker.options.samples = std::clamp(baker.options.samples, 1, 65536);
		baker.options.bounces = std::clamp(baker.options.bounces, 0, 32);
		baker.options.probe_spacing = std::clamp(baker.options.probe_spacing, 0.25f, 10.0f);
	}
};

class FilamentTechnique : public Technique {
public:
	FilamentTechnique(std::shared_ptr<Shared> shared, Lighting lighting) : shared_(std::move(shared)), lighting_(lighting) {}
	std::string name() const override
	{
		return lighting_ == Lighting::Baked ? "Filament, baked light" : lighting_ == Lighting::Grid ? "Filament, light grid" : "Filament, one ambient light";
	}
	std::string description() const override
	{
		return lighting_ == Lighting::Baked
				   ? "The sun and its shadows in real time; the sky and every bounce from a lightmap (what stands still) and probes (what moves)."
				   : lighting_ == Lighting::Grid
				   ? "The sun and its shadows in real time; the sky and every bounce from a grid of probes that every pixel reads at its own place: no "
					 "lightmap, so models need no second texture coordinates. What moves takes its light from the probes, as with the lightmap."
				   : "The sun and its shadows in real time, and one ambient light for the whole scene: how the engine lights a level today.";
	}
	void settings() override
	{
		DrawOptions &o = shared_->options;
		ImGui::Checkbox("The sun's direct light", &o.sun);
		ImGui::SetItemTooltip("Off, only the light that has bounced or come from the sky is left. Shared with the other techniques.");
		if (lighting_ != Lighting::OneLight) {
			ImGui::Checkbox("Balls dim the baked light near them", &o.ball_shadows);
			ImGui::SetItemTooltip("The bake is made without what moves. Each ball takes away the part of the light it covers, as if light came evenly from all sides.");
		}
		ImGui::SliderInt("Shadow map", &o.shadow_map, 256, 2048, "%d px", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
		ImGui::SliderInt("Cascades", &o.cascades, 1, 4, "%d", ImGuiSliderFlags_AlwaysClamp);
		int msaa = o.msaa == 4 ? 2 : o.msaa == 2 ? 1 : 0;
		if (ImGui::Combo("MSAA", &msaa, "Off\0""2x\0""4x\0")) {
			o.msaa = 1 << msaa;
		}
		if (lighting_ == Lighting::OneLight) {
			ImGui::SliderFloat3("Ambient level", &o.ambient_level.x, 0, 2, "%.2f");
			ImGui::SetItemTooltip("Red, green, blue; 1 is the open sky's own light. Indoors a level's author would turn it down by eye.");
		} else {
			if (lighting_ == Lighting::Grid) {
				ImGui::SeparatorText("Grid");
				ImGui::Checkbox("Fit to the light on surfaces", &shared_->baker.options.grid_fit);
				ImGui::SetItemTooltip("Off, the texture holds what the probes see, and light leaks through walls.");
				ImGui::SliderFloat("Probes hold their own", &shared_->baker.options.grid_hold, 0, 1, "%.5f", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic);
				ImGui::SliderFloat("Lookup off the surface", &shared_->baker.options.grid_off_surface, 0, 0.5f, "%.2f cells", ImGuiSliderFlags_AlwaysClamp);
			}
			ImGui::SeparatorText("Baking");
			shared_->baker.settings();
		}
	}
	void serialize(Settings &s) override
	{
		if (lighting_ == Lighting::Baked) {
			shared_->serialize(s);
		}
	}
	void render(Frame &frame) override
	{
		const SceneView scene = view_of(*frame.scene);
		const bake::Baked &baked = shared_->baker.latest(scene.room);
		if (!shared_->filament) {
			shared_->filament = std::make_unique<FilamentRoom>(program_folder() / "materials");
		}
		{
			auto timed = frame.scope("Filament (CPU, with the wait for its GPU work)");
			shared_->filament->draw(frame, scene, baked, lighting_, shared_->options);
		}
		if (lighting_ == Lighting::Baked) {
			shared_->filament->expose(frame);
		}
		auto timed = frame.scope("Sky");
		Program &sky = frame.shaders->graphics("sky_under", "rimgui_fullscreen.vert", "sky_under.frag");
		if (sky.ready()) {
			glDisable(GL_DEPTH_TEST);
			glDisable(GL_CULL_FACE);
			glEnable(GL_BLEND);
			glBlendFunc(GL_ONE_MINUS_DST_ALPHA, GL_ONE);
			sky.use();
			frame.set_camera(sky);
			sky.set("u_sky", scene.room.sky.zenith);
			sky.set("u_horizon", scene.room.sky.horizon);
			sky.set("u_ground", scene.room.sky.ground);
			sky.set("u_sky_strength", scene.sky_strength);
			draw_fullscreen_triangle();
			glDisable(GL_BLEND);
		}
	}

private:
	std::shared_ptr<Shared> shared_;
	Lighting lighting_;
};

class Reference : public Technique {
public:
	explicit Reference(std::shared_ptr<Shared> shared) : shared_(std::move(shared)) {}
	~Reference() override
	{
		if (sum_) { // Else OpenGL may never have started.
			glDeleteTextures(1, &sum_);
		}
		if (buffers_[0]) {
			glDeleteBuffers(2, buffers_);
		}
	}
	std::string name() const override { return "Path-traced reference"; }
	std::string description() const override
	{
		return "Every pixel path traced on the GPU, averaged while nothing changes: the picture the others are compared with. "
			   "Its code is separate from the baker's.";
	}
	void settings() override
	{
		ImGui::Checkbox("The sun's direct light", &shared_->options.sun);
		ImGui::SliderInt("Paths a frame", &paths_, 1, 32);
		ImGui::TextDisabled("%d paths a pixel", samples_);
	}
	void serialize(Settings &s) override
	{
		s.value("paths", paths_);
		paths_ = std::clamp(paths_, 1, 32);
	}
	void render(Frame &frame) override
	{
		const SceneView scene = view_of(*frame.scene);
		Program &trace = frame.shaders->compute("reference", "reference.comp");
		Program &show = frame.shaders->graphics("reference_show", "rimgui_fullscreen.vert", "reference_show.frag");
		if (!has_gl43() || !trace.ready() || !show.ready()) {
			return;
		}
		if (width_ != frame.width || height_ != frame.height) {
			glDeleteTextures(1, &sum_);
			sum_ = make_texture(Format::RGBA32F, frame.width, frame.height, GL_NEAREST);
			width_ = frame.width;
			height_ = frame.height;
			samples_ = 0;
		}
		upload(scene);
		const int choices[]{shared_->options.sun, shared_->baker.options.bounces, trace.version()};
		if (frame.accumulation == 0 || !std::equal(std::begin(choices), std::end(choices), choices_)) {
			samples_ = 0;
			std::copy(std::begin(choices), std::end(choices), choices_);
		}
		// The lab says when something changed only on the frame it did, and this may not have been drawn then.
		std::vector<vec4> seen = boxes_;
		seen.insert(seen.end(), balls_.begin(), balls_.end());
		const auto add = [&seen](vec3 v, float w) { seen.push_back({v.x, v.y, v.z, w}); };
		add(scene.room.sun_direction, scene.sky_strength);
		add(scene.sun, 0);
		add(scene.room.sky.zenith, 0);
		add(scene.room.sky.horizon, 0);
		add(scene.room.sky.ground, 0);
		for (int c = 0; c < 4; ++c) {
			seen.push_back({frame.view_projection.at(0, c), frame.view_projection.at(1, c), frame.view_projection.at(2, c), frame.view_projection.at(3, c)});
		}
		if (!std::equal(seen.begin(), seen.end(), seen_.begin(), seen_.end(), [](vec4 a, vec4 b) { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; })) {
			samples_ = 0;
			seen_ = std::move(seen);
		}
		{
			auto timed = frame.scope("Path tracing");
			trace.use();
			frame.set_camera(trace);
			trace.set("u_box_count", int(scene.room.boxes.size()));
			trace.set("u_ball_count", int(scene.balls.size()));
			trace.set("u_sun_direction", scene.room.sun_direction);
			trace.set("u_sun_color", scene.sun);
			trace.set("u_sky", scene.room.sky.zenith);
			trace.set("u_horizon", scene.room.sky.horizon);
			trace.set("u_ground", scene.room.sky.ground);
			trace.set("u_sky_strength", scene.sky_strength);
			trace.set("u_bounces", choices_[1]);
			trace.set("u_bounced_only", shared_->options.sun ? 0 : 1);
			trace.set("u_sample", samples_);
			trace.set("u_paths", paths_);
			glBindImageTexture(0, sum_, 0, GL_FALSE, 0, GL_READ_WRITE, GL_RGBA32F);
			glDispatchCompute(GLuint((frame.width + 7) / 8), GLuint((frame.height + 7) / 8), 1);
			glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
			samples_ += paths_;
		}
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		show.use();
		show.texture("u_sum", 0, sum_);
		draw_fullscreen_triangle();
	}

private:
	void upload(const SceneView &scene)
	{
		std::vector<vec4> &boxes = boxes_, &balls = balls_;
		boxes.clear();
		balls.clear();
		const auto four = [](vec3 v, float w) { return vec4{v.x, v.y, v.z, w}; };
		for (const auto &b : scene.room.boxes) {
			boxes.insert(boxes.end(), {four(b.lo, 0), four(b.hi, 0), four(b.albedo, 0)});
		}
		for (const Ball &b : scene.balls) {
			balls.insert(balls.end(), {four(b.centre, b.radius), four(b.albedo, 0)});
		}
		if (!buffers_[0]) {
			glGenBuffers(2, buffers_);
		}
		for (int i = 0; i < 2; ++i) {
			std::vector<vec4> &data = i == 0 ? boxes : balls;
			data.push_back({}); // Never empty.
			glBindBuffer(GL_SHADER_STORAGE_BUFFER, buffers_[i]);
			glBufferData(GL_SHADER_STORAGE_BUFFER, GLsizeiptr(data.size() * sizeof(vec4)), data.data(), GL_STREAM_DRAW);
			glBindBufferBase(GL_SHADER_STORAGE_BUFFER, GLuint(i), buffers_[i]);
		}
		glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
	}

	std::shared_ptr<Shared> shared_;
	std::vector<vec4> boxes_, balls_, seen_;
	GLuint sum_ = 0, buffers_[2]{};
	int width_ = 0, height_ = 0, samples_ = 0, paths_ = 2;
	int choices_[3]{-1, -1, -1};
};

} // namespace

void add_techniques(Lab &lab, int argc, char **argv)
{
	auto shared = std::make_shared<Shared>();
	DrawOptions &options = shared->options;
	bake::Options &bake = shared->baker.options;
	const auto set = [&](std::function<void()> change) {
		change();
		shared->command_line.push_back(std::move(change));
	};
	// Shared owns the changes and outlives them; its members do not move.
	for (int i = 1; i < argc; ++i) {
		const std::string arg = argv[i];
		const bool more = i + 1 < argc;
		if (arg == "--bounced-only") {
			set([&options] { options.sun = false; });
		} else if (arg == "--no-smooth") {
			set([&bake] { bake.smooth = false; });
		} else if (arg == "--ambient-level" && more) {
			vec3 level;
			const int n = std::sscanf(argv[++i], "%f,%f,%f", &level.x, &level.y, &level.z);
			if (n == 1 || n == 3) {
				for (float *c : {&level.x, &level.y, &level.z}) {
					*c = std::clamp(*c, 0.0f, 10.0f);
				}
				set([&options, level = n == 1 ? vec3{level.x, level.x, level.x} : level] { options.ambient_level = level; });
			}
		} else if (arg == "--samples" && more) {
			set([&bake, n = std::clamp(std::atoi(argv[++i]), 1, 65536)] { bake.samples = n; });
		} else if (arg == "--off-surface" && more) {
			set([&bake, x = std::clamp(float(std::atof(argv[++i])), 0.0f, 0.5f)] { bake.grid_off_surface = x; });
		} else if (arg == "--grid-hold" && more) {
			set([&bake, x = std::clamp(float(std::atof(argv[++i])), 0.0f, 1.0f)] { bake.grid_hold = x; });
		} else if (arg == "--no-ball-shadows") {
			set([&options] { options.ball_shadows = false; });
		} else if (arg == "--sun-steps" && more) {
			set([&bake, n = std::clamp(std::atoi(argv[++i]), 1, bake::max_sun_steps)] { bake.sun_steps = n; });
		} else if (arg == "--no-fit") {
			set([&bake] { bake.grid_fit = false; });
		} else if (arg == "--probe-shift" && more) {
			vec3 shift;
			if (std::sscanf(argv[++i], "%f,%f,%f", &shift.x, &shift.y, &shift.z) == 3) {
				for (float *c : {&shift.x, &shift.y, &shift.z}) {
					*c = std::clamp(*c, 0.0f, 0.99f);
				}
				set([&bake, shift] { bake.probe_shift = shift; });
			}
		} else if (arg == "--probe-spacing" && more) {
			set([&bake, x = std::clamp(float(std::atof(argv[++i])), 0.25f, 10.0f)] { bake.probe_spacing = x; });
		}
	}
	lab.add(std::make_unique<FilamentTechnique>(shared, Lighting::Baked));
	lab.add(std::make_unique<FilamentTechnique>(shared, Lighting::OneLight));
	lab.add(std::make_unique<FilamentTechnique>(shared, Lighting::Grid));
	lab.add(std::make_unique<Reference>(shared));
}

} // namespace aif
