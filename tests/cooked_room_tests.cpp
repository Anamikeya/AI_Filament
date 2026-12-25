// The cooked room file: colours packed as the graphics card reads them, a room written and read back, and broken files refused.
#include "cooked_room.h"

#include <cmath>
#include <cstdio>
#include <stdexcept>

using rimgui::rt::vec3;

namespace {

int failures = 0;

void check(bool good, const char *what)
{
	if (!good) {
		std::printf("FAILED: %s\n", what);
		++failures;
	}
}

bool refused(const std::vector<char> &bytes)
{
	try {
		(void)aif::from_bytes(bytes.data(), bytes.size());
	} catch (const std::runtime_error &) {
		return true;
	}
	return false;
}

void packing()
{
	// From the format's definition: 1 is exponent 15 with no mantissa.
	check(aif::pack_r11g11b10f({1, 1, 1}) == ((15u << 6) | (15u << 6) << 11 | (15u << 5) << 22), "one");
	check(aif::pack_r11g11b10f({0, -3, std::nanf("")}) == 0, "zero, negative and not a number are 0");
	check(aif::pack_r11g11b10f({1e9f, 1e9f, 1e9f}) == (0x7bfu | 0x7bfu << 11 | 0x3dfu << 22), "too large becomes the largest");
	check(aif::unpack_r11g11b10f(aif::pack_r11g11b10f({1.999f, 0, 0})).x == 2, "rounding up carries into the exponent");
	bool near_enough = true, same_again = true;
	for (float v = 1e-4f; v < 60000; v *= 1.0173f) {
		const vec3 back = aif::unpack_r11g11b10f(aif::pack_r11g11b10f({v, v, v}));
		near_enough = near_enough && std::fabs(back.x - v) <= v / 128 + 1e-6f && std::fabs(back.z - v) <= v / 64 + 2e-6f;
		same_again = same_again && aif::pack_r11g11b10f(back) == aif::pack_r11g11b10f({v, v, v});
	}
	check(near_enough, "within half a step");
	check(same_again, "a packed colour packs to itself");
}

void files()
{
	aif::bake::Options quick;
	quick.samples = 4;
	quick.probe_samples = 16;
	quick.texels_per_metre = 2;
	quick.probe_spacing = 2;
	const aif::CookedRoom room = aif::cook(aif::room_layout(), quick);
	const auto bytes = aif::to_bytes(room);
	const aif::CookedRoom back = aif::from_bytes(bytes.data(), bytes.size());
	check(aif::to_bytes(back) == bytes, "a room read back writes the same file");
	check(back.room.boxes.size() == aif::room_layout().boxes.size() && back.balls.size() == 3 && back.probes.probes.size() == room.probes.probes.size() &&
			  back.probes.fitted.size() == room.probes.probes.size() && back.probes.off_surface == room.probes.off_surface,
		"all of it is there");
	// Every texel of the one layer is the two added up, but for rounding.
	bool adds_up = true;
	for (std::size_t i = 0; i < room.both.size(); ++i) {
		const vec3 sum = aif::unpack_r11g11b10f(room.sky[i]) * room.sky_strength + aif::unpack_r11g11b10f(room.sun_bounced[i]) * room.sun;
		const vec3 one = aif::unpack_r11g11b10f(room.both[i]);
		adds_up = adds_up && std::fabs(sum.x - one.x) <= 0.02f * sum.x + 1e-3f && std::fabs(sum.z - one.z) <= 0.04f * sum.z + 1e-3f;
	}
	check(adds_up, "the one layer is the sum of the two");

	bool all_refused = refused({});
	for (std::size_t n = 0; n < bytes.size(); n += bytes.size() / 97 + 1) {
		all_refused = all_refused && refused({bytes.begin(), bytes.begin() + std::ptrdiff_t(n)});
	}
	check(all_refused, "a file cut short is refused");
	auto longer = bytes;
	longer.push_back(0);
	check(refused(longer), "a file with more at its end is refused");
	auto other = bytes;
	other[7] = '0';
	check(refused(other), "another version is refused");
}

} // namespace

int main()
{
	packing();
	files();
	std::printf("%d failures\n", failures);
	return failures ? 1 : 0;
}
