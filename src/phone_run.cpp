#include "phone_run.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace aif {

namespace {

constexpr int tiny_width = 32, tiny_height = 18;

std::string format(const char *pattern, ...)
{
	char line[512];
	va_list args;
	va_start(args, pattern);
	std::vsnprintf(line, sizeof line, pattern, args);
	va_end(args);
	return line;
}

// The value a part `q` of the way through the sorted numbers.
double quantile(std::vector<double> v, double q)
{
	if (v.empty()) {
		return 0;
	}
	std::sort(v.begin(), v.end());
	const double at = q * double(v.size() - 1);
	const auto low = std::size_t(at);
	const std::size_t high = std::min(low + 1, v.size() - 1);
	return v[low] + (v[high] - v[low]) * (at - double(low));
}

} // namespace

PhoneRun::PhoneRun(RoomView &view, RunOptions options, Log log, Save save)
	: view_(view), options_(options), log_(std::move(log)), save_(std::move(save))
{
	const auto part = [](int n) { return std::max(int(std::lround(n * 0.6)), 1); };
	for (const auto &[width, height] : {std::pair{part(options.width), part(options.height)}, std::pair{options.width, options.height},
			 std::pair{tiny_width, tiny_height}}) {
		for (const bool shadows : {true, false}) {
			for (int l = 0; l < look_count; ++l) {
				cases_.push_back({Look(l), shadows, width, height, 0, {}});
			}
		}
	}
}

double PhoneRun::measure(const Case &c, int draws)
{
	Shadows shadows;
	shadows.on = c.shadows;
	return view_.draw_offscreen(c.look, shadows, c.width, c.height, draws) * 1000 / draws;
}

// How many pictures make a batch; also compiles the shaders and wakes the phone up before anything counts.
void PhoneRun::calibrate(std::size_t i)
{
	Case &c = cases_[i];
	(void)measure(c, 2);
	const double ms = measure(c, 8);
	c.draws = std::clamp(int(std::ceil(options_.batch_seconds * 1000 / std::max(ms, 0.01))), 4, 400);
}

std::vector<PhoneRun::Case>::const_iterator PhoneRun::base_of(const Case &c) const
{
	return std::find_if(cases_.begin(), cases_.end(), [&](const Case &o) { return o.look == Look::EngineLight && o.alike(c); });
}

// Whether twice the pictures take twice the time: if not, the graphics card is skipping some, and nothing here means much.
// One measurement a call; false after the last.
bool PhoneRun::check_scaling()
{
	const Case &c = cases_[next_];
	if (c.look != Look::Nothing && c.width != tiny_width) {
		const double one = measure(c, c.draws) * c.draws, two = measure(c, c.draws * 2) * c.draws * 2;
		ratios_.push_back(two / one);
		if (ratios_.size() < 5) {
			return true;
		}
		log_(format("CHECK %dx%d %s %s: twice the pictures take %.2f times as long (2 is right)", c.width, c.height, c.shadows ? "shadows" : "no_shadows",
			name_of(c.look), quantile(ratios_, 0.5)));
		ratios_.clear();
	}
	return ++next_ < cases_.size();
}

bool PhoneRun::take_picture()
{
	const Look look = Look(next_);
	if (look != Look::Nothing) {
		const Picture p = view_.take_picture(look, 1280, 720);
		save_(std::string(name_of(look)) + "_1280x720.rgba32f", p.rgba.data(), p.rgba.size() * sizeof(float));
	}
	return ++next_ < std::size_t(look_count);
}

// The processor's part of baked light: finding the light round a thing that moves.
void PhoneRun::time_probes()
{
	const CookedRoom &room = view_.room();
	constexpr int times = 1000;
	float sum = 0;
	const auto pass = [&] {
		const auto from = std::chrono::steady_clock::now();
		for (int i = 0; i < times; ++i) {
			const float t = float(i) / times;
			const bake::Probe p = room.probes.sample(room.room, {-2.0f + 4.5f * t, 0.5f + t, 0.5f + 2.5f * t});
			sum += p.sky[0].x + p.sun[0].y;
		}
		return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - from).count() / times;
	};
	// First until the processor has come up to speed.
	for (const auto from = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - from < std::chrono::milliseconds(300);) {
		(void)pass();
	}
	std::vector<double> us;
	for (int i = 0; i < 15; ++i) {
		us.push_back(pass());
	}
	log_(format("PROBES %.2f microseconds of processor time for each moving thing (middle half %.2f to %.2f; check sum %.0f)", quantile(us, 0.5),
		quantile(us, 0.25), quantile(us, 0.75), double(sum)));
}

void PhoneRun::summarise()
{
	for (const Case &c : cases_) {
		const auto base = base_of(c);
		std::vector<double> more;
		for (std::size_t i = 0; i < c.milliseconds.size(); ++i) {
			more.push_back(c.milliseconds[i] - base->milliseconds[i]);
		}
		const std::size_t half = c.milliseconds.size() / 2;
		const std::vector<double> early(c.milliseconds.begin(), c.milliseconds.begin() + std::ptrdiff_t(half)), late(c.milliseconds.begin() + std::ptrdiff_t(half), c.milliseconds.end());
		log_(format("RESULT %dx%d %s %s: %.3f ms (middle half %.3f to %.3f; first half of the run %.3f, second %.3f); against the engine's light %+.3f ms (%+.3f to %+.3f)",
			c.width, c.height, c.shadows ? "shadows" : "no_shadows", name_of(c.look), quantile(c.milliseconds, 0.5), quantile(c.milliseconds, 0.25),
			quantile(c.milliseconds, 0.75), quantile(early, 0.5), quantile(late, 0.5), quantile(more, 0.5), quantile(more, 0.25), quantile(more, 0.75)));
	}
	save_(results_file, csv_.data(), csv_.size());
}

bool PhoneRun::step()
{
	switch (stage_) {
	case 0: // Twice over the cases: the first time may still be at a low clock.
		calibrate(next_ % cases_.size());
		if (++next_ == cases_.size() * 2) {
			// The same number of pictures for cases that are compared.
			for (Case &c : cases_) {
				c.draws = base_of(c)->draws;
			}
			next_ = 0;
			++stage_;
		}
		return true;
	case 1: {
		if (next_ == 0) {
			order_.resize(cases_.size());
			for (std::size_t i = 0; i < order_.size(); ++i) {
				order_[i] = i;
			}
			std::shuffle(order_.begin(), order_.end(), random_);
		}
		Case &c = cases_[order_[next_]];
		c.milliseconds.push_back(measure(c, c.draws));
		csv_ += format("%d,%s,%d,%d,%d,%d,%.4f\n", round_, name_of(c.look), int(c.shadows), c.width, c.height, c.draws, c.milliseconds.back());
		if (++next_ == order_.size()) {
			next_ = 0;
			if (++round_ >= options_.rounds) {
				++stage_;
			}
		}
		return true;
	}
	case 2:
		if (check_scaling()) {
			return true;
		}
		next_ = 0;
		break;
	case 3: time_probes(); break;
	case 4:
		if (take_picture()) {
			return true;
		}
		break;
	case 5: summarise(); break;
	default: return false;
	}
	return ++stage_ <= 5;
}

} // namespace aif
