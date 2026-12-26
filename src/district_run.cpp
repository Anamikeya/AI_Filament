#include "district_run.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace aif {

namespace {

constexpr int tiny_width = 32, tiny_height = 18, lead = 4;

enum Kind { AllGrid, Table, Instances, kinds }; // Of MeshView.

double quantile(std::vector<double> v, double q)
{
	if (v.empty()) {
		return 0;
	}
	std::sort(v.begin(), v.end());
	return v[std::size_t(std::lround(q * double(v.size() - 1)))];
}

} // namespace

struct DistrictRun::Way {
	const char *name;
	int kind;
	MeshLight light;
	bool instancing; // Filament's own: things of the same mesh and material instance in one draw call.
};

const DistrictRun::Way DistrictRun::ways[] = {
	{"one_ambient_light", AllGrid, MeshLight::OneLight, true},
	{"all_from_grid", AllGrid, MeshLight::Grid, true},
	{"own_light_table", Table, MeshLight::Grid, true},
	{"own_light_instances", Instances, MeshLight::Grid, true},
	{"own_light_table_not_instanced", Table, MeshLight::Grid, false},
};

DistrictRun::DistrictRun(filament::Engine &engine, CookedDistrict district, const std::function<std::vector<char>(const char *)> &file, RunOptions options, PhoneRun::Log log, PhoneRun::Save save)
	: engine_(engine), district_(std::move(district)), scene_(make_district(district_.side, district_.rings)), file_(file), options_(options), log_(std::move(log)), save_(std::move(save))
{
	if (scene_.placements.size() != district_.objects.size()) {
		throw std::runtime_error("the cooked district is of another one");
	}
	std::size_t triangles = 0, own = 0;
	for (const bake::Placement &p : scene_.placements) {
		const bake::Mesh &m = scene_.meshes[std::size_t(p.mesh)];
		for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
			const rimgui::rt::vec3 a = m.positions[m.indices[i]];
			triangles += std::size_t(rimgui::rt::length(rimgui::rt::cross(m.positions[m.indices[i + 1]] - a, m.positions[m.indices[i + 2]] - a)) > 1e-6f); // Not a ball's poles.
		}
	}
	for (const bake::Probe &o : district_.objects) {
		own += std::size_t(o.valid);
	}
	log_("DISTRICT " + std::to_string(int(district_.side)) + " m, " + std::to_string(scene_.placements.size()) + " things, " + std::to_string(own) + " with a light of their own, " +
		std::to_string(triangles) + " triangles");
	const auto part = [](int n) { return std::max(int(std::lround(n * 0.6)), 1); };
	const int width = part(options.width), height = part(options.height);
	for (int w = 0; w < int(std::size(ways)); ++w) {
		for (int eye = 0; eye < 2; ++eye) {
			cases_.push_back({w, eye, true, width, height, 0, {}, {}, {}});
			cases_.push_back({w, eye, false, width, height, 0, {}, {}, {}});
			cases_.push_back({w, eye, true, tiny_width, tiny_height, 0, {}, {}, {}}); // Nearly no pixels: the processor's work and the corners'.
		}
	}
	start_round();
}

DistrictRun::~DistrictRun() = default;

void DistrictRun::make_view(int kind)
{
	if (kind == kind_) {
		return;
	}
	view_.reset(); // First: a phone has little memory.
	kind_ = -1;
	const std::vector<bake::Probe> none;
	view_ = std::make_unique<MeshView>(engine_, scene_, district_.grid, kind == AllGrid ? none : district_.objects, district_.sun, district_.sky_strength, std::vector<Mover>{}, file_,
		kind == Instances ? ObjectLights::Instances : ObjectLights::Table);
	kind_ = kind;
}

// As the engine's games draw on the phone: a shadow map of 1024, one cascade, no anti-aliasing.
MeshShot DistrictRun::shot(const Case &c) const
{
	MeshShot s;
	s.light = ways[c.way].light;
	s.shadows = c.shadows;
	s.shadow_distance = 30;
	s.shadow_map = 1024;
	s.shadow_cascades = 1;
	s.samples = 1;
	s.width = c.width;
	s.height = c.height;
	return s;
}

