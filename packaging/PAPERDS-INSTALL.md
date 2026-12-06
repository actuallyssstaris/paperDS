# paperDS — install

Everything is inside a folder named `.adds`. The leading dot makes it hidden,
so if the archive looks empty in your file manager, that is normal.

## Requirements

- A Kobo with a Cortex-A53 (Clara Colour, Clara BW, Libra Colour).
- NickelMenu installed.

## Install

1. Plug the Kobo in over USB.
2. Extract this whole archive to the root of the Kobo drive (the folder that
   holds `.kobo`). It creates `.adds/paperds/` and the NickelMenu entry in
   `.adds/nm/paperds`.

       unzip paperds-*.zip -d /run/media/you/KOBOeReader     # Linux
       unzip paperds-*.zip -d /Volumes/KOBOeReader           # macOS

   On Windows: right-click the zip, "Extract All", pick the Kobo drive.
3. Copy your own `.nds` dumps into `.adds/paperds/roms/`.
   Optional: if you have dumped your own DS BIOS, copy `bios7.bin` and
   `bios9.bin` into `.adds/paperds/`. paperDS uses them when they are there,
   which helps the few games that check the BIOS. It runs fine without them,
   and `firmware.bin` isn't needed.
4. Eject. After the Kobo restarts its home screen, open NickelMenu and tap
   **paperDS**.

The power button quits back to the Kobo home screen. A log of the last session
is written to `.adds/paperds/paperds.log`.

## Updating

With the Kobo's wifi on, open NickelMenu and tap **paperDS update**. If a
newer release is out, it downloads in the background; tap the entry again to
see progress. Your `paperds.ini` is kept (the new default is saved beside it as
`paperds.ini.new`), and saves, ROMs and BIOS files are never touched. The
download is checked against the release's checksum before anything is
replaced.

You can delete this file after installing.

## DS options (in-game MENU)

- **SCREENS**: both screens, top only or bottom only. One screen is drawn
  larger.
- **COLOUR**: off, top, bottom or both. A screen that stops moving (a menu,
  the C-Gear, a map) is redrawn in colour after about half a second. It goes
  back to black and white as soon as it moves again. Colour needs a colour
  Kobo, and switching it on in-game takes effect the next time you start
  paperDS.
- **ONLINE**: Nintendo WFC through a revival service. Tap the row to cycle
  OFF → ALTWFC → WIIMMFI (KAERU). The Kobo's own wifi must be connected.
  The DS's connection settings already point at paperDS, so in the game
  just choose Nintendo WFC and connect. AltWFC is the default because a
  full Mario Kart DS login has been tested against it. Any other server
  goes in `wfc_dns` in `.adds/paperds/paperds.ini`. Your DS identity
  (friend code) is kept in `paperds-wfc.bin` and `paperds-mac.bin` in the
  save folder. Back those up, because deleting them gives you a new friend
  code. Online costs some speed, so leave it off when you're not playing
  online.
- **COLOUR speed**: `color_waveform = fast` (default, no flash) or `clean`
  (truer colour, flashes, slower). `color_hold_ms` sets how long a screen
  must be still before it turns colour. When only part of a screen changes,
  only that part is redrawn in colour.
