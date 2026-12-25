#pragma once
// The baker's only tie to the program it is built into: its vectors. Here they are the lab's; elsewhere this one file is
// replaced. What it must give: vec2; vec3 of three floats and nothing else, zero when made with {}, with + - += and * by a
// float and by a vec3 (each part by its own); cross, dot, length; normalize, which gives zero for zero; pi.
#include <rimgui/rt/math.h>

namespace aif::bake {

using rimgui::rt::cross;
using rimgui::rt::dot;
using rimgui::rt::length;
using rimgui::rt::normalize;
using rimgui::rt::pi;
using rimgui::rt::vec2;
using rimgui::rt::vec3;

} // namespace aif::bake
