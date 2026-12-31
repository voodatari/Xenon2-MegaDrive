Xenon 2 Megablast for Mega Drive - ROM builder (preview 0.2.1)
==============================================================

This program makes the ROM on your PC from YOUR copy of the game. It contains nothing from the game and no music.
The ROM it makes does contain game data: it is for you only, do not share it.

What you need
-------------
Windows 10 or 11, 64-bit, on any 64-bit processor. Nothing has to be installed.

1. The original Amiga release, PAL version (SPS 0297): the ADF of disk 1 and of disk 2, or an LHA / DMS / IPF that
   holds them. Other versions are not accepted.
2. The Megablast MP3 (Bomb the Bass): 01-Megablast.mp3 from the music folder of Xenon 2 Megablast: Enhanced Recomp.
   It is required. The builder checks that it is that recording and lines it up if it is shifted; the start and
   loop points are built in.

How to use it
-------------
1. Unzip the whole ZIP into a folder you can write to.
2. Run x2md-builder.exe. No 3D card is needed.
3. Choose your disks and the MP3, or drop them on the window.
4. Press "Build ROM". It takes about half a minute.
5. The ROM is output\Xenon2-MegaDrive.bin.

The ROM
-------
- For NTSC (60 Hz) consoles and emulators. It has not been tested on PAL.
- It takes 8 MB and uses the Sega (SSF2) mapper: the emulator or flash cartridge has to support it.
  Tested in the Genesis Plus GX emulator; earlier builds also ran in BlastEm and Picodrive. Not tested yet on real
  hardware.

If something fails
------------------
builder.log, in the program folder, has everything that happened.

From the command line
---------------------
    x2md-builder.exe --build disk1.adf disk2.adf --mp3 01-Megablast.mp3

Licence
-------
GPL-3.0-or-later. Source: https://github.com/voodatari/Xenon2-MegaDrive. Third-party programs and
code are listed in the licenses folder.

Xenon 2 Megablast is a game by The Bitmap Brothers. This is an unofficial fan project, not affiliated with them or
with the owners of the game or of the music.