// Seconds a frame. A batch holds what it takes until every thread and the card have work, and until the last is done: much
// beside the few frames that a slow phone gets through. So a short batch's time is taken off a long one's.
Batch DistrictRun::measure(const Case &c, int frames)
{
	engine_.setAutomaticInstancingEnabled(ways[c.way].instancing);
	const Eye eye = district_eyes(district_.side)[std::size_t(c.eye)].eye;
	const Batch few = view_->draw_batch(eye, shot(c), lead), all = view_->draw_batch(eye, shot(c), lead + frames);
	return {(all.whole - few.whole) / frames, (all.calling - few.calling) / frames, (all.processor - few.processor) / frames};
}

void DistrictRun::start_round()
{
	std::array<int, kinds> of_kind{0, 1, 2};
	std::shuffle(of_kind.begin(), of_kind.end(), random_);
	order_.resize(cases_.size());
	for (std::size_t i = 0; i < order_.size(); ++i) {
		order_[i] = i;
	}
	std::shuffle(order_.begin(), order_.end(), random_);
	std::stable_sort(order_.begin(), order_.end(), [&](std::size_t a, std::size_t b) {
		return std::find(of_kind.begin(), of_kind.end(), ways[cases_[a].way].kind) < std::find(of_kind.begin(), of_kind.end(), ways[cases_[b].way].kind);
	});
	next_ = 0;
}

// Whether twice the frames take twice the time: if not, some are skipped, and nothing here means much. One measurement a
// call; false after the last of this view's.
bool DistrictRun::check_scaling()
{
	const Case &c = cases_[next_];
	if (ways[c.way].kind == kind_ && c.shadows && c.width != tiny_width) {
		const double one = measure(c, c.frames).whole;
		ratios_.push_back(measure(c, c.frames * 2).whole * 2 / one);
		if (ratios_.size() < 3) {
			return true;
		}
		char line[160];
		std::snprintf(line, sizeof line, "CHECK %s %s: twice the frames take %.2f times as long (2 is right)", district_eyes(district_.side)[std::size_t(c.eye)].name, ways[c.way].name,
			quantile(ratios_, 0.5));
		log_(line);
		ratios_.clear();
	}
	return ++next_ < cases_.size();
}

// At the lab's quality. The table's and the instances' must be the same, or the table is misread on this machine.
void DistrictRun::take_picture(std::size_t e)
{
	const DistrictEye eye = district_eyes(district_.side)[e];
	engine_.setAutomaticInstancingEnabled(true);
	MeshShot s;
	s.width = 1280;
	s.height = 720;
	s.shadow_distance = district_.side * 1.8f;
	const Picture p = view_->take_picture(eye.eye, s);
	save_(std::string(eye.name) + (kind_ == Table ? "_table" : "_instances") + "_1280x720.rgba32f", p.rgba.data(), p.rgba.size() * sizeof(float));
	if (kind_ == Table) {
		pictures_.push_back(p.rgba);
		return;
	}
	double most = 0;
	std::size_t off = 0;
	for (std::size_t i = 0; i < p.rgba.size(); ++i) {
		const double d = std::fabs(double(shown(p.rgba[i] * district_exposure)) - double(shown(pictures_[e][i] * district_exposure)));
		most = d <= most ? most : d; // Also what is not a number.
		off += std::size_t(!(d <= 1.0 / 255));
	}
	agrees_ = agrees_ && off == 0;
	char line[160];
	std::snprintf(line, sizeof line, "PICTURE %s: the table against a material instance a thing: at most %.4f apart, %zu of %zu values by more than 1/255", eye.name, most, off, p.rgba.size());
	log_(line);
}

