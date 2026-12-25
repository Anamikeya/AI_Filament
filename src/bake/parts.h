#pragma once
// What the baker's own files share.
#include "bake/bake.h"

#include <functional>

namespace aif::bake {

void polynomial(vec3 d, float out[9]);

// Runs work(0) to work(count - 1) over the threads; false when cancelled.
bool parallel(int count, int threads, const std::atomic<bool> *cancel, const std::function<void(int)> &work);

inline float brightness(vec3 v)
{
	return 0.2126f * v.x + 0.7152f * v.y + 0.0722f * v.z;
}

} // namespace aif::bake
