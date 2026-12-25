// A picture the phone took, as the lab would show it: show_picture <picture.rgba32f> <width> <height> <room file> <out.png>
// Puts the room's sky behind it, then the lab's exposure, tone curve and gamma (rimgui_tonemap.frag).
#include "cooked_room.h"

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
	if (argc != 6) {
		std::printf("show_picture <picture.rgba32f> <width> <height> <room file> <out.png>\n");
		return 2;
	}
	const auto read = [](const char *path) {
		std::ifstream in(path, std::ios::binary);
		return std::vector<char>{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
	};
	try {
		const auto bytes = read(argv[1]), room_bytes = read(argv[4]);
		const int width = std::atoi(argv[2]), height = std::atoi(argv[3]);
		const aif::CookedRoom room = aif::from_bytes(room_bytes.data(), room_bytes.size());
		if (width <= 0 || height <= 0 || width > 16384 || height > 16384 || bytes.size() != std::size_t(width) * std::size_t(height) * 16) {
			std::printf("%s is not a picture of %d x %d\n", argv[1], width, height);
			return 2;
		}
		std::vector<float> in(bytes.size() / 4);
		std::memcpy(in.data(), bytes.data(), bytes.size());
		std::vector<unsigned char> out(in.size());
		const vec3 forward = rimgui::rt::normalize(room.target - room.eye), right = rimgui::rt::normalize(rimgui::rt::cross(forward, {0, 1, 0}));
		const vec3 up = rimgui::rt::cross(right, forward);
		const float tall = std::tan(room.vertical_fov_degrees * rimgui::rt::pi / 360), wide = tall * float(width) / float(height);
		for (int y = 0; y < height; ++y) {
			for (int x = 0; x < width; ++x) {
				const std::size_t at = (std::size_t(y) * std::size_t(width) + std::size_t(x)) * 4;
				if (!std::isfinite(in[at]) || !std::isfinite(in[at + 1]) || !std::isfinite(in[at + 2]) || !std::isfinite(in[at + 3])) {
					out[at] = out[at + 2] = out[at + 3] = 255; // Magenta, as the lab shows them.
					continue;
				}
				const float u = (float(x) + 0.5f) / float(width) * 2 - 1, v = (float(y) + 0.5f) / float(height) * 2 - 1;
				const vec3 sky = room.room.sky.radiance(rimgui::rt::normalize(forward + right * (u * wide) + up * (v * tall))) * room.sky_strength;
				const vec3 colour = (vec3{in[at], in[at + 1], in[at + 2]} + sky * (1 - in[at + 3])) * room.exposure;
				const float channels[3]{colour.x, colour.y, colour.z};
				for (std::size_t c = 0; c < 3; ++c) {
					const float l = std::max(channels[c], 0.0f);
					const float t = std::clamp((l * (2.51f * l + 0.03f)) / (l * (2.43f * l + 0.59f) + 0.14f), 0.0f, 1.0f);
					const float s = t <= 0.0031308f ? t * 12.92f : 1.055f * std::pow(t, 1 / 2.4f) - 0.055f;
					out[at + c] = static_cast<unsigned char>(std::lround(std::clamp(s, 0.0f, 1.0f) * 255));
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
