// How long a bake the size of a district takes: mesh_district [side in metres] [spacing] [paths a place] [paths a probe]
// [fit, 0 or 1].
// Not a test: it prints what it measured.
#include "district.h"

#include <cstdio>
#include <cstdlib>

using namespace aif::bake;

int main(int argc, char **argv)
{
	const float side = argc > 1 ? float(std::atof(argv[1])) : 300;
	Options options;
	options.probe_spacing = argc > 2 ? float(std::atof(argv[2])) : 2;
	options.samples = argc > 3 ? std::atoi(argv[3]) : 128;
	options.probe_samples = argc > 4 ? std::atoi(argv[4]) : 256;
	options.grid_fit = !(argc > 5 && std::atoi(argv[5]) == 0); // A fifth of 0: the probes as they are, to see what the fit takes.
	const Scene scene = aif::make_district(side);
	std::size_t triangles = 0;
	for (const Placement &p : scene.placements) {
		triangles += scene.meshes[std::size_t(p.mesh)].indices.size() / 3;
	}
	try {
		const Baked b = bake(scene, options);
		std::printf("%.0f m, %zu placements, %zu triangles, spacing %.2f m: %d x %d x %d = %zu probes, %.1f s, %.0f million rays, %.1f million rays a second\n", double(side),
			scene.placements.size(), triangles, double(options.probe_spacing), b.probes.nx, b.probes.ny, b.probes.nz, b.probes.probes.size(), b.seconds, double(b.rays) / 1e6,
			double(b.rays) / 1e6 / b.seconds);
		return b.finished ? 0 : 1;
	} catch (const std::exception &e) {
		std::printf("refused: %s\n", e.what());
		return 1;
	}
}
