# Open Races

An ASI mod for **Need for Speed: Most Wanted (2012)**, PC version 1.4.0.0 (`NFS13.exe`).

## Features

- **Every race for every car.** Every event appears on the map and in free roam for whatever car you're driving, and you can start it from either.
- **Parts stay tied to their original cars.** Parts are only awarded when an event is run in one of the cars it was originally assigned to. In any other car you still earn Speed Points, but no parts.
- **EasyDrive works as before.** The EasyDrive Races menu, part unlocks and the "NEW" badge all use each car's original event list.
- **Free-roam markers follow you.** The game only has room for 20 event markers at once. The mod fills them with the 20 events nearest you and refreshes them as you drive.
- **Events don't stack on one spot.** The game reuses one start point for events meant for different cars. When those events are all open, the mod moves each one to its own start point a short way along the road, and the nearest one is the one that starts.
- **Random opponents.** In every race, each AI racer gets a random car, and a random paint colour, from the same class as your car.
- **Most Wanted races are left alone.** All 14 of them (base game plus DLC) keep their original opponent.
- **Big races load with random opponents.** The game would otherwise also preload every race's original opponent cars, and some race intros (for example Round Trip) wait for specific original opponents and never finish loading. The mod takes care of both.

## Installation

1. Download the latest release. Unpack it and copy it into the game's root directory/
2. Use an **unmodified** `GAMELOGIC/GAMEPLAY.BNDL`. The mod opens up the event lists in memory and needs the original lists to decide who gets parts.

## Settings (`OpenRaces.ini`)

| Setting | Default | Effect |
|---|---|---|
| `Enabled` | 1 | Randomize AI opponents |
| `RandomizePaint` | 1 | Give randomized opponents a random paint colour |
| `SkipMostWantedRaces` | 1 | Leave Most Wanted races untouched |
| `AllEventsForAllCars` | 1 | Open every event to every car |
| `FixNewEventsFlag` | 1 | Base the EasyDrive "NEW" badge on the original event lists |
| `FixRaceIntro` | 1 | Point race intros that feature specific opponents at the randomized cars (needed for Round Trip) |
| `AvoidDuplicateOpponents` | 1 | Avoid giving two opponents the same car |
| `AvoidPlayerCar` | 1 | Avoid giving an opponent your own car |
| `WriteLog` | 1 | Write `OpenRaces.log` next to the ASI |
| `SpreadSharedStarts` | 1 | Give events that share a start point their own start points along the road |
| `SpreadDistance` | 15 | Distance between those start points, in metres |
| `Profile` | 0 | 1 = log how long the mod's hooks take every 10 s, 2 = also time each step of the free-roam marker builder (for troubleshooting) |

## Building

`./build.sh` builds `dist/OpenRaces.asi` with a 32-bit mingw-w64 toolchain (`i686-w64-mingw32-gcc`, or `i686-w64-mingw32-clang` from llvm-mingw). On Debian/Ubuntu, `apt install gcc-mingw-w64-i686` is enough. Set `CC` and `WINDRES` to use other tool names.

The DLL links against the normal C runtime (msvcrt) and carries a Windows version resource (`src/OpenRaces.rc`), so its file details show what it is. It only patches the game's own code in its own process: it does not read or write other processes' memory and does not scan memory.

To change which cars can be picked as opponents, or their classes, edit the table in `src/cars.h`. The classes come from the game's own `VEHICLES/VEHICLELIST.BNDL`.

## Known issues

- When a car runs an event it wasn't originally assigned to, the event card may still show "Finish 1st to unlock …" with a part name or a blank. No part is awarded in that case.

## Compatibility

The mod only works with `NFS13.exe` version 1.4.0.0. At startup it checks the bytes at every place it hooks. If anything doesn't match, it changes nothing and writes an error to the log.

# Special thanks
ThirteenAG for the [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases)

## AI disclosure

The mod was written with Claude and tested by a human.
