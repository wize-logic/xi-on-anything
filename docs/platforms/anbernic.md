# Anbernic handhelds

The game for Anbernic's 64-bit Linux handhelds, as a
[PortMaster](https://portmaster.games) port drawn with OpenGL ES 3.1.

| Device | `--device` | State |
| --- | --- | --- |
| RG DS Plus | `rg-ds-plus` | Plays on a PC, with both screens. Not yet run on the handheld |

## What you need

- A PC with Linux (or WSL) and Docker. The compiler is in a container.
- Your `FINAL FANTASY XI` folder, and the viewer folder beside it if your
  install has one.
- A card with room for the game (about 15 GB).
- [BananaOS](https://github.com/Bananalinux/BananaLinux) or
  [ROCKNIX](https://github.com/ROCKNIX/distribution) on the handheld, with
  PortMaster. Anbernic's own system has not been looked at, and GammaOS is
  Android.

## Build

```bash
python3 tools/build_posix.py prepare --game "<FINAL FANTASY XI folder>"
python3 tools/build_anbernic.py --device rg-ds-plus
```

The first build makes the container and compiles the whole game. Later ones
compile what changed. The result is in `build/anbernic/rg-ds-plus/`: the port,
and the same as `xionanything.zip`.

It holds code made from your game files, so keep it to yourself. PortMaster
does not take ports like that into its library.

## Install

1. Copy `XI on Anything.sh` and the `xionanything` folder to `roms/ports` on
   the card. Or copy `xionanything.zip` to `PortMaster/autoinstall` and start
   PortMaster.
2. Copy your `FINAL FANTASY XI` folder into `xionanything/gamedata`, and the
   viewer folder too if you have it.
3. Put your server in `xionanything/settings.txt`.
4. Start **XI on Anything** from Ports, and sign in on the bottom screen.

`settings.txt` can hold your account too, to skip the sign-in screen. The
password there is plain text, so use one you use nowhere else.

Select and Start together end the game, as in every port. Log out first: the
game saves your macros and settings then.

## The bottom screen

It is drawn with the windows, buttons and letters of your own game files. The
tabs along the bottom change the page. Your HP, MP and TP, a spell's progress
and your target stay on top.

| Tab | What it has |
| --- | --- |
| Main | the party (tap a name to target it), a pad to turn the camera, and Menu, Target, NPC, Map, Cancel and OK |
| Macros | the current set's 20 macros by name, and arrows to change the set |
| Commands | Attack, Check, Lock On, Follow, Heal and Cancel, with your area and job |
| Keyboard | for chat and the sign-in screen. Game goes back to the tab before |

The camera pad stands for the right stick, which the handheld does not have.
Cancel does not let go of a locked target: press Lock On again first.

`FFXI_SECOND_SCREEN=0` turns it off.

## Files in `ports/xionanything`

| File | What it is |
| --- | --- |
| `settings.txt` | server, account and frame rate |
| `log.txt` | the last run's log |
| `data/` | the game's settings |
| `cache/` | made by the game, safe to delete |

## How it works

- `tools/build_anbernic.py` has the devices and the build. A new one is a line
  in `DEVICES`. The port's script takes the screen's size from PortMaster.
- `platforms/anbernic/port/` is the port: PortMaster's script, `port.json` and
  the first settings.
- The program is the [Linux build](linux.md) with `gfx_gl.c` in place of
  Vulkan. These devices' drivers have no Vulkan 1.3. `GFX_GLES` selects
  OpenGL ES, and `gfx_gl_es.h` has what ES does without.
- `second_screen.c` opens the second screen and reads its touchscreen,
  `touch_ui.c` has the controls, `panel_draw.c` draws them, and
  `panel_game.c` reads the party, target and macros.
- SDL3 is linked in and opens KMS or Wayland, whichever the system runs.
  The two screens are the connectors `DSI-2` (top) and `DSI-1` (bottom).

## Memory

The RG DS Plus has 1 GB. On a PC, with these settings and textures unpacked,
the program peaked at 536 MB in Bastok Markets with 150 players.

## Tests

```bash
python3 tools/build_anbernic.py gfxtest
```

builds `gfx_test` and `d3d8_test` for ARM64 in `build/anbernic/<cpu>/`. Run
them on the handheld, or on a PC with `qemu-aarch64` and an ARM64 Mesa.

Under emulation `d3d8_test`'s "disintegrate" check can fail on the first run:
the piece it looks for lives 0.7 seconds, and shaders take longer to compile.

- `platforms/anbernic/tests/touch_ui_test.c` checks what each touch does. With
  a game folder and an output folder it also draws both pages.
- `FFXI_TOUCH_DEVICE=<path>` reads touches from a pipe, as kernel events.
- `FFXI_GL_DEBUG=1` logs what the driver complains of.
- `FFXI_GL_S3TC=0` unpacks DXT textures as on a driver without S3TC.
