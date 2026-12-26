#include "cooked_district.h"

#include "bytes.h"

#include <utility>

namespace aif {

namespace {

constexpr char magic[8] = {'A', 'I', 'F', 'D', 'I', 'S', 'T', '1'};

// Writes and reads the same fields in the same order.
template <typename Stream, typename District>
void fields(Stream &s, District &d)
{
	s.value(d.side);
	s.value(d.rings);
	s.value(d.sun);
	s.value(d.sky_strength);
	s.value(d.grid.origin);
	s.value(d.grid.spacing);
	s.value(d.grid.nx);
	s.value(d.grid.ny);
	s.value(d.grid.nz);
	s.value(d.grid.off_surface);
	s.list(d.grid.light);
}

} // namespace

CookedDistrict cook_district(float side, int rings, const bake::Options &options)
{
	CookedDistrict d;
	d.side = side;
	d.rings = rings;
	d.sun = district_sun;
	bake::Baked baked = bake::bake(make_district(side, rings), options);
	d.grid = bake::light_grid(baked.probes, d.sun, d.sky_strength);
	d.objects = std::move(baked.objects);
	return d;
}

std::vector<char> to_bytes(const CookedDistrict &d)
{
	Writer w;
	w.value(magic);
	fields(w, d);
	w.value(std::uint32_t(d.objects.size()));
	for (const bake::Probe &o : d.objects) {
		w.flag(o.valid);
		if (o.valid) {
			w.value(o.sky);
			w.value(o.sun);
		}
	}
	return std::move(w.out);
}

CookedDistrict district_from_bytes(const char *data, std::size_t size)
{
	Reader r{data, data + size};
	char head[sizeof magic]{};
	r.value(head);
	if (std::memcmp(head, magic, sizeof magic) != 0) {
		throw std::runtime_error("not a cooked district of this version");
	}
	CookedDistrict d;
	fields(r, d);
	std::uint32_t objects = 0;
	r.value(objects);
	if (objects > std::size_t(r.end - r.at) / 4) {
		throw std::runtime_error("the file is cut short");
	}
	d.objects.resize(objects);
	for (bake::Probe &o : d.objects) {
		r.flag(o.valid);
		if (o.valid) {
			r.value(o.sky);
			r.value(o.sun);
		}
	}
	const auto within = [](int n) { return n > 0 && n <= 1024; };
	const bake::LightGrid &g = d.grid;
	if (r.at != r.end || !(d.side >= 60 && d.side <= 1000) || d.rings < 2 || d.rings > 100 || !within(g.nx) || !within(g.ny) || !within(g.nz) || !(g.spacing > 0) ||
		g.light.size() != std::size_t(g.nx) * std::size_t(g.ny) * std::size_t(g.nz) * 3) {
		throw std::runtime_error("the cooked district does not add up");
	}
	return d;
}

} // namespace aif
