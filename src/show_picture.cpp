// A picture the phone took, as the lab would show it: show_picture <picture.rgba32f> <width> <height> <room file> <out.png>
// or, of the district, with its file for the room's and the name of the eye (district.h) after the rest; or of the home's
// evening, with the word home for the file and the name of its eye (home.h).
// Puts the room's sky behind it, then the lab's exposure, tone curve and gamma (rimgui_tonemap.frag).
#include "cooked_district.h"
#include "home.h"
#include "cooked_room.h"
#include "picture.h"

#include <rimgui/rt/image.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iterator>

using rimgui::rt::vec3;

int main(int argc, char **argv)
{
	if (argc != 6 && argc != 7) {
		std::printf("show_picture <picture.rgba32f> <width> <height> <room or district file> <out.png> [eye]\n");
		return 2;
	}
	const auto read = [](const char *path) {
		std::ifstream in(path, std::ios::binary);
		return std::vector<char>{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	};
	try {
		const auto bytes = read(argv[1]), room_bytes = read(argv[4]);
		const int width = std::atoi(argv[2]), height = std::atoi(argv[3]);
		aif::Eye eye;
		aif::bake::Sky sky;
		float sky_strength = 1, exposure = 1;
		if (argc == 7 && std::strcmp(argv[4], "home") == 0) {
			bool found = false;
			for (const aif::HomeEye &e : aif::home_eyes()) {
				if (std::strcmp(e.name, argv[6]) == 0) {
					eye = e.eye;
					found = true;
				}
			}
			if (!found) {
				std::printf("the home has no eye %s\n", argv[6]);
				return 2;
			}
			sky_strength = 0.12f;
			exposure = aif::home_exposure;
		} else if (argc == 7) {
			const aif::CookedDistrict district = aif::district_from_bytes(room_bytes.data(), room_bytes.size());
			bool found = false;
			for (const aif::DistrictEye &e : aif::district_eyes(district.side)) {
				if (std::strcmp(e.name, argv[6]) == 0) {
					eye = e.eye;
					found = true;
				}
			}
			if (!found) {
				std::printf("the district has no eye %s\n", argv[6]);
				return 2;
			}
			sky = aif::make_district(district.side, district.rings).sky;
			sky_strength = district.sky_strength;
			exposure = aif::district_exposure;
		} else {
			const aif::CookedRoom room = aif::from_bytes(room_bytes.data(), room_bytes.size());
			eye = {room.eye, room.target, room.vertical_fov_degrees};
			sky = room.room.sky;
			sky_strength = room.sky_strength;
			exposure = room.exposure;
		}
		if (width <= 0 || height <= 0 || width > 16384 || height > 16384 || bytes.size() != std::size_t(width) * std::size_t(height) * 16) {
			std::printf("%s is not a picture of %d x %d\n", argv[1], width, height);
			return 2;
		}
		std::vector<float> in(bytes.size() / 4);
		std::memcpy(in.data(), bytes.data(), bytes.size());
		std::vector<unsigned char> out(in.size());
		const vec3 forward = rimgui::rt::normalize(eye.to - eye.from), right = rimgui::rt::normalize(rimgui::rt::cross(forward, {0, 1, 0}));
		const vec3 up = rimgui::rt::cross(right, forward);
		const float tall = std::tan(eye.vertical_fov_degrees * rimgui::rt::pi / 360), wide = tall * float(width) / float(height);
		for (int y = 0; y < height; ++y) {
			for (int x = 0; x < width; ++x) {
				const std::size_t at = (std::size_t(y) * std::size_t(width) + std::size_t(x)) * 4;
				if (!std::isfinite(in[at]) || !std::isfinite(in[at + 1]) || !std::isfinite(in[at + 2]) || !std::isfinite(in[at + 3])) {
					out[at] = out[at + 2] = out[at + 3] = 255; // Magenta, as the lab shows them.
					continue;
				}
				const float u = (float(x) + 0.5f) / float(width) * 2 - 1, v = (float(y) + 0.5f) / float(height) * 2 - 1;
				const vec3 behind = sky.radiance(rimgui::rt::normalize(forward + right * (u * wide) + up * (v * tall))) * sky_strength;
				const vec3 colour = (vec3{in[at], in[at + 1], in[at + 2]} + behind * (1 - in[at + 3])) * exposure;
				const float channels[3]{colour.x, colour.y, colour.z};
				for (std::size_t c = 0; c < 3; ++c) {
					out[at + c] = static_cast<unsigned char>(std::lround(aif::shown(channels[c]) * 255));
				}
				out[at + 3] = 255;
			}
		}
		if (!rimgui::rt::write_png_bottom_up(argv[5], width, height, out.data())) {
			std::printf("cannot write %s\n", argv[5]);
			return 1;
		}
	} catch (const std::exception &e) {
		std::printf("%s\n", e.what());
		return 1;
	}
	return 0;
}
