#pragma once
// Processor time used so far, in seconds: by the thread that asks, and by all of the program's threads together. Windows
// counts it in steps of 1/64 s, so only long stretches mean something there.
namespace aif {

double thread_seconds();
double process_seconds();

} // namespace aif
