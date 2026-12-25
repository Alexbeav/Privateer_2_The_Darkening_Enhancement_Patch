#pragma once
#include <windows.h>

// Courses which use the system jumps.
void Modifications_Route();
// The game's route table, or the one with system jumps when that is on: [from * 226 + to] = next point.
const BYTE* Route_Table();
