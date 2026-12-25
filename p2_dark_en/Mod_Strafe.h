#pragma once
#include "input.h"

// Sliding the player's ship sideways, up and down. It does nothing unless a mod has the feature "strafe".
void Modifications_Strafe();
// A joystick or mouse button for one of the strafe actions went down or up. Returns false for any other action.
bool Strafe_Action(P2_ACTIONS action, bool is_down);
// The action halfway between two, such as up and right, for the diagonals of a hat switch. None if either is not a strafe action.
P2_ACTIONS Strafe_Between(P2_ACTIONS first, P2_ACTIONS second);
