# The frame profiler

`-perf`, on the command line or in IblisEngine.ini, shows where each frame's time goes (`engine/platform/Profiler.cpp`,
`engine/patches/0682-profiler.patch`). It needs the SDL presenter. Without the flag nothing is timed.

Over the picture, for the last second: the game's own frames a second (25 is 1.14d's pace; more when it draws
twice in a tick), the frames shown (VSync repeats some), the longest time between two frames, how many took over 60 ms, and
the longest time each part took in one frame.

`IblisPerf.txt`, beside the exe, is written anew each run, every 5 seconds: a line for each frame over 60 ms with where its
time went, and a summary with each part's milliseconds a second and its longest in one frame. What the last 5 seconds
held is lost on exit.

| Part | What it is |
|---|---|
| server | the game's rules: monsters, missiles, drops, level building (single player and hosting) |
| network | the messages between server and client |
| client | the client's own update, animations and input, and the drawing not named below |
| world | drawing the level, its units and light |
| panels | drawing the interface |
| video | the frame's colours, HD text, upscaling and effects |
| present | handing the frame to the graphics driver: waits for the screen with VSync, and for a busy GPU |
| files | reading game files, or waiting for one being read |
| idle | waiting for the next tick, and Windows' messages; long in a slow frame, something outside the game held it up |
