#pragma once
// The home measured, the same on the phone and in its rehearsal on the PC: what a frame costs by daylight and by lamps, each
// way a lamp's light can be had, with and without the last steps of a frame; and what switching a lamp takes.
#include "cooked_home.h"
#include "mesh_view.h"
#include "phone_run.h"

#include <array>
#include <functional>
#include <random>
#include <string>
#include <vector>

namespace aif {

class HomeRun {
public:
	HomeRun(filament::Engine &, CookedHome, const std::function<std::vector<char>(const char *)> &file, RunOptions, PhoneRun::Log, PhoneRun::Save);
	// One piece of the work. False when all is done and written.
	bool step();

	// Afterwards, on the screen: the living room in the evening, all light from the grid. `switch_lamp` turns one on or off:
	// the next frame has it. Milliseconds it took on the calling thread.
	void show();
	double switch_lamp(HomeLamp);
	bool present(filament::SwapChain *, int width, int height, float scale = 0.6f);

private:
	struct Way;
	struct Case {
		int way = 0, eye = 0;
		bool finished = false; // With FXAA, tone mapping and scaling up to the screen's size.
		int width = 0, height = 0;
		float scale = 1;
		int frames = 0; // In a batch.
		std::vector<double> whole, calling; // Milliseconds a frame, one a round.
	};
	static const Way ways[];
	double light(const HomeLight &, bool whole_lamps); // Milliseconds.
	void use(const Way &, int lamp_shadow_map = 512);
	MeshShot shot(const Case &) const;
	Batch measure(const Case &, int frames); // Seconds a frame.
	void start_round();
	void take_pictures();
	void check_finished();
	void summarise();

	filament::Engine &engine_;
	CookedHome home_;
	bake::Scene scene_;
	RunOptions options_;
	PhoneRun::Log log_;
	PhoneRun::Save save_;
	bake::LightGrid grid_;
	std::vector<bake::Harmonics> objects_;
	MeshView view_;
	std::vector<Case> cases_;
	std::vector<std::size_t> order_;
	std::vector<double> switches_;
	std::mt19937 random_{1};
	std::string csv_ = "round,way,eye,finished,width,height,scale,frames,ms_whole,ms_calling_thread\n";
	std::array<bool, home_lamps> on_{true, true};
	int stage_ = 0, round_ = 0;
	std::size_t next_ = 0;
};

} // namespace aif
