# Nintendo Wii (homebrew, experimental)

The game for a Wii with the Homebrew Channel, built with devkitPPC and libogc. As on every other
port, `FFXiMain.dll` and `FFXi.dll` are recompiled to C from your own install. The C is compiled
for the Wii's PowerPC CPU, and Direct3D 8 is drawn on the Wii's GX through xiwl, the port's own
graphics and platform library (`third_party/xiwl`).

> [!IMPORTANT]
> **Status**: experimental. On a console it boots, signs in, reaches the lobby and zones, and plays
> with sound, a Classic Controller and the Wii Remote's pointer. It is slow: about 15 fps in a crowded
> town and single digits in character creation. Many speed features are on by default (below) and the
> work goes on. Dolphin runs it too, but only a console's timings count.

## How the port fits the Wii

| | |
| --- | --- |
| CPU | Broadway, PowerPC 750CL at 729 MHz, big-endian, 256 KB L2, paired singles |
| Memory | MEM1 24 MB (fast), MEM2 64 MB (slower) |
| GPU | Hollywood (GX): fixed function, 16 TEV stages, 1 MB of texture memory, a 640x528 frame buffer |
| Storage | SD/SDHC card, USB mass storage |
| Network | IOS sockets over Wi-Fi (or a USB LAN adapter) |

The PC client expects far more memory than 88 MB. The port makes it fit like this:

- **Guest memory is paged to the SD card.** The guest's 512 MB address space sits in the Broadway's
  own MMU, through a hashed page table (`platforms/wii/mmu_wii.c`). A guest address is the host
  address of its byte, so the game's images stay at their own bases. A page gets a MEM2 frame on its
  first touch. When the frames run out, a clock takes pages back and writes changed ones to
  `swap.bin` on the card, then reads them back with their neighbours on the next touch. A low-priority
  thread writes dirty pages ahead of time, and the pages of freed heap blocks are dropped.
- **Guest memory stays little-endian.** The generated code reads and writes it only through
  `rd*`/`wr*` (`runtime/guest.h`), which byte-swap on the Wii.
- **The translation is smaller.** `XI_TRANSLATE_WII` turns on cuts that drop register and flag moves
  nobody reads, keep the x87 stack in locals and fuse x87 compares (`recomp/wii_cuts.py`). Hot code
  stays in MEM1. Cold code can live in a paged region (`xicode`) read from the card on demand.
- **The engine is held to the PS2 client's limits.** The PS2 version fits in 32 MB, so its caps are a
  safe guide: at most 15 characters drawn, nearest first, the PS2's model detail, and actors that are
  off screen not posed. The settings are in `platforms/wii/wii.reg`.
- **Hot engine code runs natively.** The zone, characters, skinning, shadows, lighting and matrix
  math have native versions that draw straight to GX (`host/gx*.c`, `host/kz*.c`, `host/mathfast.c`).

The picture follows Wii Settings: 4:3, or anamorphic 16:9. It does not have to match the PC's
image exactly, only look right.

## What you need

- A Mac or Linux machine to build on (Windows through WSL2).
- Docker, or devkitPro's devkitPPC r50 (GCC 16.1.0) and libogc 3.1.0. Newer versions build too,
  but the code sizes differ.
