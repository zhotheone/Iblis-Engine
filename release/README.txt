Iblis Engine @VERSION@
==================

A source port of Diablo II: Lord of Destruction 1.14d for modern systems, and a moddable engine built on it.
It plays like 1.14d, and adds only what a modern port needs: higher resolutions and widescreen with the
interface kept at its size, automatic gold pickup and controller play (each an option, off unless you turn it
on), Crossroads servers in place of Battle.net, and mods. Everything else, 1.14d's bugs included, stays as it is.

This is an early release: expect rough edges, and please report what you find.


What you need
-------------
Your own copy of Diablo II: Lord of Destruction, patched to 1.14d (any retail or digital copy). Iblis Engine
ships none of the game's files: it plays from yours. It needs these ten from your Diablo II folder:
    d2data.mpq   d2exp.mpq    d2sfx.mpq     d2speech.mpq  Patch_D2.mpq
    d2char.mpq   d2music.mpq  d2xmusic.mpq  d2xtalk.mpq   d2xvideo.mpq
d2video.mpq (the original game's cinematics) is used when it's there.


Windows (64-bit)
----------------
1. Put IblisEngine64.exe in your Diablo II folder (the one with Game.exe and d2data.mpq).
2. Start IblisEngine64.exe. Your Game.exe is not changed, and your characters are the same ones.
If it can't find the game's files, it says which ones are missing and where it looked.


Linux (64-bit)
--------------
1. Copy the .mpq files listed above from a Diablo II install into a folder (d2video.mpq too, if you have it), and put iblis-engine there.
   Letter case in the file names doesn't matter.
2. Start it from that folder:  ./iblis-engine
Saves are kept in ~/.local/share/IblisEngine/Diablo II/. It needs glibc 2.38 and GCC 12's libstdc++ or newer:
Ubuntu 24.04, Debian 13, Fedora 39 or later. SDL is built in, so nothing else needs installing. It plays with Windows players over TCP/IP and on Crossroads servers.
Not on Linux yet: the cinematics (skipped), 3D sound and EAX.


Settings
--------
With no settings it starts fullscreen at your desktop's resolution, with the interface scaled to fill the
screen. IblisEngine.ini, beside the program, holds start flags, one or more per line (# starts a comment);
the game's own flags work there too. Some of them:
    -w            a window instead of fullscreen
    -ns           no sound
    -autogold     gold picked up by walking over it
    -controller   play with a gamepad (any SDL knows: Xbox, PlayStation, Switch Pro, Steam)
The resolution is chosen in the game's Video Options (Resolution), and kept for the next start.



Keeping everything in one folder
--------------------------------
Make a folder called Save beside the program: characters, options and logs are then kept in it, and the whole
game folder can be moved to another computer. To bring your characters along, copy what is in your old save
folder (Saved Games\Diablo II on Windows) into Save.


Mods
----
Put a mod in a folder called Mods beside the program: one file, Mods\<id>.zip, or a folder Mods\<id>\.
Choose them with Mods on the main menu. Each set of mods has its own characters, kept apart from your
ordinary ones. Mods with native code (such as Iblis: The Darkening) ship Windows libraries only so far,
so on Linux they don't load yet.


Playing online
--------------
Crossroads on the main menu: add a server by its address, then join its lobby, chat and games. Other
Multiplayer has TCP/IP games, which also work with players on stock 1.14d. There is no Battle.net.


If something goes wrong
-----------------------
If the game stops with a message, IblisCrash.txt beside the program says where. Please send it with what
you were doing.


Licence
-------
Iblis Engine is free software under the GNU General Public License, version 3 (LICENSE). Parts are adapted
from Iblis Codex (MIT), D2MOO by ThePhrozenKeep (MIT), zlib and SDL (their notices are included).
Diablo II and its data belong to Blizzard Entertainment. This project is not affiliated with or endorsed by
Blizzard.

Source: https://github.com/CaptainLegbreak/Iblis-Engine (tag v@VERSION@, commit @COMMIT@).
