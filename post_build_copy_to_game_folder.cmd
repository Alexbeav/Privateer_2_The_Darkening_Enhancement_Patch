@echo off
rem Copies the new DLL to the game when P2_GAME_FOLDER names the folder of DARK.EXE. Without it nothing is copied.
if not defined P2_GAME_FOLDER exit /b 0
if not exist "%P2_GAME_FOLDER%\DARK.EXE" echo P2_GAME_FOLDER: no DARK.EXE in "%P2_GAME_FOLDER%" & exit /b 1
copy /y %1 "%P2_GAME_FOLDER%\p2den.dll"
