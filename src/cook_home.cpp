// Bakes the home and writes it as one file for the phone: cook_home out.home [--spacing metres] [--places n] [--probes n]
#include "cooked_home.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>

int main(int argc, char **argv)
{
	aif::bake::Options options = aif::home_options();
	bool good = argc >= 2 && argc % 2 == 0;
	for (int i = 2; good && i + 1 < argc; i += 2) {
		if (std::strcmp(argv[i], "--spacing") == 0) {
			options.probe_spacing = float(std::atof(argv[i + 1]));
		} else if (std::strcmp(argv[i], "--places") == 0) {
			options.samples = std::atoi(argv[i + 1]);
		} else if (std::strcmp(argv[i], "--probes") == 0) {
			options.probe_samples = std::atoi(argv[i + 1]);
		} else {
			good = false;
		}
	}
	if (!good || !(options.probe_spacing >= 0.1f) || options.samples < 4 || options.probe_samples < 1) {
		std::printf("cook_home out.home [--spacing metres, 0.1 or more] [--places n] [--probes n]\n");
		return 2;
	}
	try {
		const auto bytes = aif::to_bytes(aif::cook_home(options));
		const aif::CookedHome home = aif::home_from_bytes(bytes.data(), bytes.size()); // What was written can be read.
		std::ofstream out(argv[1], std::ios::binary);
		out.write(bytes.data(), std::streamsize(bytes.size()));
		if (!out.flush()) {
			std::printf("cannot write %s\n", argv[1]);
			return 1;
		}
		const aif::bake::LightGrid &g = home.layers.shape;
		std::printf("%s: %zu layers of %d x %d x %d, %zu things with a light of their own, %zu bytes\n", argv[1], home.layers.layers.size(), g.nx, g.ny, g.nz, home.layers.own.size(), bytes.size());
	} catch (const std::exception &e) {
		std::printf("%s\n", e.what());
		return 1;
	}
	return 0;
}
