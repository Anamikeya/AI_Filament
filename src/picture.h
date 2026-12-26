#pragma once
// A picture as numbers, and how the lab shows one: exposure, the ACES curve and sRGB's gamma (rimgui_tonemap.frag).
#include <algorithm>
#include <cmath>
#include <vector>

namespace aif {

// Linear colours, bottom row first, four floats a pixel; alpha is 0 where the sky shows.
struct Picture {
	int width = 0, height = 0;
	std::vector<float> rgba;
};

// One channel of an exposed linear colour as it is shown, 0 to 1.
inline float shown(float exposed)
{
	const float l = std::max(exposed, 0.0f);
	const float t = std::clamp((l * (2.51f * l + 0.03f)) / (l * (2.43f * l + 0.59f) + 0.14f), 0.0f, 1.0f);
	return std::clamp(t <= 0.0031308f ? t * 12.92f : 1.055f * std::pow(t, 1 / 2.4f) - 0.055f, 0.0f, 1.0f);
}

} // namespace aif
