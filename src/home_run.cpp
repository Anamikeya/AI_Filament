#include "home_run.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace aif {

namespace {

constexpr int lead = 4;

double quantile(std::vector<double> v, double q)
{
	if (v.empty()) {
		return 0;
	}
	std::sort(v.begin(), v.end());
	return v[std::size_t(std::lround(q * double(v.size() - 1)))];
}

} // namespace

struct HomeRun::Way {
	const char *name;
	int moment;            // Of home_moments.
	int live = 0;          // How many lamps are drawn in real time, the ceiling's first.
	bool cone = false;     // Those as a cone downwards: one shadow map in place of six.
};

const HomeRun::Way HomeRun::ways[] = {
	{"day", 0},
	{"evening_all_baked", 3},
	{"evening_one_live_cone", 3, 1, true},
	{"evening_one_live_bulb", 3, 1},
	{"evening_two_live_bulbs", 3, 2},
};

HomeRun::HomeRun(filament::Engine &engine, CookedHome home, const std::function<std::vector<char>(const char *)> &file, RunOptions options, PhoneRun::Log log, PhoneRun::Save save)
	: engine_(engine), home_(std::move(home)), scene_(make_home()), options_(options), log_(std::move(log)), save_(std::move(save)),
	  view_(engine, scene_, (home_.light(home_moments()[0].light, true, grid_, objects_), grid_), home_.objects(scene_.placements.size()), home_sun, 1, {}, file)
{
	engine_.setAutomaticInstancingEnabled(true);
	char line[200];
	std::snprintf(line, sizeof line, "HOME %zu things, %zu with a light of their own; %zu layers of %d x %d x %d points", scene_.placements.size(), home_.layers.own.size(), home_.layers.layers.size(), grid_.nx,
		grid_.ny, grid_.nz);
	log_(line);
	const auto part = [](int n) { return std::max(int(std::lround(n * 0.6)), 1); };
	for (int w = 0; w < int(std::size(ways)); ++w) {
		for (int eye = 0; eye < 2; ++eye) {
			cases_.push_back({w, eye, false, part(options.width), part(options.height), 1, 0, {}, {}});
			cases_.push_back({w, eye, true, options.width, options.height, 0.6f, 0, {}, {}});
		}
	}
	start_round();
}

double HomeRun::light(const HomeLight &now, bool whole_lamps)
{
	const auto from = std::chrono::steady_clock::now();
	home_.light(now, whole_lamps, grid_, objects_);
	view_.set_light(grid_, objects_);
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
}

// A lamp that is live has only what bounces of its light from the grid. The layers have both lamps the same way, so one live
// lamp of two is two mixtures added up; what a frame costs does not depend on it, and only the pictures have both live.
void HomeRun::use(const Way &way, int lamp_shadow_map)
{
	const HomeLight now = home_moments()[std::size_t(way.moment)].light;
	light(now, way.live == 0);
	std::vector<LiveLamp> live;
	for (int l = 0; l < way.live; ++l) {
		LiveLamp lamp{scene_.lamps[std::size_t(l)], now.lamps[std::size_t(l)], true, lamp_shadow_map};
		if (way.cone) {
			lamp.lamp.inner = 1.0f, lamp.lamp.outer = 1.3f;
		}
		live.push_back(lamp);
	}
	view_.set_lamps(live);
}

MeshShot HomeRun::shot(const Case &c) const
{
	MeshShot s;
	s.sun = home_moments()[std::size_t(ways[c.way].moment)].light.sun.x > 0;
	s.shadow_distance = 20;
	s.shadow_map = 1024;
	s.shadow_cascades = 1;
	s.samples = 1;
	s.width = c.width;
	s.height = c.height;
	s.finished_from = c.finished ? c.scale : 0;
	return s;
}

// As DistrictRun::measure: what a batch takes to start and to end is taken off.
Batch HomeRun::measure(const Case &c, int frames)
{
	const Eye eye = home_eyes()[std::size_t(c.eye)].eye;
	const Batch few = view_.draw_batch(eye, shot(c), lead), all = view_.draw_batch(eye, shot(c), lead + frames);
	return {(all.whole - few.whole) / frames, (all.calling - few.calling) / frames, (all.processor - few.processor) / frames};
}

void HomeRun::start_round()
{
	order_.resize(cases_.size());
	for (std::size_t i = 0; i < order_.size(); ++i) {
		order_[i] = i;
	}
	std::shuffle(order_.begin(), order_.end(), random_);
	next_ = 0;
}

// Of the evening, both ways, with the lab's quality of shadows.
void HomeRun::take_pictures()
{
	for (const bool live : {false, true}) {
		use(ways[live ? 4 : 1], 1024);
		for (const HomeEye &e : home_eyes()) {
			MeshShot s;
			s.sun = false;
			s.width = 1280;
			s.height = 720;
			const Picture p = view_.take_picture(e.eye, s);
			save_(std::string(e.name) + (live ? "_live" : "_baked") + "_1280x720.rgba32f", p.rgba.data(), p.rgba.size() * sizeof(float));
		}
	}
}

