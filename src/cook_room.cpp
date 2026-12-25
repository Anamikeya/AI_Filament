// Bakes the test room and writes it as one file for the phone: cook_room out.room [--samples n]
#include "cooked_room.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>

int main(int argc, char **argv)
{
	aif::bake::Options options;
	options.samples = 1024; // The PC does this once: no reason to hurry.
	if (argc == 4 && std::strcmp(argv[2], "--samples") == 0) {
		options.samples = std::clamp(std::atoi(argv[3]), 4, 65536);
	} else if (argc != 2) {
		std::printf("cook_room out.room [--samples n]\n");
		return 2;
	}
	try {
		const aif::CookedRoom room = aif::cook(aif::room_layout(), options);
		const auto bytes = aif::to_bytes(room);
		(void)aif::from_bytes(bytes.data(), bytes.size()); // What was written can be read.
		std::ofstream out(argv[1], std::ios::binary);
		out.write(bytes.data(), std::streamsize(bytes.size()));
		if (!out.flush()) {
			std::printf("cannot write %s\n", argv[1]);
			return 1;
		}
		std::printf("%s: lightmap %d x %d, %zu probes, %zu bytes\n", argv[1], room.width, room.height, room.probes.probes.size(), bytes.size());
	} catch (const std::exception &e) {
		std::printf("%s\n", e.what());
		return 1;
	}
	return 0;
}
