# Changelog

What each version of plumemu brings, newest first. Installers and AppImages are on the
[releases](https://github.com/cochimbo/plumemu/releases) page. What plumsg and plumnin
brought before they joined is in [sega/CHANGELOG.md](sega/CHANGELOG.md) and in plumnin's
releases.

## Next (0.0.1-alpha)

- **One emulator for Sega and Nintendo.** plumemu opens the games of the Mega Drive, 32X,
  Mega CD, Master System, Game Gear, Game Boy, Game Boy Color, NES and Super Nintendo in
  one window, with one library and one 3D shelf for the nine consoles. Each game gets its
  family's menus: the Roland sound, the Mega CD's BIOS, the light guns and the Partitura
  for Sega; the synthesizer, the Game Boy's palettes and the firmware for Nintendo; and
  each family's instrument editor.
- **Your plumsg and plumnin data comes along.** The first time it opens, plumemu copies
  the settings, controls, per-game profiles, savestates, cheats, covers and sounds of
  plumsg (`plumsg/plumsg`) and plumnin (`plumnin/plumnin`) into its own folder
  (`plumemu/plumemu`), without touching the originals.
- One installer for Windows (with "Open with" for the ROMs of both families) and one
  AppImage for Linux and the Steam Deck. plumsg and plumnin are no longer released on
  their own.
- `plumemu-headless` runs any of the nine consoles without a window, as
  `plumsg-headless` and `plumnin-headless` did.
