// The phone's app: measures (src/phone_run.h), then shows the room on the screen in each kind of lighting for a while and
// counts frames. After that it stays open: a tap changes the lighting.
//
// What it finds goes to logcat under the tag AI_Filament and to files in the app's own storage; the file "done" is written
// last. Extras: adb shell am start -n com.aifilament.phone/android.app.NativeActivity -e rounds 2 (to try it out quickly)
// -e scene district (the district, src/district_run.h, in the room's place), or home (src/home_run.h: a tap switches its lamps)
// -e heat 20 (nothing is measured first: the district's street stays on the screen for 20 minutes, to see what warmth does)
// -e percent 100 (with heat: drawn at this part of the screen's size, 60 if not said)
#include "district_run.h"
#include "home_run.h"
#include "phone_run.h"

#include <filament/Engine.h>
#include <filament/SwapChain.h>

#include <android/asset_manager.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <jni.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

double seconds_since(Clock::time_point t)
{
	return std::chrono::duration<double>(Clock::now() - t).count();
}

std::vector<char> asset(android_app *app, const std::string &name)
{
	AAsset *a = AAssetManager_open(app->activity->assetManager, name.c_str(), AASSET_MODE_BUFFER);
	if (!a) {
		throw std::runtime_error("the APK has no " + name);
	}
	std::vector<char> bytes(std::size_t(AAsset_getLength64(a)));
	const int got = AAsset_read(a, bytes.data(), bytes.size());
	AAsset_close(a);
	if (got < 0 || std::size_t(got) != bytes.size()) {
		throw std::runtime_error("cannot read " + name);
	}
	return bytes;
}

// A text extra of the intent that started the app, or empty.
std::string extra(android_app *app, const char *key)
{
	JNIEnv *env = nullptr;
	if (app->activity->vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
		return {};
	}
	std::string value;
	jclass activity = env->GetObjectClass(app->activity->clazz);
	jobject intent = env->CallObjectMethod(app->activity->clazz, env->GetMethodID(activity, "getIntent", "()Landroid/content/Intent;"));
	if (intent && !env->ExceptionCheck()) {
		const jmethodID get = env->GetMethodID(env->GetObjectClass(intent), "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;");
		auto text = static_cast<jstring>(env->CallObjectMethod(intent, get, env->NewStringUTF(key)));
		if (text && !env->ExceptionCheck()) {
			const char *chars = env->GetStringUTFChars(text, nullptr);
			value = chars ? chars : "";
			env->ReleaseStringUTFChars(text, chars);
		}
	}
	env->ExceptionClear();
	app->activity->vm->DetachCurrentThread(); // Lets go of the local references too.
	return value;
}

class App {
public:
	explicit App(android_app *app) : app_(app)
	{
		const std::string rounds = extra(app, "rounds");
		if (!rounds.empty()) {
			options_.rounds = std::clamp(std::atoi(rounds.c_str()), 1, 1000);
		}
		const std::string scene = extra(app, "scene");
		in_district_ = scene == "district";
		in_home_ = scene == "home";
		const std::string heat = extra(app, "heat"), percent = extra(app, "percent");
		if (!heat.empty()) {
			heat_minutes_ = std::clamp(std::atoi(heat.c_str()), 1, 120);
			in_district_ = true;
			in_home_ = false;
		}
		if (!percent.empty()) {
			scale_ = float(std::clamp(std::atoi(percent.c_str()), 10, 100)) / 100;
		}
		std::remove(path("heat.csv").c_str());
		std::remove(path("done").c_str());
		std::remove(path("log.txt").c_str());
	}

	~App()
	{
		window_gone();
		if (!finished_) {
			mark_done("interrupted");
		}
		run_.reset();
		view_.reset();
		district_.reset();
		home_.reset();
		if (engine_) {
			filament::Engine::destroy(&engine_);
		}
	}

	void log(const std::string &line)
	{
		__android_log_write(ANDROID_LOG_INFO, "AI_Filament", line.c_str());
		if (std::FILE *f = std::fopen(path("log.txt").c_str(), "ab")) {
			std::fprintf(f, "%s\n", line.c_str());
			std::fclose(f);
		}
	}

	void window_here()
	{
		if (screen_) {
			return;
		}
		if (!engine_) {
			start();
		}
		screen_ = engine_->createSwapChain(app_->window);
	}

