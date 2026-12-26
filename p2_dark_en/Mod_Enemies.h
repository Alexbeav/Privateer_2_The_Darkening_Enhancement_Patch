#pragma once

// How many ships turn up by chance, and whether the player's wealth makes enemies tougher.
void Modifications_Enemies();

// Writes who turns up near the player to p2_flight.log. Update is called 30 times a second, New_Flight at each start.
void Contacts_New_Flight();
void Contacts_Update(const BYTE* space);

// The game's own rule for "nearest hostile": the five clans always, the military while they are after the player.
#define MILITARY_AFTER_PLAYER 0x542288
inline bool Is_Ship(const BYTE* record) {
    const int type = *(const short*)(record + 0x11E8);
    return type > 0 && type < 0x100 && ((const BYTE*)0x4C6918)[type * 0x48];
}
inline bool Is_Hostile(const BYTE* record) {
    const int side = *(const short*)(record + 0x12DC);
    return Is_Ship(record) && (side > 3 || (side == 3 && *(const int*)MILITARY_AFTER_PLAYER > 0));
}
