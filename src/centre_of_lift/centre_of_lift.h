#pragma once
// Centre of Lift: the vehicle editor's Centre of Mass button also shows the centre of lift, a blue copy of the
// game's centre of mass marker, from the game's own air forces on blocks and wing parts (lift_math.h). The button's tooltip says so, and its
// background is sized to the new text.
namespace centre_of_lift {
// speed: m/s, angle: degrees of the nose above the flight path (settings; clamped to their ranges).
bool install(int speed, int angle);
}