	// Android takes the window back as soon as this returns.
	void window_gone()
	{
		if (!screen_) {
			return;
		}
		engine_->destroy(screen_);
		engine_->flushAndWait();
		screen_ = nullptr;
		if (!finished_) {
			log("INTERRUPTED: the app left the screen, so these numbers are not to be used");
			interrupted_ = true;
		}
	}

	// The last thing written, and the script's sign to look: "complete", "interrupted" or "failed".
	void mark_done(const char *how)
	{
		finished_ = true;
		if (std::FILE *f = std::fopen(path("done").c_str(), "wb")) {
			std::fputs(how, f);
			std::fclose(f);
		}
	}

	bool drawing() const { return screen_ != nullptr; }

	void tap()
	{
		if (finished_) {
			if (in_home_) {
				if (home_) { // None after a start that failed.
					home_->switch_lamp(aif::HomeLamp(next_lamp_++ % aif::home_lamps));
				}
				return;
			}
			if (in_district_) {
				look_ = (look_ + 1) % aif::DistrictRun::shown_ways;
				return;
			}
			look_ = look_ == int(aif::Look::EngineLight) ? int(aif::Look::BakedTwoLayers) : int(aif::Look::EngineLight);
		}
	}

	// Some work and a frame.
	void turn()
	{
		if (heat_minutes_ && !warming_) { // Only now is there a screen to draw to.
			show(heat_way);
			began_ = shown_since_;
			warming_ = true;
		}
		if (in_home_) {
			if (measuring_) {
				measuring_ = home_->step();
				shown_since_ = last_ = switched_ = Clock::now();
				return;
			}
			const int width = ANativeWindow_getWidth(app_->window), height = ANativeWindow_getHeight(app_->window);
			const bool drawn = width > 0 && height > 0 && home_->present(screen_, width, height);
			if (!finished_) {
				keep_switching(drawn);
			}
			return;
		}
		if (in_district_) {
			if (measuring_) {
				measuring_ = district_->step();
				if (!measuring_) {
					show(0);
				}
				return;
			}
			const bool drawn = present_district();
			if (!finished_ && heat_minutes_) {
				keep_warm(drawn);
			} else if (!finished_) {
				count(drawn);
			}
			return;
		}
		if (run_) {
			// A sign of life now and then; the next batch starts by waiting for it to be over.
			if (++steps_ % 8 == 0) {
				present(aif::Look::BakedTwoLayers);
			}
			if (!run_->step()) {
				run_.reset();
				shown_since_ = last_ = Clock::now();
			}
			return;
		}
		roll();
		const bool drawn = present(aif::Look(look_));
		if (!finished_) {
			count(drawn);
		}
	}

private:
	std::string path(const std::string &name) const { return std::string(app_->activity->internalDataPath) + "/" + name; }

	void save(const std::string &name, const void *data, std::size_t size)
	{
		std::FILE *f = std::fopen(path(name).c_str(), "wb");
		const bool good = f && std::fwrite(data, 1, size, f) == size;
		if ((f && std::fclose(f) != 0) || !good) {
			throw std::runtime_error("cannot write " + name);
		}
	}

	void start()
	{
		width_ = ANativeWindow_getWidth(app_->window);
		height_ = ANativeWindow_getHeight(app_->window);
		if (width_ < height_) {
			std::swap(width_, height_); // The window may still be turning.
		}
		options_.width = width_;
		options_.height = height_;
		if (in_district_) {
			start_district();
			return;
		}
		if (in_home_) {
			start_home();
			return;
		}
		const auto from = Clock::now();
		const auto bytes = asset(app_, "test.room");
		aif::CookedRoom room = aif::from_bytes(bytes.data(), bytes.size());
		log("ROOM " + std::to_string(bytes.size()) + " bytes, lightmap " + std::to_string(room.width) + " x " + std::to_string(room.height) + ", " +
			std::to_string(room.probes.probes.size()) + " probes");
		engine_ = filament::Engine::Builder().backend(filament::Engine::Backend::OPENGL).build();
		if (!engine_) {
			throw std::runtime_error("Filament could not start");
		}
		view_ = std::make_unique<aif::RoomView>(*engine_, std::move(room), [this](const char *name) { return asset(app_, std::string("materials/") + name); });
		log("START " + std::to_string(width_) + " x " + std::to_string(height_) + ", " + std::to_string(options_.rounds) + " rounds, ready in " +
			std::to_string(int(seconds_since(from) * 1000)) + " ms; lightmap textures " + std::to_string(view_->texture_bytes(aif::Look::BakedTwoLayers)) +
			" bytes in two layers, " + std::to_string(view_->texture_bytes(aif::Look::BakedOneLayer)) + " in one");
		run_ = std::make_unique<aif::PhoneRun>(
			*view_, options_, [this](const std::string &line) { log(line); },
			[this](const std::string &name, const void *data, std::size_t size) { save(name, data, size); });
	}

