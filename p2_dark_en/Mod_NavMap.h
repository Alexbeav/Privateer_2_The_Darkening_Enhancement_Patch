#pragma once

// Shows the new navigation map if a mod has switched it on. Returns FALSE if the original should be shown.
BOOL __cdecl NavMap_Show(BYTE* space);
// Takes keys and mouse buttons while the new map is open. Called by the window's own thread.
bool NavMap_Window_Message(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
