# Mission layouts

`missions.py` reads the mission files of Privateer 2: The Darkening and writes every mission as plain text: the ships and where they start, what they do, who they follow or attack, what wins or loses the part, the rewards, and the story flags it sets.

It needs Python 3 and the Windows game, English version. It only reads the game folder. Give it the folder that holds `DARK.EXE`:

```
python missions.py "C:\Games\Privateer 2" layouts.txt
```

Leave out the file name to print to the screen. It reads `DARK.EXE`, `GAMEFLOW.IFF` and the `MISSION?.IFF` files: 145 missions in 588 parts. The output is not included here because it comes from the game's own data.

## What the output means

- Positions are nav map units from the nav point. One unit is 16 units of space in flight.
- `#3` is the third ship placed in that part. `leader` and `target` point to another ship or the player.
- A trigger is an invisible marker. It waits for an event or a delay, and it can release a ship.
- A part is won when its points reach the total needed. It is lost when they fall below zero, or when the jumps or the time run out.
- Delays and time limits are in game frames.

The notes at the top of `missions.py` list every command in the format. The meanings come from reading `DARK.EXE`. A question mark there means the meaning is likely but not proven. Ship behaviours have short names where their programs in `SPACE.IFF` were read, and a number otherwise.

The tool does not write mission files.