	void start_district()
	{
		const auto from = Clock::now();
		const auto bytes = asset(app_, "test.district");
		filament::Engine::Config config; // Room for some thousands of things.
		config.minCommandBufferSizeMB = 4;
		config.commandBufferSizeMB = 16;
		config.perRenderPassArenaSizeMB = 8;
		config.perFrameCommandsSizeMB = 4;
		config.driverHandleArenaSizeMB = 8;
		engine_ = filament::Engine::Builder().backend(filament::Engine::Backend::OPENGL).config(&config).build();
		if (!engine_) {
			throw std::runtime_error("Filament could not start");
		}
		district_ = std::make_unique<aif::DistrictRun>(
			*engine_, aif::district_from_bytes(bytes.data(), bytes.size()), [this](const char *name) { return asset(app_, std::string("materials/") + name); }, options_,
			[this](const std::string &line) { log(line); }, [this](const std::string &name, const void *data, std::size_t size) { save(name, data, size); });
		log("START " + std::to_string(width_) + " x " + std::to_string(height_) + ", " + std::to_string(options_.rounds) + " rounds, ready in " + std::to_string(int(seconds_since(from) * 1000)) + " ms");
		if (heat_minutes_) {
			char line[160];
			std::snprintf(line, sizeof line, "HEAT %d minutes of %s at %d%% size", heat_minutes_, aif::DistrictRun::name_of_shown(heat_way), int(std::lround(scale_ * 100)));
			log(line);
			return;
		}
		measuring_ = true;
	}

	void start_home()
	{
		const auto bytes = asset(app_, "test.home");
		engine_ = filament::Engine::Builder().backend(filament::Engine::Backend::OPENGL).build();
		if (!engine_) {
			throw std::runtime_error("Filament could not start");
		}
		home_ = std::make_unique<aif::HomeRun>(
			*engine_, aif::home_from_bytes(bytes.data(), bytes.size()), [this](const char *name) { return asset(app_, std::string("materials/") + name); }, options_,
			[this](const std::string &line) { log(line); }, [this](const std::string &name, const void *data, std::size_t size) { save(name, data, size); });
		log("START " + std::to_string(width_) + " x " + std::to_string(height_) + ", " + std::to_string(options_.rounds) + " rounds");
		measuring_ = true;
	}

	// The home on the screen, a lamp switched every half second: whether a switch makes a frame late.
	void keep_switching(bool drawn)
	{
		constexpr double each = 0.5, settle = 1, long_enough = 21;
		const auto now = Clock::now();
		const double shown = std::chrono::duration<double>(now - shown_since_).count();
		if (drawn) {
			if (shown > settle) {
				gaps_[after_switch_ > 0].push_back(std::chrono::duration<double, std::milli>(now - last_).count());
			}
			after_switch_ -= after_switch_ > 0;
			last_ = now;
		}
		if (shown > settle && std::chrono::duration<double>(now - switched_).count() >= each) {
			home_->switch_lamp(aif::HomeLamp(next_lamp_++ % aif::home_lamps));
			switched_ = now;
			after_switch_ = 3; // The light is made ready in one frame and reaches the card in one of the next.
		}
		if (shown < long_enough) {
			return;
		}
		for (const int after : {0, 1}) {
			std::vector<double> &gaps = gaps_[after];
			if (gaps.empty()) {
				throw std::runtime_error("no frames reached the screen");
			}
			std::sort(gaps.begin(), gaps.end());
			char line[256];
			std::snprintf(line, sizeof line, "SCREEN home, %s: %zu frames, middle %.2f ms, 95 in 100 under %.2f ms, the longest %.2f ms", after ? "the three after a lamp was switched" : "all other frames",
				gaps.size(), gaps[gaps.size() / 2], gaps[gaps.size() * 95 / 100], gaps.back());
			log(line);
		}
		log(interrupted_ ? "DONE, but interrupted" : "DONE");
		mark_done(interrupted_ ? "interrupted" : "complete");
	}

