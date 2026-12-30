PS2-IRX-ME: PLAY WITH MODS ON A PS2
===================================

Persona 3 FES (US, SLUS-21621) and Ratchet & Clank (US, SCUS-97199)

You need a PS2 that starts homebrew, wLaunchELF, and a USB drive (MBR; exFAT, or
FAT32 without files over 4 GB) or the PS2's internal hard disk.


SET IT UP

1. Copy the output of your mod manager to the drive, at the top or into a folder.
   Without one, put the mods into mods/p3fes or mods/rac1 yourself, the same way as
   next to the game for PCSX2, with the folder irxme and its plugins.txt.

2. Copy everything in here to the same place and replace what is there. It has to
   be together:

       irxme.elf    irxme.cfg    neutrino    mods

   Hard disk: into a normal partition such as +OPL.

3. A game as an ISO file goes next to irxme.elf, with this name:

       p3fes.iso    rac1.iso

   On another drive than irxme.elf, the ISO goes to the top of that drive, and mods
   into the folder mods there. A game that is installed on the hard disk is found by
   itself, whatever its title is.

4. Start irxme.elf in wLaunchELF.

       Up, Down     choose a game          X        start it
       Square       its settings           O        back to the PS2 menu

   The settings say where the game is (disc, USB, hard disk ...), where its mods
   are, and whether it shows for 5 seconds which mods were loaded. They are kept in
   irxme.cfg.


GOOD TO KNOW

overlay.vfs in the mods folder is where mods save something, such as the dialogue
log. Keep it when you update. Without it, mods can only read.
If the game itself doesn't start, set its mods to "No mods" and try it alone.
Movies can stutter over USB. That is normal, also without mods.
Back up your memory card before you play with mods.
