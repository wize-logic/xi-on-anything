# The game's interface

A map of everything FINAL FANTASY XI puts on screen, for mods that
replace the whole interface. The touch mods (`host/mods`) and the Sqwt
interface (`host/sqwt`, branch `feat/sqwt`) both work from it.

| Page | What it holds |
|---|---|
| [windows.md](windows.md) | All 560 window names, by area, with what replaces each one today |
| [progress.md](progress.md) | How many windows have a replacement, by area, and what is left |
| [menu-tree.md](menu-tree.md) | The main menu down to its leaves: rows, row ids, help lines, openers, Config settings, search and friends |

Addresses are for build 2026-12-03 unless a page says otherwise. Labels
and help lines come from the client's own data, never from memory.

## How the interface is built

- **Windows.** Almost everything is a window with an 8-letter name,
  stored as `"menu    xxxxxxxx"`. Its layout (frame, rows, sprites) is in
  `ROM/119/51.DAT`. The window manager at `0x106229f0` keeps the open
  ones in a list (see `host/mods/winlog.c`).
- **Handlers.** Each window has a handler object. Slot 1 of its vtable
  opens it, slot 6 takes input as (event, row). Event 5 picks a row, 6
  cancels.
- **Rows.** Row labels are sprites in the layout. Help lines and titles
  are text tables: 55651 help, 55652 titles, 55650 labels. Lists such as
  search results and friends have no labels. Code draws them from game
  state.
- **Openers.** Most deep windows need their opener function, not just
  `menu_open` by name, because the handler state must be set up first.
  [menu-tree.md](menu-tree.md) lists them.

## What a total replacement covers

Windows are most of it, but not all. A replacement has to handle each
layer below, or leave the game's own in place.

1. **HUD.** Party and alliance lists, target bar, gauges, status icons,
   cast bar, timers, compass and clock, network meter, help line. See
   the HUD area in [windows.md](windows.md).
2. **Menus.** The main menu tree and every screen under it.
3. **Screens an NPC or event opens.** Shops, Auction House, Delivery
   Box, treasure pool, NPC choices, yes/no prompts, counts, races,
   Monstrosity, Adventuring Fellow.
4. **Chat.** Two log windows, the input line, chat modes and the
   chat-line menu. On a phone, text entry goes through the system
   keyboard into the game's input line.
5. **Things that are not windows.**
   - Names over heads (`name_draw` pass) and the target arrow.
   - Damage numbers (`dmgnum`) and the mouse cursor (`yubi`).
   - The zoning screen (`chdummy`).
   - The compass has its own draw (`compass_draw`), outside the window
     list.
6. **Lobby.** Title menu, world and character select, character
   creation, handles and the patch screens. `direct_login.h` answers the
   first prompts.
7. **Input.** Keys, pad and mouse still reach a hidden window. A
   replacement must decide who gets them. Sqwt wraps the four hit tests
   (`window_hit`, `window_hit_in`, `window_row_at`, `window_row_point`)
   so a hidden window never sees the pointer. The touch mods read Escape
   from the keyboard ring.

## How to replace a window

Keep the game's logic and swap only what is drawn.

- **Hide it, keep it running.** Skip its draw in the window draw
  (`menu_window_draw`) and leave its update alone. Its timers, input and
  packets work as before.
- **Act through the game.** Move its cursor and send its handler the
  pick (slot 6, event 5). The game's rules, greyed rows and packets then
  stay right.
- **Read, don't guess.** Take rows, greyed state and text from the
  handler and the text tables. A label the client does not have is
  ours, and must be flagged as ours.

## Still open

Windows the game uses that nothing replaces yet:

- **Lobby.** Character creation, handles and patch screens.
- **Key and pad config.** `keylayou`, `k1assign`, `k2assign` and the
  key tops. Little use on a phone.
- **Region Info leaves.** Conquest, Besieged, Campaign and Colonization
  pages. The touch mods only give them keys.
- **Linkshell from an NPC.** The language filter `lscswin` and `lnowin`.
- **Adventuring Fellow.** `fe_inven`, `fp_info`.
- **Rare ones.** `mogext`, `roommenu`, `prvdungp`, `prvdunsi`, `oplev`
  (no English layout).

Item detail sizes (`item*inf`) and the old frames (`ptw1`-`ptw6`) need
nothing: the replacement draws its own detail panes.
