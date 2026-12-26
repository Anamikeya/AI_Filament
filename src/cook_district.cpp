// Bakes the district and writes it as one file for the phone:
//   cook_district out.district [--side metres] [--rings n] [--places n] [--probes n]
// The small balls have fewer triangles than the PC's (80 against 528), as a phone's game would give them.
#include "cooked_district.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>

int main(int argc, char **argv)
{
	aif::bake::Options options;
	options.probe_spacing = 2;
	options.object_size = 1;
	options.samples = 144;
	options.probe_samples = 576;
	float side = 90;
	int rings = 5;
	bool good = argc >= 2 && argc % 2 == 0;
	for (int i = 2; good && i + 1 < argc; i += 2) {
		if (std::strcmp(argv[i], "--side") == 0) {
			side = float(std::atof(argv[i + 1]));
		} else if (std::strcmp(argv[i], "--rings") == 0) {
			rings = std::atoi(argv[i + 1]);
		} else if (std::strcmp(argv[i], "--places") == 0) {
			options.samples = std::atoi(argv[i + 1]);
		} else if (std::strcmp(argv[i], "--probes") == 0) {
			options.probe_samples = std::atoi(argv[i + 1]);
		} else {
			good = false;
		}
	}
	if (!good || !(side >= 60 && side <= 1000) || rings < 2 || rings > 100 || options.samples < 4 || options.probe_samples < 1) {
		std::printf("cook_district out.district [--side metres, 60 to 1000] [--rings n] [--places n] [--probes n]\n");
		return 2;
	}
	try {
		const auto bytes = aif::to_bytes(aif::cook_district(side, rings, options));
		const aif::CookedDistrict d = aif::district_from_bytes(bytes.data(), bytes.size()); // What was written can be read.
		std::ofstream out(argv[1], std::ios::binary);
		out.write(bytes.data(), std::streamsize(bytes.size()));
		if (!out.flush()) {
			std::printf("cannot write %s\n", argv[1]);
			return 1;
		}
		std::printf("%s: %zu things, a grid of %d x %d x %d, %zu bytes\n", argv[1], d.objects.size(), d.grid.nx, d.grid.ny, d.grid.nz, bytes.size());
	} catch (const std::exception &e) {
		std::printf("%s\n", e.what());
		return 1;
	}
	return 0;
}
