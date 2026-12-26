#pragma once
// The district measured, the same on the phone and in its rehearsal on the PC: what a frame costs with its small things lit
// from the grid, from the table of their own lights, or by a material instance each, or with one ambient light for all.
#include "cooked_district.h"
#include "mesh_view.h"
#include "phone_run.h"

#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace aif {

// Frames are timed in batches, as PhoneRun's. One MeshView is there at a time, as a game would have only one: a round makes
// each of the three kinds once, in a new order, and measures its cases in a new order.
class DistrictRun {
public:
	DistrictRun(filament::Engine &, CookedDistrict, const std::function<std::vector<char>(const char *)> &file, RunOptions, PhoneRun::Log, PhoneRun::Save);
	~DistrictRun();
	// One piece of the work. False when all is done and written.
	bool step();
	// Whether the table gave every thing the light its own material instance does; known when step is through.
	bool table_agrees() const { return agrees_; }

	// The ways that are shown on the screen afterwards. `prepare` may take a second or so; `present` is one frame of the
	// street, at 60% size, as MeshView::present.
	static constexpr int shown_ways = 4;
	static const char *name_of_shown(int);
	void prepare(int shown);
	bool present(filament::SwapChain *, int shown, int width, int height, float scale = 0.6f);
	// Milliseconds that the scene of what `present` shows takes, off screen and as fast as the phone can: whether a long time
	// on the screen has slowed it down, also where the display's rate hides that. Without FXAA, tone mapping and scaling up to
	// the window, so it is less than a whole frame on the screen. Takes about a third of a second on a phone.
	double time_shown(int shown, int width, int height, float scale = 0.6f);

private:
	struct Way;
	struct Case {
		int way = 0, eye = 0;
		bool shadows = true;
		int width = 0, height = 0;
		int frames = 0; // In a batch.
		std::vector<double> whole, calling, processor; // Milliseconds a frame, one a round.
	};
	static const Way ways[];
	void make_view(int kind);
	MeshShot shot(const Case &) const;
	Batch measure(const Case &, int frames); // Seconds a frame.
	void start_round();
	bool check_scaling();
	void take_picture(std::size_t eye);
	void summarise();

	filament::Engine &engine_;
	CookedDistrict district_;
	bake::Scene scene_;
	std::function<std::vector<char>(const char *)> file_;
	RunOptions options_;
	PhoneRun::Log log_;
	PhoneRun::Save save_;
	std::unique_ptr<MeshView> view_;
	int kind_ = -1;
	std::vector<Case> cases_;
	std::vector<std::size_t> order_;
	std::vector<double> ratios_;
	std::vector<std::vector<float>> pictures_; // The table's, to hold the others against.
	std::mt19937 random_{1};
	std::string csv_ = "round,way,eye,shadows,width,height,frames,ms_whole,ms_calling_thread,ms_processor\n";
	bool agrees_ = true;
	int stage_ = 0, round_ = 0;
	std::size_t next_ = 0;
};

} // namespace aif
