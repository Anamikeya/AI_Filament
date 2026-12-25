#pragma once
// The measuring itself, the same on the phone and in its rehearsal on the PC: how long one picture takes in each kind of
// lighting, and what the pictures look like.
#include "room_view.h"

#include <functional>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace aif {

struct RunOptions {
	int width = 1640, height = 720; // The screen's; measured at this size and at 60% of it, which the engine's games use.
	int rounds = 30;
	// Besides those sizes, a tiny one: nearly no pixels, so what is left is the processor's work and other fixed costs.
	double batch_seconds = 0.12; // Pictures are drawn in batches about this long, so that starting and waiting do not count.
};

// Timing one picture alone is unreliable (Filament does not trust this phone's timer queries), so batches are timed from an
// idle graphics card to an idle one. Every round measures each case once, in a new order, so that a phone that warms up
// and slows down does so for all of them alike; cases are compared within their round.
class PhoneRun {
public:
	using Log = std::function<void(const std::string &)>;
	using Save = std::function<void(const std::string &name, const void *data, std::size_t size)>;
	PhoneRun(RoomView &view, RunOptions options, Log log, Save save);
	// One piece of the work, around half a second long at most. False when all is done and written.
	bool step();
	// Every batch, as comma-separated lines.
	static constexpr const char *results_file = "batches.csv";

private:
	struct Case {
		Look look;
		bool shadows;
		int width, height;
		int draws = 0; // In a batch.
		std::vector<double> milliseconds; // A picture, one a round.
		bool alike(const Case &o) const { return shadows == o.shadows && width == o.width && height == o.height; }
	};
	double measure(const Case &c, int draws);
	void calibrate(std::size_t i);
	std::vector<Case>::const_iterator base_of(const Case &c) const;
	bool check_scaling();
	bool take_picture();
	void time_probes();
	void summarise();

	RoomView &view_;
	RunOptions options_;
	Log log_;
	Save save_;
	std::vector<Case> cases_;
	std::vector<std::size_t> order_;
	std::mt19937 random_{1};
	std::string csv_ = "round,look,shadows,width,height,draws,ms_a_picture\n";
	std::vector<double> ratios_;
	int stage_ = 0, round_ = 0;
	std::size_t next_ = 0;
};

} // namespace aif
