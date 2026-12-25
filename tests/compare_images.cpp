// How far apart two pictures are, in display values 0..1: compare_images a.png b.png [--max-rmse x [--max-mean y]]
// Prints the root mean square error, over all and a channel, and the mean difference (a - b) a channel. Exit 1 over a limit,
// 2 when unreadable.
#include <rimgui/rt/image.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

int main(int argc, char **argv)
{
	if (argc != 3 && !(argc == 5 && std::strcmp(argv[3], "--max-rmse") == 0) &&
		!(argc == 7 && std::strcmp(argv[3], "--max-rmse") == 0 && std::strcmp(argv[5], "--max-mean") == 0)) {
		std::printf("compare_images a.png b.png [--max-rmse x [--max-mean y]]\n");
		return 2;
	}
	std::string error;
	const auto a = rimgui::rt::decode_image(argv[1], &error), b = a ? rimgui::rt::decode_image(argv[2], &error) : nullptr;
	if (!a || !b || a->hdr || b->hdr) {
		std::printf("%s\n", error.c_str());
		return 2;
	}
	if (a->width != b->width || a->height != b->height || a->channels != b->channels) {
		std::printf("the pictures differ in size: %d x %d x %d and %d x %d x %d\n", a->width, a->height, a->channels, b->width, b->height, b->channels);
		return 2;
	}
	double squares = 0, channel[3]{}, sums[3]{};
	const int colours = a->channels < 3 ? 1 : 3;
	const std::size_t pixels = std::size_t(a->width) * std::size_t(a->height);
	for (std::size_t i = 0; i < pixels; ++i) {
		for (int c = 0; c < colours; ++c) {
			const std::size_t at = i * std::size_t(a->channels) + std::size_t(c);
			const double d = (double(a->bytes[at]) - double(b->bytes[at])) / 255;
			squares += d * d;
			channel[c] += d * d;
			sums[c] += d;
		}
	}
	const double rmse = std::sqrt(squares / double(pixels * std::size_t(colours)));
	std::printf("rmse %.4f (%.4f %.4f %.4f), mean difference %+.4f %+.4f %+.4f\n", rmse, std::sqrt(channel[0] / double(pixels)),
		std::sqrt(channel[1] / double(pixels)), std::sqrt(channel[2] / double(pixels)), sums[0] / double(pixels), sums[1] / double(pixels), sums[2] / double(pixels));
	const double mean = std::max({std::fabs(sums[0]), std::fabs(sums[1]), std::fabs(sums[2])}) / double(pixels);
	return (argc >= 5 && !(rmse <= std::atof(argv[4]))) || (argc == 7 && !(mean <= std::atof(argv[6]))) ? 1 : 0;
}
