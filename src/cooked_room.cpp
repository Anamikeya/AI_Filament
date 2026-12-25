#include "cooked_room.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <type_traits>

namespace aif {

using rimgui::rt::vec3;

namespace {

constexpr char magic[8] = {'A', 'I', 'F', 'R', 'O', 'O', 'M', '2'};

// A non-negative float with a 5-bit exponent and `bits` of mantissa, rounded to the nearest.
std::uint32_t pack_float(float v, int bits)
{
	if (!(v > 0)) {
		return 0;
	}
	const std::uint32_t largest = (30u << bits) | ((1u << bits) - 1);
	int exponent = 0;
	(void)std::frexp(v, &exponent); // v = m * 2^exponent, m in 0.5..1.
	const int biased = std::max(exponent - 1 + 15, 1); // Below 1 the number has no leading one: denormal.
	const double steps = std::ldexp(double(v), bits - (biased - 15));
	const double rounded = std::floor(steps + 0.5);
	const double leading = double(1u << bits);
	// Rounding up to the next power of two carries into the exponent by itself.
	const double packed = rounded + (double(biased) - 1) * leading;
	return packed >= double(largest) ? largest : std::uint32_t(packed);
}

float unpack_float(std::uint32_t p, int bits)
{
	const std::uint32_t exponent = p >> bits, mantissa = p & ((1u << bits) - 1);
	return exponent == 0 ? std::ldexp(float(mantissa), 1 - 15 - bits) : std::ldexp(float(mantissa | (1u << bits)), int(exponent) - 15 - bits);
}

// Writes and reads the same fields in the same order. Both ends are little-endian (x64, arm64).
struct Writer {
	std::vector<char> out;
	template <typename T>
	void value(const T &v)
	{
		static_assert(std::is_trivially_copyable_v<T> && !std::is_same_v<T, bool>);
		const auto *p = reinterpret_cast<const char *>(&v);
		out.insert(out.end(), p, p + sizeof v);
	}
	void flag(bool v) { value(std::uint32_t(v)); }
	template <typename T>
	void list(const std::vector<T> &v)
	{
		value(std::uint32_t(v.size()));
		const auto *p = reinterpret_cast<const char *>(v.data());
		out.insert(out.end(), p, p + v.size() * sizeof(T));
	}
};

struct Reader {
	const char *at, *end;
	void take(void *to, std::size_t n)
	{
		if (std::size_t(end - at) < n) {
			throw std::runtime_error("the cooked room is cut short");
		}
		if (n) {
			std::memcpy(to, at, n);
		}
		at += n;
	}
	template <typename T>
	void value(T &v)
	{
		static_assert(std::is_trivially_copyable_v<T> && !std::is_same_v<T, bool>);
		take(&v, sizeof v);
	}
	void flag(bool &v)
	{
		std::uint32_t n = 0;
		value(n);
		v = n != 0;
	}
	template <typename T>
	void list(std::vector<T> &v)
	{
		std::uint32_t n = 0;
		value(n);
		if (std::size_t(end - at) / sizeof(T) < n) {
			throw std::runtime_error("the cooked room is cut short");
		}
		v.resize(n);
		take(v.data(), n * sizeof(T));
	}
};

template <typename Stream, typename Room>
void fields(Stream &s, Room &r)
{
	s.list(r.room.boxes);
	s.value(r.room.sun_direction);
	s.value(r.room.sky);
	s.list(r.balls);
	s.value(r.sun);
	s.value(r.sky_strength);
	s.value(r.eye);
	s.value(r.target);
	s.value(r.vertical_fov_degrees);
	s.value(r.exposure);
	s.value(r.width);
	s.value(r.height);
	s.list(r.charts);
	s.list(r.sky);
	s.list(r.sun_bounced);
	s.list(r.both);
	s.value(r.probes.origin);
	s.value(r.probes.spacing);
	s.value(r.probes.nx);
	s.value(r.probes.ny);
	s.value(r.probes.nz);
	s.value(r.probes.off_surface);
}

} // namespace

std::uint32_t pack_r11g11b10f(vec3 c)
{
	return pack_float(c.x, 6) | pack_float(c.y, 6) << 11 | pack_float(c.z, 5) << 22;
}

vec3 unpack_r11g11b10f(std::uint32_t p)
{
	return {unpack_float(p & 0x7ff, 6), unpack_float(p >> 11 & 0x7ff, 6), unpack_float(p >> 22, 5)};
}

CookedRoom cook(const RoomLayout &layout, const bake::Options &options)
{
	CookedRoom out;
	for (const auto &box : layout.boxes) {
		out.room.boxes.push_back(box.is);
	}
	for (const auto &ball : layout.balls) {
		out.balls.push_back(ball.is);
	}
	const float degree = rimgui::rt::pi / 180;
	const float a = layout.sun_azimuth_degrees * degree, e = layout.sun_elevation_degrees * degree;
	out.room.sun_direction = rimgui::rt::normalize({std::cos(e) * std::sin(a), std::sin(e), std::cos(e) * std::cos(a)});
	out.room.sun_arc = bake::sun_azimuth({std::sin(a), 0, std::cos(a)});
	out.sun = layout.sun_colour * layout.sun_intensity;
	out.sky_strength = layout.sky_strength;
	out.target = layout.target;
	const vec3 forward = rimgui::rt::normalize({-std::sin(layout.yaw) * std::cos(layout.pitch), -std::sin(layout.pitch), -std::cos(layout.yaw) * std::cos(layout.pitch)});
	out.eye = layout.target - forward * layout.distance;
	out.vertical_fov_degrees = layout.vertical_fov_degrees;
	out.exposure = std::exp2(layout.exposure_ev);

	bake::Baked baked = bake::bake(out.room, options);
	const bake::Lightmap &map = baked.lightmap;
	out.width = map.width;
	out.height = map.height;
	out.charts = map.charts;
	for (std::size_t i = 0; i < map.sky.size(); ++i) {
		out.sky.push_back(pack_r11g11b10f(map.sky[i]));
		out.sun_bounced.push_back(pack_r11g11b10f(map.sun[i]));
		out.both.push_back(pack_r11g11b10f(map.sky[i] * out.sky_strength + map.sun[i] * out.sun));
	}
	out.probes = std::move(baked.probes);
	return out;
}

std::vector<char> to_bytes(const CookedRoom &room)
{
	Writer w;
	w.value(magic);
	fields(w, room);
	w.value(std::uint32_t(room.probes.probes.size()));
	for (const auto *probes : {&room.probes.probes, &room.probes.fitted}) {
		for (const bake::Probe &p : *probes) {
			w.value(p.sky);
			w.value(p.sun);
			w.flag(p.valid);
		}
	}
	return std::move(w.out);
}

CookedRoom from_bytes(const char *data, std::size_t size)
{
	Reader r{data, data + size};
	char head[sizeof magic]{};
	r.value(head);
	if (std::memcmp(head, magic, sizeof magic) != 0) {
		throw std::runtime_error("not a cooked room of this version");
	}
	CookedRoom room;
	fields(r, room);
	std::uint32_t probes = 0;
	r.value(probes);
	constexpr std::size_t probe_bytes = 2 * sizeof(bake::Harmonics) + 4;
	if (std::size_t(r.end - r.at) != 2 * probes * probe_bytes) { // As they are, and as fitted for pixels.
		throw std::runtime_error("the cooked room has the wrong length");
	}
	for (auto *list : {&room.probes.probes, &room.probes.fitted}) {
		list->resize(probes);
		for (bake::Probe &p : *list) {
			r.value(p.sky);
			r.value(p.sun);
			r.flag(p.valid);
		}
	}
	const auto within = [](int n, int most) { return n > 0 && n <= most; };
	const std::size_t texels = within(room.width, 16384) && within(room.height, 16384) ? std::size_t(room.width) * std::size_t(room.height) : 0;
	const bake::ProbeGrid &g = room.probes;
	if (texels == 0 || room.sky.size() != texels || room.sun_bounced.size() != texels || room.both.size() != texels ||
		room.charts.size() != room.room.boxes.size() * 6 || !within(g.nx, 1024) || !within(g.ny, 341) || // Three slabs of the grid's texture lie one above the other.
		 !within(g.nz, 1024) ||
		std::size_t(g.nx) * std::size_t(g.ny) * std::size_t(g.nz) != g.probes.size() || !(g.spacing > 0) || !(g.off_surface >= 0)) {
		throw std::runtime_error("the cooked room does not add up");
	}
	return room;
}

} // namespace aif
