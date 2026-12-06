<!-- THE BODY OF THE NEXT GITHUB RELEASE. .github/workflows/release.yml passes
     this file to `gh release create --notes-file`, so whatever is here is what
     a downloader reads.

     REWRITE THE TOP HALF BEFORE YOU TAG. It is about ONE release and goes stale
     the moment that release ships; the "Installing" half below is boilerplate
     and can be left alone. The workflow's `check` job REFUSES to build a tag
     whose version this file does not mention, which is what stops the last
     release's notes going out attached to this one's archive -- the same class
     of mistake the tag-versus-VERSION gate already covers.

     Markdown, rendered by GitHub. This comment does not show. -->

**paperDS 0.1.1** — first release. Nintendo DS on a Kobo Clara Colour, in black and white.

## What's in it

- `.nds` runs on desmume2015 with its ARM JIT. Frameskip, threaded rendering and audio mixing off are tuned for the Clara's two Cortex-A53 cores.
- Both DS screens are stacked on the panel. The lower one is a touchscreen: tap the game picture to use the stylus.
- **MENU → SCREENS** switches between BOTH, TOP ONLY and BOTTOM ONLY. A single screen is drawn larger. The choice is saved per device.
- **MENU → COLOUR** (colour Kobos): pick the top screen, the bottom screen or both. Once that screen stops moving (a menu, the C-Gear, Mario Kart's map) it is redrawn in colour, and it goes back to fast black and white as soon as it moves.
- **MENU → ONLINE**: Nintendo WFC through a revival service. The row cycles OFF → ALTWFC → WIIMMFI (KAERU), and any other server goes in `wfc_dns`. A small NAT built into paperDS handles the DS's networking, so it needs no root and no extra libraries. Mario Kart DS logs in to AltWFC (tested). Each Kobo gets its own DS MAC address and keeps its WFC ID, so your friend code stays the same between sessions. Off by default because wifi emulation costs speed.
- Fixed a desmume bug that corrupted the last byte of every odd-length wifi packet. It broke DNS, among other things.
- Your own `bios7.bin` + `bios9.bin` in `.adds/paperds/` are picked up when present. Not required, and none ship.
- With both DS screens shown, each one refreshes on its own, so a change on one screen no longer redraws the other.
- **NickelMenu → paperDS update** checks GitHub for a newer release and installs it in the background. It keeps your ini and verifies the download first.
- The other systems from koboy still work.

## Known limits

- Online play is new and hasn't been tested against every game. If a game can't connect, include `paperds.log` when you report it.
- Speed on a real Clara Colour hasn't been measured yet. 2D games are the safe bet.
- Recent homebrew built with new libnds/calico doesn't boot. Commercial dumps do.

## Installing

Unzip the paperds archive below at the root of the drive your Kobo shows up as over USB. Put ROMs in `.adds/paperds/roms/` and launch from NickelMenu (paperDS). PAPERDS-INSTALL.md in the zip has the details.

**The archive looks almost empty until you extract it.** Everything is in `.adds`, and the leading dot hides that folder in most file managers.

---

Based on koboy (GPL-3), so paperDS is GPL-3 too. Every core is built from source at the commit recorded in `scripts/pins.txt`. LICENSES.md has each core's own terms. paperDS never downloads games: dump your own.
