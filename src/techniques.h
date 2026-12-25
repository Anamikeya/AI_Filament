#pragma once
// The techniques this repository is for:
//   Filament, baked light         the sun in real time, all other light from a lightmap and probes baked on the CPU
//   Filament, one ambient light   the same room as the engine lights it today
//   Path-traced reference         what both are trying to look like
#include <rimgui/rt/lab.h>

namespace aif {

// Switches besides the lab's own, for scripted comparisons: --bounced-only (no direct sun), --ambient-level <x | r,g,b> (the
// one ambient light's), --samples <n> (paths a texel), --probe-spacing <m>, --no-smooth.
// They count as changes made in the panel: a run that saves its settings (not one with --no-settings) saves them too.
void add_techniques(rimgui::rt::Lab &lab, int argc, char **argv);

} // namespace aif
