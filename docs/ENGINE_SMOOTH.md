# Smooth motion

The game steps its world 25 times a second. With smooth motion, on by default under the SDL renderer, it is drawn as
often as the screen shows it, and everything that walks or flies, and the view that follows the player, is where it
should be at that moment (`engine/platform/Smooth.cpp`, `engine/patches/0692-smooth-motion.patch`).

| Motion | What is shown |
|---|---|
| Predicted (default) | A unit is led along its path, as far as it goes in a step: it is where the game has it, not a step late. A change the game makes in between (a blow, a new order) is caught up with over a step. |
| Smooth | A unit on its way to where the last step put it: up to 40 ms late, and never led wrong |
| Off | 1.14d's 25 frames |

**Frame rate** is the screen's own, 60, 120 or unlimited. With VSync and Screen each refresh gets one frame. Without
VSync a timer keeps the rate.

What stays as it was: the steps, so speeds, attack and cast rates, AI and everything a server sees. Positions are
changed only while the client draws, and only for the thread that draws. Weather, lightning and the screen's shake
change with the steps. A sprite has only the frames it was drawn with, so its own animation stays at its rate. The
counters by which a slow machine skips frames see only the game's own frames, and one that needs 30 ms to draw a frame
gets none in between.

The game ends a step on each corner of a path and loses what was left of the step; the prediction does the same, or it
would be thrown forward at a corner and pulled back.

Checked: `tests/smooth_test.cpp` (a path with corners, steps noticed late, both modes, 60 and 144 Hz, the pacing); all
15 replay cases give the same output as without the patch on Linux; in play at 144 Hz, a walk recorded frame by frame.