	// Starts the time of a kind of lighting on the screen.
	void show(int look)
	{
		look_ = look;
		if (in_district_) {
			district_->prepare(look);
			for (int i = 0; i < 3; ++i) { // A new view's shaders are made with its first frames.
				present_district();
				engine_->flushAndWait();
			}
		}
		shown_since_ = last_ = Clock::now();
	}

	bool present_district()
	{
		const int width = ANativeWindow_getWidth(app_->window), height = ANativeWindow_getHeight(app_->window);
		return width > 0 && height > 0 && district_->present(screen_, look_, width, height, scale_);
	}

	bool present(aif::Look look)
	{
		const int width = ANativeWindow_getWidth(app_->window), height = ANativeWindow_getHeight(app_->window);
		return width > 0 && height > 0 && view_->present(screen_, look, width, height, 0.6f);
	}

	// The ball in the light goes to and fro, in and out of the sun.
	void roll()
	{
		view_->move_ball(0, {0.7f + 1.5f * std::sin(float(seconds_since(began_))), 0.4f, 0.4f});
	}

	// The heat test: frames to the screen without a pause. Every half minute, a line of how they came, and how long the
	// scene takes when the display's rate does not hold it back (DistrictRun::time_shown).
	void keep_warm(bool drawn)
	{
		constexpr double each = 30;
		const auto now = Clock::now();
		std::vector<double> &gaps = gaps_[0];
		if (drawn) {
			if (counting_) {
				gaps.push_back(std::chrono::duration<double, std::milli>(now - last_).count());
			}
			counting_ = true;
			last_ = now;
		}
		if (std::chrono::duration<double>(now - shown_since_).count() < each) {
			return;
		}
		if (gaps.empty()) {
			throw std::runtime_error("no frames reached the screen");
		}
		double sum = 0;
		for (const double g : gaps) {
			sum += g;
		}
		std::sort(gaps.begin(), gaps.end());
		const auto at = [&](std::size_t in_1000) { return gaps[std::min(gaps.size() * in_1000 / 1000, gaps.size() - 1)]; };
		const double a_frame = district_->time_shown(look_, ANativeWindow_getWidth(app_->window), ANativeWindow_getHeight(app_->window), scale_);
		const double since = seconds_since(began_);
		char line[200];
		std::snprintf(line, sizeof line, "%.0f,%.2f,%.2f,%.2f,%.2f,%.2f,%.3f\n", since, 1000 * double(gaps.size()) / sum, at(500), at(950), at(990), gaps.back(), a_frame);
		heat_ += line;
		save("heat.csv", heat_.data(), heat_.size());
		gaps.clear();
		counting_ = false; // The gap that the timing made is not one of the frames'.
		shown_since_ = Clock::now();
		if (since >= heat_minutes_ * 60) {
			log(interrupted_ ? "DONE, but interrupted" : "DONE");
			mark_done(interrupted_ ? "interrupted" : "complete");
		}
	}

	// Every kind of lighting twice, forwards and then backwards, so that a phone that slows down does so for all alike.
	void count(bool drawn)
	{
		const int looks = in_district_ ? aif::DistrictRun::shown_ways : int(aif::Look::Nothing);
		constexpr double each = 5, settle = 1;
		const auto now = Clock::now();
		const double shown = std::chrono::duration<double>(now - shown_since_).count();
		if (drawn) {
			if (shown > settle) {
				gaps_[look_].push_back(std::chrono::duration<double, std::milli>(now - last_).count());
			}
			last_ = now;
		}
		if (shown < settle + each) {
			return;
		}
		if (++turn_ < 2 * looks) {
			show(turn_ < looks ? turn_ : 2 * looks - 1 - turn_);
			return;
		}
		for (int l = 0; l < looks; ++l) {
			std::vector<double> &gaps = gaps_[l];
			if (gaps.empty()) {
				throw std::runtime_error("no frames reached the screen");
			}
			double sum = 0;
			for (const double g : gaps) {
				sum += g;
			}
			std::sort(gaps.begin(), gaps.end());
			char line[256];
			std::snprintf(line, sizeof line,
				"SCREEN %s: %.1f frames a second at 60%% size with FXAA, never more than the display's own rate; frame times: middle %.2f ms, 95 in 100 under %.2f ms",
				in_district_ ? aif::DistrictRun::name_of_shown(l) : aif::name_of(aif::Look(l)), 1000 * double(gaps.size()) / sum, gaps[gaps.size() / 2], gaps[gaps.size() * 95 / 100]);
			log(line);
		}
		look_ = int(aif::Look::BakedTwoLayers); // Of the district: its small things lit from the table.
		log(interrupted_ ? "DONE, but interrupted" : "DONE");
		mark_done(interrupted_ ? "interrupted" : "complete");
	}