- Python 3 with `capstone` and `pefile`, for the translation.
- Your `FINAL FANTASY XI` folder, prepared once (see [Platforms](README.md#common-to-every-build-from-source)).
- A server: a LandSandBoat server or HorizonXI.
- To play: a Wii with the Homebrew Channel ([Wii Hacks Guide](https://wii.hacks.guide/)), an SD card
  (FAT32, with room for the game, about 16 GB), a Wii Remote and ideally a Classic Controller.
- To try it without a console: [Dolphin](https://dolphin-emu.org/).

## 1. The toolchain

The easy way is Docker. `tools/build_wii.py` finds no devkitPro and runs itself in devkitPro's
image, pinned by digest (`tools/wii_toolchain.py`). Nothing else to install.

On Linux or WSL2, the setup script installs the pinned toolchain into `~/devkitpro-wii`, without
Docker or root:

```bash
python3 tools/setup_wii_toolchain.py --apt
python3 tools/build_wii.py toolchain-check     # ends with "matches the lock"
```

The pins are in `platforms/wii/toolchain/wii.lock.json`. If your shell sets `DEVKITPRO` to another
install, that one wins: point it at the locked one or unset it. The build keeps the compiler's full
version in each object's key, so a different compiler rebuilds everything.

## 2. Build

```bash
python3 tools/build_posix.py prepare --game /path/to/"FINAL FANTASY XI"
python3 tools/build_wii.py host           # the game: build/wii/xi-on-anything.dol
python3 tools/build_wii.py launcher-app   # the menu: build/wii/xi-launcher.dol
python3 tools/build_wii.py loader         # the resident loader: build/wii/xi-loader.dol
```

`host` translates the game first, on this machine (it needs the Python with `capstone` and `pefile`),
then compiles in Docker if needed. Add `--no-translate` to keep the translation in
`generated/wii-all` and `generated/wii-ffxi` as it is.

`host` links the hot code first in `.text`, in the order a console profile ran it
(`platforms/wii/layout/crowd-c347.ld`). `--layout <file>` or `XI_WII_LAYOUT=<file>` picks another
order, and `XI_WII_LAYOUT=none` links in the plain order.

For the 2025-11-12 client, try the order from the 30-player Markets
replay. The order depends on the translated functions in that build.

```sh
python3 tools/build_wii.py host --layout platforms/wii/layout/markets-2025-11-12.ld
```

For an experimental terrain lighting cache, set `XI_WII_SUN_CACHE=1`
when building. This writes the usual DOL. Omit the variable and rebuild
to restore full precision.

```sh
XI_WII_SUN_CACHE=1 python3 tools/build_wii.py host \
    --layout platforms/wii/layout/markets-2025-11-12.ld
```

This build keeps 160 terrain light sets. It rounds directional light
colour and direction to steps of 1/256 when looking up a set. A new set
uses the original values. Reuse can change shading slightly. Compare
sunrise, dusk and weather changes before enabling it by default.

Set `XI_WII_SUN_CACHE=2` to also round directional light keys for
character draws. This uses the same step in camera space. Point and
spot lights keep full precision. Check moving characters and camera
turns for changes in shading.

Other targets:

| Target | What |
| --- | --- |
| `plat-test` | The platform layer's self-test (`build/wii/plat_test.dol`): memory, paging, files, threads, time |
| `setup` | Puts the programs, settings and game on an SD card or a folder (step 3) |
| `net-run` | Sends a DOL to a console over the network and collects its log (step 4) |

Build settings: `XI_WII_BUILD_DIR` (output, default `build/wii`), `XI_WII_BSS_OLD=1` (some tables at
their desktop sizes), `XI_WII_MEMFASTOLD=1` (newlib's `memcpy` and friends, not xiwl's).

## 3. The SD card

```bash
python3 tools/build_wii.py setup --sd /Volumes/SDCARD --dol build/wii/xi-on-anything.dol \
    --game /path/to/"FINAL FANTASY XI"
```

Try it on an empty folder first, then copy that folder's `apps/xi-on-anything` and `xi` to the card.
Back the card up first, and never overwrite other homebrew. `--game` copies only what is missing or
changed, and `--files <list>` limits it to the files a run read. `--arg "<arguments>"` adds arguments
for the game,
`--no-launcher` makes the game itself `boot.dol`, and `--no-reg` leaves `wii.reg` out.

| On the card | What |
| --- | --- |
| `apps/xi-on-anything/boot.dol` | The launcher, which the Homebrew Channel starts |
| `apps/xi-on-anything/xi-on-anything.dol` | The game |
| `apps/xi-on-anything/meta.xml`, `run.args` | The Homebrew Channel's entry, and the game's arguments one a line |
| `apps/xi-on-anything/settings.ini` | The launcher's settings |
| `apps/xi-on-anything/NOTICE.txt` | The licences of xiwl, libdvm's cache and the DejaVu font |
| `apps/xi-on-anything/*.log`, `swap.bin`, `seed.bin` | Logs, the pager's swap file (256 MB, kept between runs) and the TLS seed |
| `xi/FINAL FANTASY XI/` | The game install |
| `xi/wii.reg` | The Wii's game settings, the PS2 limits among them |
| `xi/xi-update/` | Downloads of game updates in progress |

`settings.ini` holds `key=value` lines: the server, account name, game folder, the widescreen choice
and the password, the last only when "Remember password" is on. The launcher writes it; other keys are
kept.

## 4. Run on a console

**From the Homebrew Channel.** Start XI on Anything. The launcher shows its menu:

- **Play** asks for anything missing, then starts the game with your settings.
- **Server**: HorizonXI (`play.horizonxi.com`) or a custom address.
  A new HorizonXI account needs a character made in HorizonXI's own launcher first. Without one the
  lobby says "Valid content ID not found".
- **Account name**, **Password**, **Remember password** (off by default).
- **Widescreen**: follow Wii Settings, always 4:3, or always 16:9.
- **FPS counter**: shows the frame rate in the game's top-right corner.
- **Game folder**: `sd:/xi/FINAL FANTASY XI` by default. Left and Right swap `sd:/` and `usb:/`.
- **Check for updates** fetches HorizonXI's game updates on the console (below).
- **Exit** goes back to the loader.

The launcher starts the game itself, the way the loader does: it reads the DOL into MEM2, checks every
section, puts the command line in place, shuts the system down and jumps in. IOS is not reloaded, so
the game keeps the Homebrew Channel's IOS with its hardware access.

**Game updates.** HorizonXI ships updates as zips behind BitTorrent magnets. The launcher has a small
BitTorrent client (`platforms/wii/update`): it reads the update list over HTTPS, gets the zips from
peers, checks every piece and applies the files one by one. A cut download or install resumes on the
next run. The installed version is read from `version.json` in or beside the game folder. Applying an
update writes to the card, so it asks first. `FFXI_WII_UPDATE=check|apply` runs the updater with no
menu.

**Updating from a PC.** Update the PC with HorizonXI's launcher, put the card in the PC and run
`tools/update_wii_game.sh <card>` (Linux) or `tools\update_wii_game.bat F:\` (Windows). It applies
the update zips the launcher downloaded, the same way the console does. `--check` only lists them.

**After playing.** The game keeps its last five logs on the card: `host64.log`, then
`logs/host64.1.log` to `host64.5.log`. Put the card in the PC and run
`python3 tools/wii_play_report.py --card <card>` for the newest session, or add `--all`. It lists
each zone with its load time and frame rate, the stalls, memory trouble and how the session ended.
Zones and frame rate need `FFXI_WII_ZONE_TIME=1` in `meta.xml`, and memory at each zone-in needs
`FFXI_HEAP_LOG=zone`.

### Repeated builds with Wiiload

Run `python3 tools/build_wii.py receiver`. Extract
`build/wii/XI-Wiiload-Receiver.zip` to the SD root. Open **XI Wiiload Receiver**
from the original Homebrew Channel. It starts even if the channel is offline.
Leave `apps/xi-receiver/boot.dol` in place.

If the channel already has an IP, you can start the same receiver without the
SD install. Set the Wii address and send the starter once.

```bash
export WIILOAD=tcp:192.168.1.50
wiiload build/wii/xi-receiver-start.dol
```

Use the IP shown on the Wii. Once it says **Ready for Wiiload**, send the
small return test. Check the sender address on the TV and tap the console's
RESET button at the trust prompt within 45 seconds. The test shows a message
for about three seconds and exits. Wait for **Ready** with your PC listed
before sending XI.

```bash
wiiload build/wii/xi-return-test.dol
wiiload build/wii/xi-on-anything.dol
```

Hold HOME in XI for a second to return to the receiver. Wait for the IP
before sending another build. Press RESET while waiting to return to the
Homebrew Channel.

To wait for the paired SD receiver after a run, use the command below.
It checks the receiver's reply and stops after five minutes.

```sh
python3 tools/wii_net_run.py --wii <wii-ip> --wait-receiver --back-timeout 300
```

The receiver gives Wi-Fi and address assignment 90 seconds in total.
If startup keeps failing, it restarts from memory and reloads IOS.

Receiver 1.3 also watches uploads of at least 1 MiB from the paired PC.
It restarts if no bytes arrive for ten seconds or if two consecutive
15-second windows predict that the upload will take over five minutes.
It drops the partial build. Send it again when the receiver says **Ready**.
The restart preserves the pairing and leaves running games alone.

Send `xi-receiver-start.dol` to a waiting receiver to try the new version
for this session. To keep it after a power cycle, extract the receiver
ZIP to the SD root. The ZIP leaves `peer.bin` in place.

The receiver saves the approved PC address in `sd:/apps/xi-receiver/peer.bin`.
It remembers the address across restarts. To forget it, exit the receiver,
delete that file and start the receiver again. Without a writable SD card,
a new approval lasts until you exit. Missing or damaged records require
another tap.

Use only on a trusted LAN. Wiiload has no authentication. Any device that
gets the saved IP can send builds. Reserve the PC address in the router.
Keep TCP port 4299 off the public internet.
Send XI builds that reserve the loader's memory. Other apps can overwrite it.
The receiver only listens between runs. It keeps uploads in RAM.

### Resident loader with a card cache

Send the resident loader once through the Homebrew Channel,
then send programs straight to it:

```bash
python3 tools/build_wii.py net-run --wii <wii-ip> build/wii/xi-loader.dol
python3 tools/build_wii.py net-run --wii <wii-ip> --loader build/wii/xi-on-anything.dol -- \
    --arg=--game '--arg=sd:/xi/FINAL FANTASY XI' --arg=--server --arg=<address>
```

The loader keeps a copy of itself in MEM2 and puts its own reload stub where the Homebrew Channel's
was. Every way out of a run, an exit, a crash or the watchdog, comes back to it. It reloads IOS,
brings the network up with no limit on tries and waits on port 7779. It keeps the last program on the
card, so sending the same DOL again sends no bytes. Reset while it waits returns to the Homebrew
Channel. A power cycle clears it.

To check startup and return without logging in, run this twice. The
first run uploads a new build. The second can use the copy on the SD card.

```bash
python3 tools/wii_net_run.py --wii <wii-ip> --loader build/wii/xi-loader.dol \
    --dol build/wii/xi-on-anything.dol --arg=FFXI_WII_BOOT_TEST=1
```

Look for `Startup test complete`, `done: exit 0` and the loader's IP.
If startup stalls, note the last line on the TV. With a resident loader,
XI allows 45 seconds for WiiConnect24, controllers and the initial SD
mount together. The timer stops before XI writes to the card. It cannot
recover a stall before video starts or while interrupts stay off.

`tools/wii_net_run.py` does the same with more control: runs files, a listening or dialling log
stream on port 7777, and `--card-log` to read a run's log back from the card when the live stream
lost some of it. The game's log streams to the PC as checksummed records, and the run's files come
back with it.

### Measure Bastok Markets

The Wii caps gameplay at 30 FPS. GM Home and Bastok Mines reached
that target on hardware. Keep them off the benchmark list. The replay
starts in GM Home and returns there when Markets finishes.

Use the [replay server](../../tools/replay/README.md) on a trusted LAN.
It accepts test sign-ins. Use the PC's LAN address for both IP arguments.

```bash
python3 tools/replay/replayserver.py --huffman "<folder with compress.dat>" \
    --bind "$PC" --public-ip "$PC" --suite tools/replay/wii-busy.txt --autoplay markets
```

Pass these arguments to the game through the loader. Use the session
printed by the replay server. Restart the server for each run.

```text
--server <PC-IP> --user replay --pass replay
--authport 55231 --dataport 55230 --viewport 55001
FFXI_LSB_SESSION=<session> FFXI_AUTO_LOBBY=1 FFXI_WII_ZONE_ONLY=235
FFXI_GX_CROWD=100 FFXI_WII_TIMEOUT=300
FFXI_GX_ZONE_BUILD_KB=512 FFXI_GX_ZONE_POSITIONS=1
FFXI_GX_CLIP_CACHE=1 FFXI_GX_CLASS_ORDER=1
```

Run `python3 tools/wii_zone_times.py <run>/log.txt` and use zone 235.
`FFXI_WII_ZONE_ONLY` records FPS for the selected zone. It still logs
zone transitions. The game can enter the lobby several times on login.
Pass these options to `tools/wii_net_run.py` to stop on the first return
to the lobby after Markets.

```bash
--end-after 'zone-time.*zone=235 receipt_ms=' --end 'zone-time.*zone=210 receipt_ms='
```

If login times out, XI can keep sending heartbeats while it waits
for input. For unattended runs, add the following option. It keeps
the usual failure checks and asks XI to quit 15 seconds after a
client timeout, even before Markets loads.

```bash
--fail 'freeze: no new frame|stall: no scheduling|GUEST CRASH|script stopped at line|\*\*\* CRASH|^client connection timeout$'
```

The timer waits for the loading screen and the first map model or native
terrain list. It counts whole two-second windows until the zone changes.
The report includes stalls and the longest frame. The crowd marker uses
character draw calls. The replay supplies 30 players in Markets.

Use `crowded.fps` for the first 12 full windows after the crowd marker.
The parser skips the window containing the marker and includes stalls.
If the crowd ends early, the report omits `crowded`. Use `playback.fps`
for the whole visit.

Compare `crowded.char_draws_per_frame` across runs. It counts character
draws in those same windows. A player can take several draws. Older logs
omit this count.

For the PS2 settings used in the console tests, add
`FFXI_PS2_ENGINE=1 FFXI_DISPOBJCAM=0`. This lets the game scale effects
under load and keeps the player as the origin for sorting characters.
Leave the character limit at 15 and use the same replay for comparisons.
Add `FFXI_GX_ZONE_LOG=1` to check terrain cache use and evictions.
Use `FFXI_LODLOG=1` to count terrain draws by model level. The count
includes direct GX draws and packets. A model in all three slots
counts under `one model`.

For a comparison with terrain light rounding only, build with
`XI_WII_SUN_CACHE=1` and the Markets layout. Add these options to
the replay and PS2 settings above.

```text
FFXI_GX_CPKT_LIGHTS=1 FFXI_GX_PALSKIN_CUBE=1 FFXI_GX_WL=maps_fixed
```

This assigns each texture stage a fixed GX map. The Wii tries to
keep the pose workspace in MEM1, leaving 128 KB for libogc.
If the space is tight it uses the heap. To measure the same build
with the workspace on the heap, add `FFXI_KZPOSE_MEM1=0`.

Use `FFXI_GX_SIL_BATCH=1` to draw the player's shadow once per
piece of equipment. The first draw builds the individual lists.
The Wii can then join the visible groups that share the same setup.
If the visible groups change or memory runs low, it uses the
individual lists. The option is off by default.

In the bridge view this cuts the player's shadow from 21 groups to
5. Expect about 151 character draws per frame instead of 167 with
the same actors. Keep the crowd threshold at 100 for both runs.

To keep terrain clipping and transform tables in MEM1, add both
`FFXI_WII_GX_MEM1=1` and `FFXI_WII_FRAMES_FIRST=1` to the same run.
The first option asks the page table allocator to leave 448 KB free
when it fits. The second puts the frame pool ahead of heap allocations
that could otherwise consume that space. The terrain tables fall back
to the heap when there is too little room. Look for
`[zonegx] Terrain tables use 129 KB of MEM1` in the startup log.

With terrain light rounding, shadow batching and the MEM1 settings
above, two Wii runs of the 2025-11-12 client reached 21.08 and
20.98 FPS in crowded Markets. Both drew 151 character groups per
frame. The 1,024 frames took 48.70 seconds, or 47.56 ms per frame.

The optional `FFXI_GX_G1COUNT` palette counter needs 512 KB.
The game allocates that table only when counting is enabled.

To test early lighting setup, build with `XI_WII_SUN_CACHE=2` and pass
`FFXI_GX_CPKT_LIGHTS=1` to the game. When a character draw needs a new
set of directional lights, the renderer can prepare it before looking
up the draw packet. Compare with the same DOL and the switch off.

To try GX skinning for reflective equipment, pass
`FFXI_GX_PALSKIN_CUBE=1`. The Wii skips cube textures in the
reflection stage. Meshes with a 2D reflection or environment map
still use CPU skinning. Use `FFXI_GX_PALSKIN_LOG=1` to count the
meshes that reached GX.

Native terrain reserves another 5 MB of MEM2 for the host. With the
default texture budget and MMU tables in MEM2, the host keeps 33 MB.
Screenshots or profiling raise that to 34 MB. `FFXI_WII_HOST_MB`
overrides the total.

When the PC dials the Wii, `tools/wii_net_run.py` retries a dropped
log connection for up to `--idle` seconds, capped at 60. It checks the
run name before appending records.

For a CPU profile, add `FFXI_WII_PROFILE_ZONE=235 FFXI_WII_PROFILE=14,10,300`.
This samples for ten seconds starting about 14 seconds after the first
map frame in Markets. Remove the profiler for the timing run.

For a folded profile of the 2025-11-12 client, pass
`--build 2025-11-12` to `tools/wii_classify.py`. Give it the frame
count during sampling and the same `--hz` used for the recording.

### Native Wii functions from the PS2 reference

When a profile points to a slow routine, consider implementing it in
native Wii code using the PS2 decompilation as a guide. Check the PS2
assembly where the recovered C is unclear. Keep the translated path
available for comparison.

For example, PS2 `DrawBGModel` (0x00124790) checks each group's bounds.
Consecutive visible groups with the same setup index use a short command
that continues the previous draw. On Wii, check which GX state can be
reused in `host/zonegx.inc`. Preserve draw order and verify the picture,
device state and frame times with the same replay.

`KO_MapLocation::GetModelLOD` (0x0012ad50) uses the near model if
the squared grid distance is below five or the far model is missing.
Check the available models first. In the Markets bridge view, only
3 of 445 GX draws had a different model in a farther slot.

For characters, start with `XiSkeletonActor::CalcLightMatrix`
(0x001cc4f0) and `SortLightMatrix` (0x001cc070). The PS2 compares three
lights by the sum of squared RGB values and puts the strongest first.
`KzOSM::LinkDisplayList` (0x001571f0) handles individual groups.
Check which lighting inputs the Wii groups share before reusing them.

Use `FFXI_GX_ZONEGX_DRY=127` to sample terrain draw state. For
characters, use `FFXI_GX_CPKT_DRY=71 FFXI_GX_CPKT_LOG=1`. Remove
these checks for the timing run. Any nonzero character check rate
starts the GX recorder at boot. It decodes every FIFO command even
between samples. The crowd can appear too late for a timing result.
Use full precision when checking for exact light register matches.

## 5. Run in Dolphin

```bash
python3 tools/build_wii.py setup --sd build/wii/sd --dol build/wii/xi-on-anything.dol \
    --game /path/to/"FINAL FANTASY XI" --arg "--server <address> --user <name> --pass <password>"
python3 tools/dolphin_run.py build/wii/xi-on-anything.dol --sd build/wii/sd --play
```

`tools/dolphin_run.py` gives Dolphin a user folder of its own and syncs `--sd` in as the card. By
default it sets Dolphin up as close to a console as it gets: one CPU thread in lockstep with the GPU,
the console's clock, the MMU, the data cache and floating-point results emulated exactly, and frame
buffer copies written to memory. That is slow, and right for tests and crashes.

`--play` trades exactness for speed: two threads, no cache emulation and Dolphin's GPU shortcuts. Use
it to play. Either way Dolphin's frame times only hint at problems.

`--pad ds4` (the default) maps a DualShock 4 to Wii Remote 1 with a Classic Controller. `--pad none`
leaves the pads alone. Other options: `--until`/`--fail` to end a test run on a log line,
`--screenshot`, `--backtrace` (through Dolphin's GDB stub), `--sd-out` to copy out what the run
wrote. `XI_DOLPHIN` names Dolphin's executable.

Dolphin hides some console faults: it does not clip at the far plane, accepts socket calls the console
rejects and times nothing exactly. Check a fix on a console.

## Controls

The Wii Remote and its Classic Controller act as the PC client's gamepad and mouse. The game's own
button map is unchanged.

| Classic Controller | The game (PC default map) |
| --- | --- |
| A / B | Select, confirm / Cancel |
| X / Y | Active window / Main menu |
| L / R | Autorun / Soft keyboard |
| ZL / ZR | Macro palettes (Ctrl / Alt) |
| + / - | Logout menu / Hide menus |
| Sticks, D-pad | Move, camera, menu directions |
| HOME, held 1 s | Back to the loader |

| Wii Remote | Does |
| --- | --- |
| Pointing at the TV | The mouse cursor |
| A / B | Left / right mouse button |
| + / - | Mouse wheel |
| D-pad | The gamepad's D-pad |
| 1 / 2 | Left / right stick press (Heal or lock target, change view) |
| HOME, held 1 s | Back to the loader |

There is no keyboard. The game's own soft keyboard (R) is the only way to type. `FFXI_WII_PAD=0`
turns the controllers off.

## Speed features and their switches

These are on by default. Each has a switch back, set as an argument (`FFXI_X=0`) or in `run.args`.
`FFXI_LEVERS=list` logs every lever, and `FFXI_LEVERS=<name>=<value>` sets one by name.

| Feature | Switch |
| --- | --- |
| Zone draws on GX: display lists, the zone instance natively, draws as list calls | `FFXI_GX_ZONE`, `FFXI_GX_WORLD`, `FFXI_GX_ZONE4` |
| The zone's packet runtime, and its fast path | `FFXI_GX_ZPKTX=0`, `FFXI_GX_ZPKT_FAST=0` |
| Native GX zone draws, with a fallback per submesh | `FFXI_GX_ZONEGX=0` |
| Terrain display lists use up to 2688 KB | `FFXI_GX_ZONE_KB=2048` |
| Native GX lighting on terrain strips | `FFXI_GX_ZONEGX_MARKET_LIGHTS=0` |
| Zone lists keyed without fog values | `FFXI_GX_ZONE4_FOGKEY=1` (the old key) |
| Zone lamps lit by GX, the zone cull | `FFXI_GX_LAMPSGX`, `FFXI_GX_ZONECULL` |
| Check the nearest vertex when a light falls inside a mesh's box | `FFXI_GX_POINTVTX=0` |
| Use the same check for native terrain and display lists up to 1024 vertices | `FFXI_GX_ZONE_POSITIONS=0` |
| Bright vertex-coloured strips lit by GX | `FFXI_GX_BRIGHTVTX=0` |
| Characters drawn natively, vertices read by index | `FFXI_GX_CHARS`, `FFXI_GX_CHARS_NRM` |
| Characters on the packet runtime | `FFXI_GX_CPKT=0` |
| Skinning in paired singles, and by GX's matrix palette | `FFXI_GX_SKINPS=0`, `FFXI_GX_PALSKIN=0` |
| The player's silhouette natively | `FFXI_GX_CHARS_SIL=0` |
| Native posing in single precision | `FFXI_KZPOSE` |
| Keep pose data in MEM1 when it fits | `FFXI_KZPOSE_MEM1=0` |
| The ground shadow walked natively | `FFXI_GX_SHADOWRX=0` |
| The native writer for DrawPrimitiveUP (interface, shadows, names) | `FFXI_GX_UPWRITER=0` |
| Lights derived once per light and view | `FFXI_LIGHTCACHE` |
| Matrix math, environment getters and `_ftol` natively | `FFXI_MATHFAST=0`, `FFXI_ENVGET=0`, `FFXI_FTOL` |
| Fast exact `sqrt` and `sqrtf` | `FFXI_WII_FASTSQRT=0` |
| The Wii uses the PS2's minimum of 15 characters, nearest first | `FFXI_WII_CHARS_MAX=24`, `FFXI_NEARFIRST=0` |
| The PS2's object cap, and off-screen actors not posed | `FFXI_DISPOBJ=0`, `FFXI_PS2_POSE=0` |
| A MEM2 floor for the zone lists | `FFXI_GX_MEM_FLOOR_KB=0` |
| `GX_PixModeSync` before TEV register loads (fixes crowd colours) | `FFXI_GX_TEVREGSYNC` |
| Speculative cache access | `FFXI_WII_SPD0=0` |
| Freed heap pages dropped, and the write-behind cleaner | `FFXI_WII_DISCARD`, `FFXI_WII_CLEAN=0` |
| x87 compares fused into one C compare (at translation) | `XI_RECOMP_X87CMP=0` |
| Hot code first in `.text` (at link) | `XI_WII_LAYOUT=none` |

Built but off: `FFXI_WII_GHEAP_DISCARD` (size-class heap frees), `FFXI_PS2_RESFREE` (resources freed
at their last release), `FFXI_WII_DATDIRECT` (sector-direct DAT reads) and
`FFXI_GX_CREATOR_PRELIT` (a direct writer for character creation).

Other useful switches: `FFXI_WII_GFX=0` (draw nothing), `FFXI_WII_WIDESCREEN=0|1`,
`FFXI_WII_SWAP_MB` (the swap file's size), `FFXI_WII_STACK_KB` (thread stacks), `FFXI_WII_PROFILE`
(a sampling profile into the log) and `FFXI_WII_TIMEOUT` (end a test run after that many seconds).

## Known limits

- **Slow.** Well short of 30 fps in crowds and character creation. Loading pauses while the pager
  reads from the card, more so on a slow or tired card.
- **Memory is tight.** In big crowds MEM2 can run low. Some character meshes then fall back to the
  game's own, slower skinning.
- **No keyboard.** Chat is typed with the game's soft keyboard only.
- **No GameCube pad or USB keyboard.**
- **IOS quirks.** A blocking socket call stalls every thread, and an SD write can stall for a long
  time on a tired card. The way out is bounded at every step and a watchdog finishes it. If the
  screen shows a row of coloured squares on exit, they mark how far the exit got.
- **Dolphin is a crash filter only.** Its timings and some of its pictures differ from a console's.
- The game's files must be on the card or a USB drive. The Wii does not read them over the network.

## Credits

The Wii port was made by [@wize-logic](https://github.com/wize-logic), with xiwl, the launcher, the
resident loader and the updater. The launcher's font is DejaVu Sans (its licence is in
`platforms/wii/launcher/DejaVu-LICENSE.txt`).
