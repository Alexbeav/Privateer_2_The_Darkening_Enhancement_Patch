#pragma once

#define SAVES_MAX 50            // copies that are kept, those marked "keep" included

void Modifications_Saves();
// Copies the games in the ten slots that have no copy yet, and drops the oldest copies above SAVES_MAX.
void Saves_Keep_Copies(const wchar_t* folder);