	android_app *app_;
	aif::RunOptions options_;
	filament::Engine *engine_ = nullptr;
	filament::SwapChain *screen_ = nullptr;
	std::unique_ptr<aif::RoomView> view_;
	std::unique_ptr<aif::PhoneRun> run_;
	std::unique_ptr<aif::DistrictRun> district_;
	std::unique_ptr<aif::HomeRun> home_;
	bool in_district_ = false, in_home_ = false, measuring_ = false;
	int next_lamp_ = 0, after_switch_ = 0;
	int width_ = 0, height_ = 0, look_ = 0, steps_ = 0;
	bool finished_ = false, interrupted_ = false;
	int turn_ = 0;
	static constexpr int heat_way = 2; // Small things lit from the table, the dearest of the ways a game would use.
	int heat_minutes_ = 0;
	float scale_ = 0.6f;
	bool counting_ = false, warming_ = false;
	std::string heat_ = "seconds,frames_a_second,gap_middle_ms,gap_95_ms,gap_99_ms,gap_worst_ms,ms_a_frame\n";
	std::vector<double> gaps_[aif::look_count]; // Between frames, milliseconds.
	Clock::time_point began_ = Clock::now(), shown_since_ = began_, last_ = began_, switched_ = began_;
};

void on_command(android_app *app, std::int32_t command)
{
	auto &self = *static_cast<App *>(app->userData);
	if (command == APP_CMD_INIT_WINDOW && app->window) {
		self.window_here();
	} else if (command == APP_CMD_TERM_WINDOW) {
		self.window_gone();
	}
}

std::int32_t on_input(android_app *app, AInputEvent *event)
{
	if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION) {
		return 0; // Back closes the app, as Android does by itself.
	}
	if ((AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK) == AMOTION_EVENT_ACTION_UP) {
		static_cast<App *>(app->userData)->tap();
	}
	return 1;
}

} // namespace

void android_main(android_app *app)
{
	ANativeActivity_setWindowFlags(app->activity, AWINDOW_FLAG_KEEP_SCREEN_ON, 0);
	App self(app);
	app->userData = &self;
	app->onAppCmd = on_command;
	app->onInputEvent = on_input;
	try {
		while (!app->destroyRequested) {
			android_poll_source *source = nullptr;
			while (ALooper_pollOnce(self.drawing() ? 0 : -1, nullptr, nullptr, reinterpret_cast<void **>(&source)) >= 0) {
				if (source) {
					source->process(app, source);
				}
				if (app->destroyRequested) {
					break;
				}
			}
			if (self.drawing() && !app->destroyRequested) {
				self.turn();
			}
		}
	} catch (const std::exception &e) {
		self.log(std::string("FAILED: ") + e.what());
		self.mark_done("failed");
		ANativeActivity_finish(app->activity);
		// The glue needs its commands answered until Android is done with the activity.
		app->onAppCmd = [](android_app *a, std::int32_t c) {
			if (c == APP_CMD_TERM_WINDOW) {
				static_cast<App *>(a->userData)->window_gone();
			}
		};
		while (!app->destroyRequested) {
			android_poll_source *source = nullptr;
			if (ALooper_pollOnce(-1, nullptr, nullptr, reinterpret_cast<void **>(&source)) >= 0 && source) {
				source->process(app, source);
			}
		}
	}
	app->onAppCmd = nullptr;
}
