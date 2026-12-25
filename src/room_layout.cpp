#include "room_layout.h"

namespace aif {

using rimgui::rt::vec3;

RoomLayout room_layout()
{
	RoomLayout room;
	const auto box = [&](const char *name, vec3 lo, vec3 hi, vec3 albedo) { room.boxes.push_back({name, {lo, hi, albedo}}); };
	const vec3 white{0.75f, 0.74f, 0.70f}, wood{0.45f, 0.30f, 0.18f}, red{0.62f, 0.08f, 0.06f}, green{0.12f, 0.42f, 0.16f};
	const vec3 concrete{0.40f, 0.40f, 0.38f}, dark{0.20f, 0.13f, 0.08f};

	box("Ground", {-8, -0.4f, -9}, {9, -0.2f, 9}, concrete);
	box("Floor", {-3.2f, -0.2f, -4.2f}, {3.2f, 0, 4.2f}, wood);
	box("Ceiling", {-3.2f, 3, -4.2f}, {3.2f, 3.2f, 4.2f}, white);
	box("Left wall", {-3.2f, 0, -4.2f}, {-3, 3, 4.2f}, red);
	box("Far wall", {-3, 0, -4.2f}, {3.2f, 3, -4}, green);
	// The window's wall, towards the sun.
	box("Window wall, below", {3, 0, -4}, {3.2f, 0.8f, 4.2f}, white);
	box("Window wall, above", {3, 2.5f, -4}, {3.2f, 3, 4.2f}, white);
	box("Window wall, far", {3, 0.8f, -4}, {3.2f, 2.5f, 0.2f}, white);
	box("Window wall, near", {3, 0.8f, 2.6f}, {3.2f, 2.5f, 4.2f}, white);
	// The doorway's wall, behind the camera.
	box("Door wall, left", {-3, 0, 4}, {-0.6f, 3, 4.2f}, white);
	box("Door wall, right", {0.6f, 0, 4}, {3, 3, 4.2f}, white);
	box("Door wall, above", {-0.6f, 2.2f, 4}, {0.6f, 3, 4.2f}, white);
	// A wall across, with a gap: behind it only bounced light arrives.
	box("Partition", {-3, 0, -1.4f}, {0.8f, 3, -1.2f}, white);
	box("Crate", {-2.3f, 0, 0.2f}, {-1.4f, 0.9f, 1.1f}, dark);
	box("Table top", {0.3f, 0.72f, 1.5f}, {1.9f, 0.8f, 2.3f}, wood);
	box("Table leg 1", {0.35f, 0, 1.55f}, {0.43f, 0.72f, 1.63f}, dark);
	box("Table leg 2", {1.77f, 0, 1.55f}, {1.85f, 0.72f, 1.63f}, dark);
	box("Table leg 3", {0.35f, 0, 2.17f}, {0.43f, 0.72f, 2.25f}, dark);
	box("Table leg 4", {1.77f, 0, 2.17f}, {1.85f, 0.72f, 2.25f}, dark);
	box("Shelf", {-3, 0, -3.6f}, {-2.5f, 1.8f, -2.2f}, wood);
	box("Wall outside", {7.5f, -0.2f, -9}, {7.8f, 1.6f, 9}, white);


	const vec3 grey{0.7f, 0.7f, 0.7f};
	room.balls = {
		{"Ball in the light", {{-0.4f, 0.4f, 0.4f}, grey, 0.4f}},
		{"Ball in the back room", {{1.7f, 0.4f, -2.6f}, grey, 0.4f}},
		{"Ball outside", {{5.2f, 0.3f, 1.2f}, grey, 0.5f}},
	};
	return room;
}

} // namespace aif