// Whether the whole frames that are timed have in them what comes straight from the lamps: how bright one is with it and
// without, 0 to 1 as shown on a screen.
void HomeRun::check_finished()
{
	Case c;
	c.way = 4, c.finished = true, c.width = options_.width, c.height = options_.height, c.scale = 0.6f;
	const auto mean = [&] {
		const Picture p = view_.take_finished(home_eyes()[0].eye, shot(c));
		double sum = 0;
		for (std::size_t i = 0; i < p.rgba.size(); ++i) {
			sum += i % 4 < 3 ? double(p.rgba[i]) : 0;
		}
		return sum / double(p.rgba.size() / 4 * 3);
	};
	use(ways[c.way]);
	const double with = mean();
	view_.set_lamps({});
	const double without = mean();
	char line[200];
	std::snprintf(line, sizeof line, "CHECK whole frames: %.3f bright with two live bulbs, %.3f with only what bounces of their light", with, without);
	log_(line);
	if (!(with > without * 1.05)) {
		throw std::runtime_error("the live lamps are not in the whole frames");
	}
}

void HomeRun::summarise()
{
	for (const Case &c : cases_) {
		char line[300];
		std::snprintf(line, sizeof line, "RESULT %s %s %s %dx%d: %.2f ms a frame (middle half %.2f to %.2f); calling thread %.2f", home_eyes()[std::size_t(c.eye)].name, ways[c.way].name,
			c.finished ? "whole frame, drawn at 60% for" : "scene only,", c.width, c.height, quantile(c.whole, 0.5), quantile(c.whole, 0.25), quantile(c.whole, 0.75), quantile(c.calling, 0.5));
		log_(line);
	}
	char line[200];
	std::snprintf(line, sizeof line, "SWITCH a lamp: %.2f ms on the calling thread (at most %.2f)", quantile(switches_, 0.5), quantile(switches_, 1));
	log_(line);
}

bool HomeRun::step()
{
	switch (stage_) {
	case 0: { // How many frames make a batch.
		Case &c = cases_[order_[next_]];
		use(ways[c.way]);
		(void)measure(c, 2);
		const double ms = measure(c, 6).whole * 1000;
		c.frames = std::clamp(int(std::ceil(options_.batch_seconds * 1000 / std::max(ms, 0.01))), 10, 300);
		if (++next_ == order_.size()) {
			start_round();
			++stage_;
		}
		return true;
	}
	case 1: {
		Case &c = cases_[order_[next_]];
		use(ways[c.way]);
		const Batch b = measure(c, c.frames);
		c.whole.push_back(b.whole * 1000);
		c.calling.push_back(b.calling * 1000);
		char line[200];
		std::snprintf(line, sizeof line, "%d,%s,%s,%d,%d,%d,%.2f,%d,%.4f,%.4f\n", round_, ways[c.way].name, home_eyes()[std::size_t(c.eye)].name, int(c.finished), c.width, c.height, double(c.scale), c.frames, c.whole.back(),
			c.calling.back());
		csv_ += line;
		if (++next_ == order_.size()) {
			start_round();
			save_("batches.csv", csv_.data(), csv_.size()); // So far, should the run not come to its end.
			stage_ += ++round_ >= options_.rounds;
		}
		return true;
	}
	case 2: { // Whether twice the frames take twice the time: if not, some are skipped.
		const Case &c = cases_[3 + 2 * next_]; // The whole frames, of the store room and the living room in turn.
		use(ways[c.way]);
		std::vector<double> ratios;
		for (int i = 0; i < 3; ++i) {
			const double one = measure(c, c.frames).whole;
			ratios.push_back(measure(c, c.frames * 2).whole * 2 / one);
		}
		char line[200];
		std::snprintf(line, sizeof line, "CHECK %s: twice the frames take %.2f times as long (2 is right)", ways[c.way].name, quantile(ratios, 0.5));
		log_(line);
		if (++next_ < 3) {
			return true;
		}
		show();
		for (int i = 0; i < 20; ++i) {
			switches_.push_back(switch_lamp(HomeLamp(i % home_lamps)));
			engine_.flushAndWait();
		}
		break;
	}
	case 3:
		take_pictures();
		check_finished();
		break;
	case 4:
		summarise();
		show();
		break;
	default: return false;
	}
	return ++stage_ <= 4;
}

void HomeRun::show()
{
	on_ = {true, true};
	view_.set_lamps({});
	light(home_moments()[3].light, true);
}

double HomeRun::switch_lamp(HomeLamp lamp)
{
	on_[lamp] = !on_[lamp];
	HomeLight now = home_moments()[3].light;
	for (std::size_t l = 0; l < std::size_t(home_lamps); ++l) {
		if (!on_[l]) {
			now.lamps[l] = {};
		}
	}
	return light(now, true);
}

bool HomeRun::present(filament::SwapChain *to, int width, int height, float scale)
{
	Case c;
	c.way = 1, c.width = width, c.height = height;
	return view_.present(to, home_eyes()[0].eye, shot(c), scale, home_exposure);
}

} // namespace aif