void DistrictRun::summarise()
{
	const auto eyes = district_eyes(district_.side);
	for (const Case &c : cases_) {
		const auto base = std::find_if(cases_.begin(), cases_.end(), [&](const Case &o) { return ways[o.way].light == MeshLight::Grid && o.eye == c.eye && o.shadows == c.shadows && o.width == c.width; });
		std::vector<double> more;
		for (std::size_t i = 0; i < c.whole.size(); ++i) {
			more.push_back(c.whole[i] - base->whole[i]);
		}
		char line[400];
		std::snprintf(line, sizeof line,
			"RESULT %s %dx%d %s %s: %.2f ms a frame (middle half %.2f to %.2f), against all from the grid %+.2f (%+.2f to %+.2f); processor: calling thread %.2f, all threads %.2f",
			eyes[std::size_t(c.eye)].name, c.width, c.height, c.shadows ? "shadows" : "no_shadows", ways[c.way].name, quantile(c.whole, 0.5), quantile(c.whole, 0.25), quantile(c.whole, 0.75), quantile(more, 0.5),
			quantile(more, 0.25), quantile(more, 0.75), quantile(c.calling, 0.5), quantile(c.processor, 0.5));
		log_(line);
	}
}

bool DistrictRun::step()
{
	switch (stage_) {
	case 0: { // How many frames make a batch; the first round's order serves.
		Case &c = cases_[order_[next_]];
		make_view(ways[c.way].kind);
		(void)measure(c, 2);
		const double ms = measure(c, 6).whole * 1000;
		c.frames = std::clamp(int(std::ceil(options_.batch_seconds * 1000 / std::max(ms, 0.01))), 10, 300);
		if (++next_ == order_.size()) {
			for (Case &one : cases_) { // The same number for cases that are compared.
				for (const Case &o : cases_) {
					one.frames = o.eye == one.eye && o.shadows == one.shadows && o.width == one.width ? std::max(one.frames, o.frames) : one.frames;
				}
			}
			start_round();
			++stage_;
		}
		return true;
	}
	case 1: {
		Case &c = cases_[order_[next_]];
		const int before = kind_;
		make_view(ways[c.way].kind);
		if (kind_ != before) { // The shaders are made anew with a view: not to be in the times.
			for (const Case &o : cases_) {
				if (ways[o.way].kind == kind_) {
					engine_.setAutomaticInstancingEnabled(ways[o.way].instancing);
					(void)view_->draw_batch(district_eyes(district_.side)[std::size_t(o.eye)].eye, shot(o), 2);
				}
			}
		}
		const Batch b = measure(c, c.frames);
		c.whole.push_back(b.whole * 1000);
		c.calling.push_back(b.calling * 1000);
		c.processor.push_back(b.processor * 1000);
		char line[200];
		std::snprintf(line, sizeof line, "%d,%s,%s,%d,%d,%d,%d,%.4f,%.4f,%.4f\n", round_, ways[c.way].name, district_eyes(district_.side)[std::size_t(c.eye)].name, int(c.shadows), c.width, c.height, c.frames,
			c.whole.back(), c.calling.back(), c.processor.back());
		csv_ += line;
		if (++next_ == order_.size()) {
			start_round();
			save_("batches.csv", csv_.data(), csv_.size()); // So far, should the run not come to its end.
			if (++round_ >= options_.rounds) {
				++stage_;
			}
		}
		return true;
	}
	case 2:
	case 4:
	case 6: // Each view's checks,
		make_view(stage_ / 2 - 1);
		if (check_scaling()) {
			return true;
		}
		next_ = 0;
		break;
	case 3:
	case 5:
	case 7: // and then its pictures.
		if (kind_ != AllGrid) {
			take_picture(next_);
			if (++next_ < district_eyes(district_.side).size()) {
				return true;
			}
		}
		next_ = 0;
		break;
	case 8: summarise(); break;
	default: return false;
	}
	return ++stage_ <= 8;
}

const char *DistrictRun::name_of_shown(int way)
{
	return ways[way].name;
}

void DistrictRun::prepare(int way)
{
	make_view(ways[way].kind);
	engine_.setAutomaticInstancingEnabled(ways[way].instancing);
}

bool DistrictRun::present(filament::SwapChain *to, int way, int width, int height, float scale)
{
	prepare(way);
	return view_->present(to, district_eyes(district_.side)[0].eye, shot({way, 0, true, width, height, 0, {}, {}, {}}), scale, district_exposure);
}

double DistrictRun::time_shown(int way, int width, int height, float scale)
{
	prepare(way);
	const auto part = [&](int n) { return std::max(int(std::lround(float(n) * scale)), 1); };
	return measure({way, 0, true, part(width), part(height), 0, {}, {}, {}}, 30).whole * 1000;
}

} // namespace aif
