// The phone's measuring run on this PC, without a window: phone_rehearsal <materials folder> <room file> <out folder>
// [--rounds n] [--size WxH] [--batch seconds]. A district file (cook_district) or a home file (cook_home)
// in the room's place: that one's run.
// Its times say nothing about a phone; its pictures should be the lab's.
#include "district_run.h"
#include "home_run.h"
#include "phone_run.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace {

std::vector<char> read(const std::filesystem::path &path)
{
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

int run(const std::filesystem::path &materials, const std::filesystem::path &room, const std::filesystem::path &out, const aif::RunOptions &options)
{
	std::filesystem::create_directories(out);
	const auto bytes = read(room);
	filament::Engine *engine = filament::Engine::Builder().backend(filament::Engine::Backend::OPENGL).build();
	if (!engine) {
		throw std::runtime_error("Filament could not start");
	}
	struct Closing {
		filament::Engine *engine;
		~Closing() { filament::Engine::destroy(engine); }
	} closing{engine};
	const auto material = [&](const char *name) { return read(materials / name); };
	const auto log = [](const std::string &line) { std::printf("%s\n", line.c_str()); };
	bool saved = true;
	const auto save = [&](const std::string &name, const void *data, std::size_t size) {
		std::ofstream file(out / name, std::ios::binary);
		file.write(static_cast<const char *>(data), std::streamsize(size));
		saved = saved && file.flush().good();
	};
	if (room.extension() == ".district") {
		aif::DistrictRun district(*engine, aif::district_from_bytes(bytes.data(), bytes.size()), material, options, log, save);
		while (district.step()) {
		}
		filament::SwapChain *screen = engine->createSwapChain(std::uint32_t(options.width), std::uint32_t(options.height));
		int drawn = 0;
		double timed = 0;
		for (int i = 0; i < 5 * aif::DistrictRun::shown_ways; ++i) {
			drawn += district.present(screen, i / 5, options.width, options.height) ? 1 : 0;
			engine->flushAndWait();
			if (i % 5 == 2) { // Between frames on the screen, as the heat test does.
				timed = district.time_shown(i / 5, options.width, options.height);
				std::printf("TIMED %.2f ms a frame\n", timed);
			}
		}
		engine->destroy(screen);
		std::printf("SCREEN %d of %d frames drawn\n", drawn, 5 * aif::DistrictRun::shown_ways);
		return saved && drawn > 0 && timed > 0 && district.table_agrees() ? 0 : 1;
	}
	if (room.extension() == ".home") {
		aif::HomeRun home(*engine, aif::home_from_bytes(bytes.data(), bytes.size()), material, options, log, save);
		while (home.step()) {
		}
		filament::SwapChain *screen = engine->createSwapChain(std::uint32_t(options.width), std::uint32_t(options.height));
		int drawn = 0;
		for (int i = 0; i < 20; ++i) {
			home.switch_lamp(aif::HomeLamp(i % aif::home_lamps));
			drawn += home.present(screen, options.width, options.height) ? 1 : 0;
			engine->flushAndWait();
		}
		engine->destroy(screen);
		std::printf("SCREEN %d of 20 frames drawn\n", drawn);
		return saved && drawn > 0 ? 0 : 1;
	}
	aif::RoomView view(*engine, aif::from_bytes(bytes.data(), bytes.size()), material);
	aif::PhoneRun phone(view, options, log, save);
	while (phone.step()) {
	}
	// What the phone does last: frames to a screen, with a ball rolling.
	filament::SwapChain *screen = engine->createSwapChain(std::uint32_t(options.width), std::uint32_t(options.height));
	int drawn = 0;
	for (int i = 0; i < 30; ++i) {
		view.move_ball(0, {0.7f + 0.05f * float(i), 0.4f, 0.4f});
		drawn += view.present(screen, aif::Look(i % 4), options.width, options.height, 0.6f) ? 1 : 0;
		engine->flushAndWait();
	}
	engine->destroy(screen);
	std::printf("SCREEN %d of 30 frames drawn\n", drawn);
	return saved && drawn > 0 ? 0 : 1;
}

} // namespace

int main(int argc, char **argv)
{
	aif::RunOptions options;
	bool good = argc >= 4;
	for (int i = 4; good && i < argc; i += 2) {
		if (i + 1 >= argc) {
			good = false;
		} else if (std::strcmp(argv[i], "--rounds") == 0) {
			options.rounds = std::clamp(std::atoi(argv[i + 1]), 1, 1000);
		} else if (std::strcmp(argv[i], "--batch") == 0) {
			options.batch_seconds = std::clamp(std::atof(argv[i + 1]), 0.001, 10.0);
		} else {
			good = std::strcmp(argv[i], "--size") == 0 && std::sscanf(argv[i + 1], "%dx%d", &options.width, &options.height) == 2 && options.width > 0 &&
				   options.height > 0 && options.width <= 8192 && options.height <= 8192;
		}
	}
	if (!good) {
		std::printf("phone_rehearsal <materials folder> <room, district or home file> <out folder> [--rounds n] [--size WxH] [--batch seconds]\n");
		return 2;
	}
	try {
		return run(argv[1], argv[2], argv[3], options);
	} catch (const std::exception &e) {
		std::printf("%s\n", e.what());
		return 1;
	}
}
