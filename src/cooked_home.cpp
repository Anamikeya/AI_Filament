#include "cooked_home.h"

#include "bytes.h"

namespace aif {

namespace {

constexpr char magic[8] = {'A', 'I', 'F', 'H', 'O', 'M', 'E', '1'};
constexpr std::size_t all_layers = 2 + 2 * std::size_t(home_lamps);

} // namespace

void CookedHome::light(const HomeLight &now, bool whole_lamps, bake::LightGrid &grid, std::vector<bake::Harmonics> &objects) const
{
	std::vector<rimgui::rt::vec3> strengths(all_layers);
	strengths[0] = rimgui::rt::vec3{1, 1, 1} * now.sky;
	strengths[1] = now.sun;
	for (std::size_t l = 0; l < std::size_t(home_lamps); ++l) {
		strengths[2 + (whole_lamps ? std::size_t(home_lamps) : 0) + l] = now.lamps[l];
	}
	layers.mix(strengths, grid, objects);
}

std::vector<bake::Probe> CookedHome::objects(std::size_t placements) const
{
	std::vector<bake::Probe> out(placements);
	for (bake::Probe &p : out) {
		p.valid = false;
	}
	for (const std::uint32_t i : layers.own) {
		out.at(i).valid = true;
	}
	return out;
}

bake::Options home_options()
{
	bake::Options o;
	o.probe_spacing = 0.25f;
	o.samples = 144;
	o.probe_samples = 256;
	o.object_size = 1;
	return o;
}

CookedHome cook_home(const bake::Options &options)
{
	bake::Scene scene = make_home();
	for (std::size_t l = 0; l < std::size_t(home_lamps); ++l) { // Once more, in the same bake, with what comes straight from it.
		bake::Lamp lamp = scene.lamps[l];
		lamp.direct = true;
		scene.lamps.push_back(lamp);
	}
	return {bake::light_layers(bake::bake(scene, options))};
}

std::vector<char> to_bytes(const CookedHome &home)
{
	const bake::LightLayers &l = home.layers;
	Writer w;
	w.value(magic);
	w.value(l.shape.origin);
	w.value(l.shape.spacing);
	w.value(l.shape.nx);
	w.value(l.shape.ny);
	w.value(l.shape.nz);
	w.value(l.shape.off_surface);
	w.list(l.own);
	for (const bake::LightLayers::Layer &layer : l.layers) {
		w.list(layer.grid);
		w.list(layer.objects);
	}
	return std::move(w.out);
}

CookedHome home_from_bytes(const char *data, std::size_t size)
{
	Reader r{data, data + size};
	char head[sizeof magic]{};
	r.value(head);
	if (std::memcmp(head, magic, sizeof magic) != 0) {
		throw std::runtime_error("not a cooked home of this version");
	}
	CookedHome home;
	bake::LightLayers &l = home.layers;
	r.value(l.shape.origin);
	r.value(l.shape.spacing);
	r.value(l.shape.nx);
	r.value(l.shape.ny);
	r.value(l.shape.nz);
	r.value(l.shape.off_surface);
	r.list(l.own);
	l.layers.resize(all_layers);
	for (bake::LightLayers::Layer &layer : l.layers) {
		r.list(layer.grid);
		r.list(layer.objects);
	}
	const auto within = [](int n) { return n > 0 && n <= 1024; };
	bool good = r.at == r.end && within(l.shape.nx) && within(l.shape.ny) && within(l.shape.nz) && l.shape.spacing > 0;
	const std::size_t texels = good ? std::size_t(l.shape.nx) * std::size_t(l.shape.ny) * std::size_t(l.shape.nz) * 3 : 0;
	for (const bake::LightLayers::Layer &layer : l.layers) {
		good = good && layer.grid.size() == texels && layer.objects.size() == l.own.size();
	}
	const std::size_t placements = make_home().placements.size();
	for (const std::uint32_t i : l.own) {
		good = good && i < placements;
	}
	if (!good) {
		throw std::runtime_error("the cooked home does not add up");
	}
	return home;
}

} // namespace aif
