# Mods architecture

Mods, Lua addons and shims extend the game through one services layer. A mod
adds itself through that layer and edits no core file.

This page explains how the parts fit and why. To write a mod, see
[mods.md](mods.md). For Lua addons, see [addons.md](addons.md).

## Three layers

Mods and addons use services. Services own the hooks, draw layers and shared
resources of the core.

```mermaid
flowchart TB
    subgraph clients [Mods and addons]
        native["Native mods<br/>mods/"]
        lua["Lua addons<br/>host/addons/"]
        shims["Shims<br/>shims.json, mod.json"]
    end
    subgraph services ["Services: host/svc/"]
        svc["life · config · events · chat · cmd · packets<br/>keys · overlay · draw · panel<br/>gameui · claims · game · res"]
    end
    subgraph core [Core]
        game["Recompiled game<br/>and hook registry"]
        win["Win32 layer"]
        d3d["D3D8 front end"]
        gfx["gfx back end"]
    end
    native --> svc
    lua --> svc
    svc --> game
    svc --> win
    svc --> d3d
    svc --> gfx
    shims --> win
    d3d --> gfx
```

- **Native mods** are C code, linked in at build time.
- **Lua addons** are Ashita, Windower and xi addons. Their host is a client
  of the services, so a platform without LuaJIT loses Lua addons but keeps
  game state, chat, packets and overlay layers.
- **Shims** are Windows DLLs that the host stands in for.

## Limits that shaped it

- **No code loading at run time** on iOS, consoles or the web. Native mods
  are linked in, so they can reach every port.
- **No x86 interpreter.** Game code runs only if it was recompiled ahead of
  time. Ashita and Windower plugin DLLs cannot run as they are.
- **LuaJIT is not everywhere.** See [Platforms](#platforms).
- **One graphics back end per build.** Drawing goes through `gfx.h` or the
  D3D8 front end.

## Services

Each service is a plain C header in `host/svc/`. A mod gets them all from
`xi_mod.h`.

| Service | What it does |
|---|---|
| `life` | Setup, frame and shutdown steps, run in order |
| `config` | Settings in `mods.cfg`, one section per mod, and Config page rows |
| `events` | The event bus: commands, chat lines, packets, keys, mouse |
| `chat` | The chat log and the chat input line |
| `cmd` | Commands, aliases and scripts |
| `packets` | Packet taps, sending and injecting |
| `keys` | Input, binds, key and pad injection |
| `overlay` | Layers drawn over the finished frame with `gfx.h` |
| `draw` | Rectangles, text and images. Needs the Lua addon host |
| `panel` | Part of the game's interface in a box over the world |
| `gameui` | Hide or mute the game's windows by name |
| `claims` | One owner for the cursor and the target arrow |
| `game` | Typed reads and writes of game structures |
| `res` | Items, spells, strings and icons from the DATs |

## Hooks

The recompiler gives each game site a slot: `rt_wrap_*` around a function,
`rt_hook_*` inside one. The hook registry (`runtime/hookreg.c`) owns the
slots, so many handlers can share a site.

```mermaid
flowchart LR
    site["Game calls<br/>a wrapped function"] --> a["First handler"]
    a -->|RT_NEXT| b["Next handler"]
    b -->|RT_NEXT| orig["Game's function"]
    a -.->|rt_return| site
```

```c
RT_WRAP(map_image, RT_ORDER_NORMAL, on_map_image);

/* inside the handler, one of: */
RT_NEXT(map_image, on_map_image, g); /* later handlers, then the game */
rt_return(g, 0, 0);		     /* skip them */
```

- Lower order runs first. Equal orders run in the order they were added.
- A wrap handler can go on, skip the rest or change the arguments.
- Every handler on an `rt_hook_*` site runs.
- A site with one handler costs nothing extra.

A new site needs a recompile, but no shared file changes. Each mod finds its
own sites with `sites.py`, and the build merges them.

## Events

Services raise what the game does on one bus (`events.h`). Each client sees
an event in turn, with the changes earlier clients made. A client can change
it or mark it blocked.

The Lua addon host joins the bus before the mods are set up. So a native mod
sees each packet, command and chat line after every Lua addon, with
`blocked` already set if an addon blocked it.

## Native mods

A mod is a folder with a manifest:

```
mods/<name>/
  mod.json     name, platforms, needed game sites, shims
  src/*.c      the code
  sites.py     optional: finds its game sites
  sites.json   optional: the sites found, per game build
```

1. **Build:** `tools/mods.py` reads every manifest and generates the mod
   table and source list. No build script is edited by hand.
2. **Check:** a mod is built only for its platforms, and only for game builds
   that have its sites. The log gives the reason when it is not.
3. **Setup:** each mod that is on runs `mod_<name>()` once and adds itself to
   the services.
4. **On or off:** Config > Addons, saved in `mods.cfg`. A change applies at
   the next start.

| Mod | What it shows about the design |
|---|---|
| `mapbox` | Panels, shared hooks and a Config row |
| `itemrows` | Changing the game's own lists |
| `autotarget` | Input from the event bus |
| `timers` | A native port of a Windower plugin |
| `tparty` | Numbers drawn beside the game's own windows |
| `minimap` | Zone maps, the mouse and a command |

## What each kind of work uses

**Replacing the interface.** `gameui` hides a window and keeps its logic.
`draw` or `overlay` draws the new one. `claims` takes the cursor, and
`panel` clips the game's own drawing to a box.

**Ashita and Windower plugins.** A plugin is ported as a native mod with the
same commands. If addons call the plugin through `ffi.load`, the port exports
those functions and lists the DLL as a shim.

**Platform shims.** `shims.json` and the mods' manifests list each DLL and
who it serves:

| Side | Who calls it | Where the code is |
|---|---|---|
| guest | The game, through `LoadLibrary` | `runtime/portable/winapi/` |
| host | Lua addons, through `ffi.load` | `host/addons/*_ffi.c`, or a mod |

## Platforms

| | Services and native mods | Lua addons |
|---|---|---|
| macOS, Windows, Linux, Android | Yes | Yes, with the JIT |
| iOS, Xbox | Yes | Yes, interpreter only |
| Web, Switch, Wii | Yes, but `draw` shows nothing | No |

The PS4 port is on its own branch and does not have mods.

`draw` runs inside the addon host's overlay. A mod that must draw on Web,
Switch or Wii uses `overlay` and `gfx.h`.

## Not built

- Loading native mods from files, as libraries or WebAssembly.
- An Ashita plugin SDK, so a plugin's source compiles unchanged.
- Background threads or async files and network for Lua addons.
- Named game actions, such as "open map". Mods inject keys or call the
  game's functions.
- A screen profile (desktop, handheld, phone, TV) that mods can read.
- `draw` without the addon host.

## Open questions

- Should desktop builds load native mods from files, or keep all of them
  linked in?
- Should Web, Switch and Wii get plain Lua without `ffi`, or no Lua?
- Should adding a game version run every mod's site finder automatically?
  Today it is `python3 tools/mods.py sites`.
