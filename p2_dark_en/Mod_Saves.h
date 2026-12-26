#pragma once

#define SAVES_MAX 50            // copies that are kept, those marked "keep" and those of games in a slot included

void Modifications_Saves();
// Copies the games in the ten slots that have no copy yet, and drops the oldest copies above SAVES_MAX. With the number of the slot
// which is about to be written over, it only makes sure that the game in it stays.
void Saves_Keep_Copies(const wchar_t* folder, int replaced = -1);
// The same for a recovery start, which deletes and renames nothing.
void Saves_Keep_Replaced(const wchar_t* folder, int slot);
