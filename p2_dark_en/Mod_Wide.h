#pragma once

void Modifications_Wide();

bool Wide_Is_Active();
void Wide_End();
void Wide_Clear_All();
void Wide_Compose(const BYTE* hud, BYTE* to_buff, LONG to_pitch, bool in_between = false);
