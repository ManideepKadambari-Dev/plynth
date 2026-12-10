## Changes

- A performance report for each building and each floor: triangles, draw calls, texture memory, lights and lights that cast shadows. It is on the Export page, in the Unreal Engine link section and from `plynth export performance`.
- The report counts library asset placements and kit pieces as they are placed, marking numbers it could not measure as partial.
- The game budget can limit draw calls, texture memory, lights and shadow lights. Going over a limit warns in the Game budget check. Set the limits with `plynth export budget set`.
