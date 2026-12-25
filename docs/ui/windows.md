# Every game window

All 560 window names in the retail client, build 2026-12-03, grouped by what
they do.

- **Source**: `code` means the name is in `FFXiMain.dll`, `DAT` means it is
  a layout in `ROM/119/51.DAT`, `both` means both. A name only in the DAT is
  never opened by name. Most of those are art or fonts.
- **Touch**: files in `host/mods` that replace or drive it.
- **Sqwt**: files in `host/sqwt` (branch `feat/sqwt`) that do.
- "No code reference" means nothing in the client opens it.

When a mod lands, add its files to the Touch column and run
`python3 tools/ui_progress.py` to update [progress.md](progress.md).

The names are every `"menu    xxxxxxxx"` string in the DLL plus every layout
name in the DAT. Redo both lists for a new client. The menu rows, help lines
and openers are in [menu-tree.md](menu-tree.md).

| Area | Windows | Touch | Sqwt |
|---|---|---|---|
| [HUD: always on screen](#hud) | 44 | 8 | 14 |
| [Chat and text entry](#chat) | 37 | 14 | 4 |
| [Main menu](#main) | 6 | 3 | 4 |
| [Status and character](#status) | 28 | 21 | 18 |
| [Items and equipment](#items) | 36 | 11 | 6 |
| [Magic, abilities and the command menu](#actions) | 33 | 20 | 8 |
| [Macros and equip sets](#macros) | 20 | 19 | 5 |
| [Party and alliance](#party) | 20 | 14 | 5 |
| [Search, friends and messages](#social) | 37 | 28 | 3 |
| [Linkshells](#linkshell) | 16 | 14 | 2 |
| [Trade and bazaar](#trade) | 7 | 7 | 5 |
| [Map](#map) | 15 | 7 | 0 |
| [Region Info](#region) | 21 | 3 | 1 |
| [Missions, quests and key items](#journal) | 9 | 6 | 1 |
| [Synthesis](#synth) | 7 | 3 | 3 |
| [Mog House](#moghouse) | 27 | 19 | 3 |
| [NPCs and town services](#npc) | 71 | 47 | 5 |
| [Config](#config) | 27 | 24 | 1 |
| [Key and pad config](#keys) | 14 | 0 | 0 |
| [Help Desk](#help) | 4 | 4 | 1 |
| [Prompts](#prompts) | 6 | 5 | 4 |
| [Lobby and character creation](#lobby) | 56 | 0 | 9 |
| [Art, fonts and frames](#art) | 19 | 0 | 1 |

<a id="hud"></a>

## HUD: always on screen

Drawn over the world while playing. Most are not menus and take no input.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `attackmo` | Attack mode marker | DAT |  |  |
| `battlemo` | Battle mode marker | DAT |  |  |
| `buff` | Status effect icons | both |  | `overlay.c` |
| `castbar` | Casting bar art | DAT |  |  |
| `casttime` | Casting bar | both |  | `overlay.c` |
| `centerwi` | Centre-screen notice | DAT |  |  |
| `cnttime` | Countdown timer | both |  |  |
| `compass` | Compass and Vana'diel clock | both |  | `overlay.c`, `sqwt.c` |
| `compassd` | Compass, German | code |  |  |
| `compassf` | Compass, French | code |  |  |
| `contents` | Contents frame | both |  |  |
| `dmgnum` | Damage numbers | both |  |  |
| `eventtim` | Event countdown | both |  |  |
| `frames` | Window frame | both |  | `move.c`, `spk.c` |
| `framesde` | Window frame, German | code |  |  |
| `framesfr` | Window frame, French | code |  |  |
| `framesus` | Window frame, English | both |  |  |
| `gauge` | HP/MP/TP gauge art | DAT |  |  |
| `gaugewin` | Old HP/MP/TP gauge. No code reference | both |  | `overlay.c` |
| `helpwind` | Help line at the top | both | `blocks.c` | `overlay.c`, `tray.c` |
| `holdtime` | Hold timer (ranged, crafting) | both |  |  |
| `msgline` | One-line system message | both |  |  |
| `netbar` | Network bar | both |  | `boot.c`, `charsel.c` |
| `netmeter` | Network meter | both |  |  |
| `netstat` | Network status. No code reference | both |  | `overlay.c` |
| `netwait` | Waiting for the server | both |  | `boot.c` |
| `news` | News banner | DAT |  |  |
| `normalmo` | Normal mode marker | DAT |  |  |
| `partywin` | Party list: names, HP, MP, TP | both | `blocks.c`, `party.cpp` | `overlay.c`, `sqwt.h` |
| `playermo` | Action menu on the player (command menu root) | both | `blocks.c` | `cmdmenu.c` |
| `pname` | Name plate | both |  |  |
| `ptw0` | Party list frame | both | `party.cpp` |  |
| `raid1` | Alliance party 2 | both | `blocks.c`, `party.cpp` |  |
| `raid2` | Alliance party 3 | both | `blocks.c`, `party.cpp` |  |
| `scroll` | Scroll arrows | both |  |  |
| `statuswi` | Status window art | DAT |  |  |
| `targetlo` | Target lock marker (art) | DAT |  |  |
| `targetwi` | Target bar: name, HP, target of target | both | `blocks.c` | `overlay.c` |
| `titlewin` | Zone or event title | both | `blocks.c` | `overlay.c` |
| `ustats` | Unity status strip | DAT |  |  |
| `ustatshd` | Unity status strip, HD | DAT |  |  |
| `warning` | Warning banner | DAT |  |  |
| `warnings` | Warning banner, list | DAT |  |  |
| `windowps` | Window frame, console style | both |  | `mainmenu.c` |

<a id="chat"></a>

## Chat and text entry

The log, the input line and the phone keyboard path. Text entry on touch
goes through lineedit.c.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `charlnk` | Menu on a chat line: Tell, Request, Copy, Search, Target, Warn, Thumbs Up, Mute | both | `chatlog.cpp` |  |
| `chatctrl` | Chat mode control | both |  |  |
| `comwin` | Comment window | both |  |  |
| `comwinde` | Comment window, German | code |  |  |
| `comwinfr` | Comment window, French | code |  |  |
| `eventlog` | Event dialogue log | DAT |  |  |
| `fep` | Japanese input (IME) | both | `lineedit.c` |  |
| `feppal` | IME candidate list | DAT |  |  |
| `feppalle` | IME candidate list | both | `lineedit.c` |  |
| `fulllog` | Full-screen log | both | `blocks.c` | `overlay.c` |
| `gmtell` | Tell from a GM | both |  |  |
| `inline` | Text input line | both | `lineedit.c` | `overlay.c` |
| `inlink` | Input line mode: Linkshell | DAT |  |  |
| `inparty` | Input line mode: Party | DAT |  |  |
| `insay` | Input line mode: Say | DAT |  |  |
| `inshout` | Input line mode: Shout | DAT |  |  |
| `intell` | Input line mode: Tell | DAT |  |  |
| `keypad` | Software keyboard | code | `lineedit.c` |  |
| `keypad2` | Software keyboard 2 | both | `lineedit.c` |  |
| `keypad3` | Software keyboard 3 | both | `lineedit.c` |  |
| `keypadus` | Software keyboard, US | both | `lineedit.c` |  |
| `keyselec` | Software keyboard pick | both | `lineedit.c` |  |
| `log1` | Log art | DAT |  |  |
| `log2` | Log art | DAT |  |  |
| `log3` | Log art | DAT |  |  |
| `log4` | Log art | DAT |  |  |
| `log5` | Log art | DAT |  |  |
| `log6` | Log art | DAT |  |  |
| `log7` | Log art | DAT |  |  |
| `log8` | Log art | DAT |  |  |
| `logwin2` | Chat log 2 | both | `blocks.c` | `overlay.c`, `talk.c` |
| `logwindo` | Chat log 1 | both | `blocks.c`, `winlog.c` | `overlay.c`, `sqwt.c`, `talk.c` |
| `mesicon` | Message icons (art) | DAT |  |  |
| `msgicon` | Message icons (art) | DAT |  |  |
| `numctrl` | Number entry | both |  |  |
| `splmsg2` | Log scroll-back 2 | both | `blocks.c` |  |
| `spoolmsg` | Log scroll-back | both | `blocks.c` |  |

<a id="main"></a>

## Main menu

Two pages. Row ids and openers are in [menu-tree.md](menu-tree.md).

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `menuwind` | Main menu page 1 | both | `blocks.c`, `mods.h` | `items.c`, `mainmenu.c`, `overlay.c`, `sqwt.h` |
| `persona` | Character panel beside the menu (status row) | both |  | `equip.c`, `overlay.c`, `status.c` |
| `social` | Old page 2. No layout in the English DAT | code |  |  |
| `socialme` | Main menu page 2 | both | `blocks.c`, `mods.h` | `mainmenu.c`, `overlay.c` |
| `statcom` | Old 6-row Status list. No code reference | both |  |  |
| `statcom2` | Status list (13 rows) | both | `blocks.c`, `mods.h`, `statpage.cpp` | `statmenu.c` |

<a id="status"></a>

## Status and character

Info pages under Status, merits, job points, Unity and inspect.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `album` | Album. Dead code | code |  |  |
| `btlskill` | Combat skills | both | `statpage.cpp` | `overlay.c`, `statmenu.c` |
| `inspect` | Check another player | both | `blocks.c`, `charwin.c` |  |
| `jbpcat` | Job points: job list | both | `blocks.c`, `charwin.c` | `bonus.c`, `statmenu.c` |
| `joblevel` | Job levels | both | `statpage.cpp` | `overlay.c`, `statmenu.c` |
| `jobskill` | Job skill art | DAT |  |  |
| `level` | Level and experience | both | `statpage.cpp` | `overlay.c` |
| `levmeri2` | Merit points root 2 | both | `blocks.c`, `charwin.c` | `bonus.c` |
| `levmerit` | Merit points root | both | `blocks.c`, `charwin.c` | `bonus.c` |
| `masterle` | Master levels | both | `statpage.cpp` | `overlay.c`, `statmenu.c` |
| `merit1` | Merit menu: Categories, Mode Switch | both | `charwin.c` | `bonus.c`, `statmenu.c` |
| `merit2` | Mode Switch: EXP, Limit Points | both | `charwin.c` |  |
| `merit2ca` | Merit mode art. No code reference | both | `charwin.c` | `bonus.c`, `statmenu.c` |
| `merit2in` | Merit mode info | DAT |  |  |
| `merit3` | Raise, Lower | both | `charwin.c` |  |
| `meritcat` | Merit categories (11 rows) | both | `charwin.c` | `bonus.c` |
| `merithel` | Merit help | DAT |  |  |
| `meritinf` | Merit detail | both | `charwin.c` | `bonus.c` |
| `merityn` | Merit yes/no | both | `blocks.c`, `charwin.c`, `yesnoio.c` | `ask.c`, `overlay.c` |
| `mgcskill` | Magic skills | both | `statpage.cpp` | `overlay.c`, `statmenu.c` |
| `photoalb` | Photo album | DAT |  |  |
| `photobut` | Photo album buttons | DAT |  |  |
| `profile` | Profile | both | `statpage.cpp` | `overlay.c`, `statmenu.c` |
| `trdskill` | Crafting skills | both | `statpage.cpp` | `overlay.c`, `statmenu.c` |
| `tskill1` | Crafting skills page 1 | both | `statpage.cpp` | `craft.c`, `items.c`, `overlay.c` |
| `tskill2` | Crafting skills page 2 | both | `statpage.cpp` |  |
| `ut_menu` | Unity: Info, Ranking, Lists | both | `statpage.cpp` | `statmenu.c` |
| `ut_point` | Unity points | both |  | `statmenu.c` |

<a id="items"></a>

## Items and equipment

The item list is shared by many screens (trade, delivery, storage, auction).

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `ause` | Item use art | DAT |  |  |
| `equip` | Equipment: 16-slot grid | both | `equipment.cpp` | `equip.c`, `overlay.c` |
| `inventor` | Item list | both | `blocks.c`, `items.cpp` | `craft.c`, `equip.c`, `items.c`, `overlay.c`, `sublist.c`, `trade.c` |
| `item10in` | Item detail, 10 | both |  |  |
| `item11in` | Item detail, 11 | both |  |  |
| `item12in` | Item detail, 12 | both |  |  |
| `item4inf` | Item detail, 4 lines. No code reference | both |  |  |
| `item5inf` | Item detail, 5. No code reference | both |  |  |
| `item6inf` | Item detail, 6. No code reference | both |  |  |
| `item7inf` | Item detail, 7. No code reference | both |  |  |
| `item8inf` | Item detail, 8. No code reference | both |  |  |
| `item9inf` | Item detail, 9. No code reference | both |  |  |
| `itemctrl` | Count of a stack | both | `blocks.c`, `gamewin.c`, `items.cpp` | `craft.c`, `items.c`, `overlay.c`, `shopedit.c`, `sublist.c`, `ui.h` |
| `itemgenr` | Item category | DAT |  |  |
| `iteminfo` | Item detail | both | `blocks.c`, `items.cpp` | `overlay.c` |
| `itemslot` | Item slot art | DAT |  |  |
| `itemx10i` | wide, 10 | both |  |  |
| `itemx11i` | wide, 11 | both |  |  |
| `itemx12i` | wide, 12 | both |  |  |
| `itemx4in` | Item detail, wide, 4 | both |  |  |
| `itemx5in` | wide, 5 | both |  |  |
| `itemx6in` | wide, 6 | both |  |  |
| `itemx7in` | wide, 7 | both |  |  |
| `itemx8in` | wide, 8 | both |  |  |
| `itemx9in` | wide, 9 | both |  |  |
| `itemxinf` | Item detail, wide | both |  |  |
| `itemyinf` | Item detail, tall | both |  |  |
| `itm2genr` | Item category 2 | DAT |  |  |
| `itmsort2` | Sort: Auto, Manual, Recycle Bin | both | `items.cpp` | `items.c` |
| `itmsortw` | Sort: Auto, Manual, Switch | both | `items.cpp` |  |
| `itmstora` | Bag switch | both | `items.cpp` |  |
| `iuse` | Item use: Use, Drop | both | `items.cpp` | `itemsub.c`, `overlay.c` |
| `mnstorag` | Storage Options | both | `rowsio.c` |  |
| `muse` | Item use art | DAT |  |  |
| `storage` | Storage bags (Mog House) | both | `housepage.cpp` |  |
| `storage2` | Storage bags 2 | both | `housepage.cpp` |  |

<a id="actions"></a>

## Magic, abilities and the command menu

Opened from the main menu and from the action menu on the player.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `ability` | Ability list | both | `actlist.cpp` | `cmdmenu.c` |
| `abimenu` | Ability types | both | `actlist.cpp`, `blocks.c`, `mods.h` |  |
| `abiselec` | Ability type pick | both | `actlist.cpp` | `cmdmenu.c` |
| `abisortw` | Ability sort | both | `actlist.cpp`, `emoteio.c`, `emotepage.cpp` |  |
| `actiom10` | variant. No code reference | both |  |  |
| `actionm1` | Command menu | both | `actlist.cpp` |  |
| `actionm2` | Command menu variant. No code reference | both |  |  |
| `actionm3` | variant. No code reference | both |  |  |
| `actionm4` | variant. No code reference | both |  |  |
| `actionm5` | variant. No code reference | both |  |  |
| `actionm6` | variant. No code reference | both |  |  |
| `actionm7` | variant. No code reference | both |  |  |
| `actionm8` | variant. No code reference | both |  |  |
| `actionm9` | variant. No code reference | both |  |  |
| `automato` | Automaton | both | `pupio.c`, `pupio.h` |  |
| `bluehelp` | Blue Mage help | both |  | `bonus.c` |
| `bluepoin` | Blue Mage points | both |  |  |
| `bluequip` | Blue Mage set spells | both | `bluio.c`, `bluio.h` |  |
| `bluesibo` | Blue Mage filter | both | `bluio.c`, `bluio.h` |  |
| `bluinven` | Blue Mage spells held | both | `bluio.c` |  |
| `blusortw` | Blue Magic sort | both | `actlist.cpp` |  |
| `magic` | Spell list | both | `actlist.cpp` | `cmdmenu.c` |
| `magico2w` | Spell icons 2 | code | `actlist.cpp` |  |
| `magiconw` | Spell icons | code | `actlist.cpp` | `xicon.c` |
| `magselec` | Spell type pick | both | `actlist.cpp` | `cmdmenu.c` |
| `mgcmenu` | Magic types (8 rows incl. Trust) | both | `actlist.cpp`, `blocks.c`, `mods.h` |  |
| `mgcsortw` | Spell sort | both | `actlist.cpp` |  |
| `mount` | Mount list | both | `rowsio.c` | `cmdmenu.c` |
| `pupequip` | Puppetmaster attachments | both | `pupio.c` |  |
| `pupinven` | Attachments held | DAT |  |  |
| `pupsibor` | Attachment filter | both | `pupio.c`, `pupio.h` |  |
| `statpup` | Automaton status | both |  |  |
| `subwindo` | Command sub-list | both | `actlist.cpp` | `cmdmenu.c` |

<a id="macros"></a>

## Macros and equip sets

Palettes on the HUD and the editors under Macros.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `macro` | Macro root | both | `macroio.c` | `hotbar.c` |
| `mcr1edit` | Ctrl palette editor | both | `macroio.c` |  |
| `mcr1edlo` | Ctrl editor, wide | both | `macroio.c` |  |
| `mcr1long` | Ctrl palette, wide | both | `macroio.c` | `macro.c` |
| `mcr1pall` | Ctrl palette | both | `blocks.c`, `macroio.c` | `macro.c` |
| `mcr2edit` | Alt palette editor | both | `macroio.c` |  |
| `mcr2edlo` | Alt editor, wide | both | `macroio.c` |  |
| `mcr2long` | Alt palette, wide | both | `macroio.c` | `macro.c` |
| `mcr2pall` | Alt palette | both | `blocks.c`, `macroio.c` | `macro.c` |
| `mcralpha` | Macro title entry | both | `macroio.c` |  |
| `mcrbedit` | Button menu: Copy, Paste, Delete | both | `macroio.c` |  |
| `mcre` | Macro art | DAT |  |  |
| `mcres20` | Equip sets (20) | both | `blocks.c`, `eqsetio.c`, `macroio.c` |  |
| `mcresed` | Set editor: 16 slots | both | `eqsetio.c`, `macroio.c` |  |
| `mcresmn` | Set actions: Edit, Rename, Copy, Paste, Delete, Use Current, Equip, Style Lock | both | `eqsetio.c`, `macroio.c` |  |
| `mcrledit` | Line menu: Copy, Paste, Delete Line | both | `macroio.c` |  |
| `mcrmenu` | Macros: Edit Macro, Edit Equip. Set | both | `blocks.c`, `macroio.c`, `mods.h` |  |
| `mcrmogc` | Bag pick (16 rows) | both | `macroio.c` |  |
| `mcrselec` | Macro books (20) | both | `macroio.c` |  |
| `mcrselop` | Book actions: Mark, Rename, Copy, Paste, Delete | both | `macroio.c` |  |

<a id="party"></a>

## Party and alliance

`0x10202df0` picks the party window by party state.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `alarm` | Alarm sound | both | `partypage.cpp` |  |
| `levelsyn` | Level Sync member list | both | `rowsio.c` | `ask.c`, `overlay.c` |
| `prty1` | Party menu, solo | both | `partypage.cpp` | `social.c` |
| `prty2` | Party menu, member | both | `partypage.cpp` | `social.c` |
| `prty3` | Party menu, leader | both | `partypage.cpp` | `social.c` |
| `prty4` | Alliance: Form, Dissolve | both | `partypage.cpp` |  |
| `prty5` | Languages | code | `partypage.cpp` |  |
| `prty5de` | Languages, German | code | `partypage.cpp` |  |
| `prty5fr` | Languages, French | code | `partypage.cpp` |  |
| `prty5us` | Languages, English | both | `partypage.cpp` |  |
| `prty6` | Party menu, solo, flag on | DAT | `partypage.cpp` |  |
| `prty7` | Party menu, alliance leader | both | `partypage.cpp` |  |
| `prty8` | Distribution: Lottery, Quartermaster | both | `partypage.cpp` |  |
| `prtyjoin` | Invite: Yes, No | both | `blocks.c`, `helpio.c`, `partypage.cpp` | `ask.c`, `overlay.c` |
| `ptw1` | Old party frame. No code reference | both |  |  |
| `ptw2` | old frame. No code reference | both |  |  |
| `ptw3` | old frame. No code reference | both |  |  |
| `ptw4` | old frame. No code reference | both |  |  |
| `ptw5` | old frame. No code reference | both |  |  |
| `ptw6` | old frame. No code reference | both |  |  |

<a id="social"></a>

## Search, friends and messages

The Friend List is the PlayOnline one. See menu-tree.md, sections 2.1 to
2.3.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `acoption` | Mute list: Delete | both |  |  |
| `arealist` | Area list | both |  |  |
| `blklist` | Blacklist | both | `social.cpp` |  |
| `blkmain` | Blacklist: Delete | both | `social.cpp` |  |
| `comgenre` | Comment genre | both | `social.cpp` |  |
| `comment` | Comment entry (3 lines) | both | `bazaario.c` |  |
| `commenu` | Communication: Friend List, Emote List | both | `blocks.c`, `mods.h` | `social.c` |
| `emosortw` | Emote sort | DAT |  |  |
| `emote` | Emote list | both | `emoteio.c`, `emotepage.cpp` |  |
| `flistmai` | Friend List: To List, Messages, Online Stat. | both | `blocks.c`, `social.cpp` | `social.c` |
| `flmes` | Friend actions | both | `social.cpp` |  |
| `friend` | Friends | both | `social.cpp` |  |
| `mes1rcv` | Message: Reply, Ignore, Leave Unread | both | `social.cpp` |  |
| `mes2frnd` | Friend request: Accept, Decline, Ignore | both | `social.cpp` |  |
| `mes3send` | Compose message | DAT |  |  |
| `msglist` | PlayOnline messages | both | `social.cpp` |  |
| `olstat` | Online status: Online, Away, Invisible | both | `rowsio.c` |  |
| `oplev` | Privacy level. No English layout | code |  |  |
| `polwindo` | PlayOnline window art | DAT |  |  |
| `sc_item` | Search art | code |  |  |
| `sc_item_` | Search art | code |  |  |
| `scchar` | Level range | both | `social.cpp` |  |
| `sccomite` | Comment: item | both | `social.cpp` |  |
| `sccomls` | Comment: linkshell | both | `social.cpp` |  |
| `sccompar` | Comment: party | both | `social.cpp` |  |
| `scindex` | Search art | DAT |  |  |
| `scmlev` | Master level range | both | `social.cpp` |  |
| `scname` | Name entry | both | `social.cpp` |  |
| `scoption` | Result actions: Tell, Request, Send Message, Invite | both | `social.cpp` |  |
| `scresult` | Results | both | `blocks.c`, `social.cpp` |  |
| `scsibori` | Refine | both | `social.cpp` |  |
| `searchjo` | Job pick | both | `social.cpp` |  |
| `searchle` | Rank pick | both | `social.cpp` |  |
| `searchma` | Search menu (17 filters) | both | `social.cpp` | `social.c` |
| `searchna` | Nation pick | both | `social.cpp` |  |
| `searchra` | Race pick | both | `social.cpp` |  |
| `titlehan` | Title or handle | both | `social.cpp` |  |

<a id="linkshell"></a>

## Linkshells

Shells, pearls, members and creation.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `link1` | New shell: Name, Drop | both | `lspage.cpp` |  |
| `link10` | Member: Tell | both | `blocks.c`, `lspage.cpp` |  |
| `link11` | Name and colour | both | `lspage.cpp` |  |
| `link12` | Member list | both | `blocks.c`, `lspage.cpp` |  |
| `link13` | Set as No. 1, No. 2, Drop | both | `lspage.cpp` |  |
| `link14` | Drop | DAT | `lspage.cpp` |  |
| `link2` | Shell: List, Equip, Create Pearl | both | `lspage.cpp` |  |
| `link3` | Sack: List, Equip, Create Pearl | both | `lspage.cpp` |  |
| `link4` | Pearl: List, Equip | both | `lspage.cpp` |  |
| `link5` | Shell list (NPC) | both | `blocks.c`, `lspage.cpp` | `social.c` |
| `link6` | Linkshell list | both | `blocks.c`, `lspage.cpp` | `social.c` |
| `link7` | Member: Tell, To Sack, Kick | both | `blocks.c`, `lspage.cpp` |  |
| `link8` | Member: Tell, To Pearl, Kick | both | `blocks.c`, `lspage.cpp` |  |
| `link9` | Member: Tell, Kick | both | `blocks.c`, `lspage.cpp` |  |
| `lnowin` | Linkshell number | both |  |  |
| `lscswin` | Language filter for link5 | both |  |  |

<a id="trade"></a>

## Trade and bazaar

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `bazaar` | Bazaar: Set Prices, Edit Comment | both | `bazaario.c` | `bazaar.c` |
| `gift` | Trade to an NPC | both | `blocks.c`, `tradepage.cpp` | `overlay.c` |
| `handover` | Hand over (guess) | both | `helpio.c` |  |
| `money` | Gil shown | both | `blocks.c`, `postio.c`, `tradepage.cpp` | `overlay.c` |
| `moneyctr` | Gil entry | both | `gamewin.c`, `tradepage.cpp` | `bazaar.c`, `sublist.c`, `trade.c`, `ui.h` |
| `trade` | Trade: 8 slots and gil | both | `blocks.c`, `helpio.c`, `tradepage.cpp` | `overlay.c`, `trade.c` |
| `trddummy` | Trade placeholder | both | `tradepage.cpp` |  |

<a id="map"></a>

## Map

Row 12 of page 1 outside the Mog House.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `map0` | Map: Markers, Wide Scan, Change Map | both | `mapio.c`, `mapio.h` |  |
| `mapat` | Map art | DAT |  |  |
| `mapframe` | Map frame | both | `mapio.c` |  |
| `maphp` | Map art | DAT |  |  |
| `maplist` | Map pick | both | `mapio.c` |  |
| `mapscan` | Track, Remote Scan | both | `mapio.c` |  |
| `mapsg` | Map art | DAT |  |  |
| `mapv1` | Markers, Wide Scan | DAT |  |  |
| `mapv2` | Mark, Markers, Rename | both | `mapio.c` |  |
| `mapv3` | Marker list | both | `mapio.c` |  |
| `markblue` | Marker art | DAT |  |  |
| `marker` | Marker art | DAT |  |  |
| `markgree` | Marker art | DAT |  |  |
| `markred` | Marker art | DAT |  |  |
| `scanlist` | Scan results | both | `mapio.c` |  |

<a id="region"></a>

## Region Info

The game draws the leaf pages. Touch only gives them keys.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `aht0` | Aht Urhgan art | DAT |  |  |
| `aht1` | Aht Urhgan art | DAT |  |  |
| `allied` | Allied notes | both | `partypage.cpp` |  |
| `beseige1` | Besieged | both |  |  |
| `beseige2` | Besieged 2 | both |  |  |
| `camparea` | Campaign areas | both |  |  |
| `campresu` | Campaign results | both |  |  |
| `campsan` | Campaign | both |  |  |
| `cnqframe` | Conquest frame | both | `mods.h` |  |
| `colopoin` | Colonization points | both |  |  |
| `colorank` | Colonization rank | both |  |  |
| `colorbal` | Colour balance art | DAT |  |  |
| `coloresu` | Colonization results | both |  |  |
| `conq2rul` | Conquest rules | DAT |  |  |
| `conq3pts` | Conquest points | both |  |  |
| `conq4ord` | Conquest order | DAT |  |  |
| `conq5grp` | Conquest groups | DAT |  |  |
| `conq6sta` | Conquest status | both |  |  |
| `conquer1` | Conquest | both |  |  |
| `imperial` | Imperial standing | both |  |  |
| `region` | Conquest, Besieged, Campaign, Colonization | both | `regionpage.cpp` | `region.c`, `ui.h` |

<a id="journal"></a>

## Missions, quests and key items

Rows are drawn by code from game state.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `evitem` | Key items (8 rows) | both | `rowsio.c` | `overlay.c`, `statmenu.c`, `status.c` |
| `evitem01` | Key items, second kind | both | `yesnoio.c` |  |
| `miss00` | Mission list | both | `journalio.c` |  |
| `missionm` | Mission groups | both | `blocks.c`, `journalio.c`, `mods.h` |  |
| `missiton` | Mission art | DAT |  |  |
| `quest` | Quest art | DAT |  |  |
| `quest00` | Quest areas | both | `journalio.c` |  |
| `quest01` | Quest list | both | `journalio.c` |  |
| `quset` | Quest art | DAT |  |  |

<a id="synth"></a>

## Synthesis

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `cmbhlst` | History | both | `synthio.c` |  |
| `cmbhwin` | Favorite, Unfavorite | both | `synthio.c` |  |
| `cmbmenu` | Synthesis: Crystal, History | both | `synthio.c` | `craft.c`, `overlay.c` |
| `resyn` | Synthesis result | code |  | `ask.c`, `overlay.c` |
| `resynde` | result, German | code |  |  |
| `resynfr` | result, French | code |  |  |
| `resynus` | result, English | both |  | `ask.c`, `overlay.c` |

<a id="moghouse"></a>

## Mog House

Row 12 of page 1 at home.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `bankmenu` | Bank menu | both | `gamewin.c`, `layoutpage.cpp` |  |
| `furnitur` | Furniture art | DAT |  |  |
| `jobchang` | Change Jobs: Main, Support | both | `jobio.c`, `jobpage.cpp` |  |
| `jobcsel` | Job grid | code | `jobio.c` |  |
| `jobcselu` | Job grid (22) | both | `jobio.c` |  |
| `mogcont` | View House bags | both | `housepage.cpp` | `items.c`, `overlay.c` |
| `mogdoor` | Door: where to go | both | `rowsio.c` |  |
| `mogext` | Mog House menu away from home | both |  |  |
| `myroom` | Mog House menu | both | `blocks.c`, `gardenio.c`, `hub.cpp`, `layoutio.c`, `mods.h` |  |
| `plnt1` | Flowerpot | both | `gamewin.c`, `gardenio.c`, `gardenio.h`, `layoutpage.cpp` |  |
| `plnt2` | Flowerpot | both | `gardenio.c` |  |
| `plnt3` | Flowerpot | both | `gardenio.c` |  |
| `plnt4` | Flowerpot | both | `gardenio.c` |  |
| `plnt5` | Flowerpot | both | `gardenio.c` |  |
| `plnt6` | Flowerpot | both | `gardenio.c`, `gardenio.h`, `layoutpage.cpp` |  |
| `rem1line` | Remodel style art | DAT |  |  |
| `rem2line` | Remodel style art | DAT |  |  |
| `rem3line` | Remodel style art | DAT |  |  |
| `rem4li2` | Remodel styles 2 | both | `remodelio.c` | `talk.c` |
| `rem4line` | Remodel styles | both | `remodelio.c` | `talk.c` |
| `rmlo1` | Layout | both | `gamewin.c`, `gamewin.h`, `layoutio.c`, `layoutio.h` |  |
| `rmlo2` | Layout: furniture | both | `layoutio.c`, `layoutio.h` |  |
| `rmlo3` | Layout art | DAT |  |  |
| `rmlo4` | Layout: mannequin | both | `layoutio.c`, `layoutio.h` |  |
| `rmpost` | Delivery, Locker, Exit. No code reference | both |  |  |
| `roomlist` | Room list | both | `rowsio.c` |  |
| `roommenu` | Room menu | code |  |  |

<a id="npc"></a>

## NPCs and town services

Opened by an NPC or event, not by the main menu.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `armsort` | Armor types | both | `blocks.c` |  |
| `auc1` | Auction House | both | `auctionio.c` |  |
| `auc2` | Auction House 2 | both | `auctionio.c` |  |
| `auc3` | Auction House 3 | both | `auctionio.c` |  |
| `auc4` | Auction House 4 | both | `auctionio.c` |  |
| `aucammo` | Ammo | both | `auctionio.c` |  |
| `aucarmor` | Armor | both | `auctionio.c` |  |
| `aucfood` | Food types | both | `auctionio.c` |  |
| `auchisto` | Price history | both | `auctionio.c` |  |
| `aucitem` | Auction item | both | `auctionio.c` |  |
| `auclist` | Auction list | both | `auctionio.c` |  |
| `aucmagic` | Scrolls | both | `auctionio.c` |  |
| `aucmater` | Materials | both | `auctionio.c` |  |
| `aucmeals` | Food | both | `auctionio.c` |  |
| `aucweapo` | Weapons | both | `auctionio.c` |  |
| `aucyn` | Auction yes/no | DAT | `yesnoio.c` |  |
| `bank` | Storage NPC list | both | `listcard.cpp`, `listio.c`, `listio.h` | `items.c`, `itemsub.c`, `overlay.c` |
| `chocobat` | Chocobo art | DAT |  |  |
| `chocobor` | Chocobo racing | both | `chocoio.c`, `chocoio.h` |  |
| `choconor` | Chocobo art | DAT |  |  |
| `chocopc` | Chocobo art | DAT |  |  |
| `dead` | K.O.: return to home point | both | `monio.c`, `yesnoio.c`, `yesnoio.h` | `tray.c` |
| `delivery` | Delivery Box | both | `postio.c` |  |
| `fe_equip` | Fellow equipment | both | `ascendio.c`, `ascendio.h` |  |
| `fe_inven` | Fellow items | both |  |  |
| `fe_main` | Fellow menu | both | `ascendio.c`, `ascendio.h` |  |
| `fellow` | Adventuring Fellow | DAT |  |  |
| `fp_cat` | Fellow categories | both | `ascendio.c`, `ascendio.h` |  |
| `fp_cat2` | Fellow categories 2 | both | `ascendio.c`, `ascendio.h` |  |
| `fp_help` | Fellow help | DAT |  |  |
| `fp_info` | Fellow info | both |  |  |
| `guildsho` | Guild shop | both | `blocks.c`, `shopio.c` |  |
| `loot` | Treasure pool | both | `rowsio.c` |  |
| `lootope` | Treasure pool actions | both | `rowsio.c` |  |
| `mogpost` | Receive, Send | both | `postio.c`, `postpage.cpp` |  |
| `mp_abisc` | Ability set | both |  |  |
| `mp_cost` | Instinct cost | DAT |  |  |
| `mp_cstm` | Monster pick | both | `monio.c`, `monio.h` |  |
| `mp_dead` | Monster K.O. | both | `monio.c`, `monio.h` |  |
| `mp_help` | Monstrosity help | DAT |  |  |
| `mp_invnt` | Monster items | both | `monio.c`, `monio.h` |  |
| `mp_kncst` | Known instincts | both |  |  |
| `mp_mnabi` | Monster abilities | both | `actlist.cpp`, `actlist.hpp`, `blocks.c`, `monio.h` |  |
| `mp_mncst` | Instincts | both |  |  |
| `mp_mnnm` | Monster name | both | `monio.c` |  |
| `mp_mntp2` | Monster types | both | `monio.c` |  |
| `mp_pmode` | Play mode | both | `blocks.c` |  |
| `mp_stat` | Monstrosity status | both |  |  |
| `mp_stwin` | Monstrosity status art | DAT |  |  |
| `post` | Send grid | DAT | `postio.c` |  |
| `post1` | Delivery actions | both | `postio.c` |  |
| `post2` | Take, Drop, Return | both | `postio.c` |  |
| `prvdungp` | Private dungeon | code |  |  |
| `prvdunsi` | Private dungeon | code |  |  |
| `query` | NPC choice | both | `helpio.c`, `rowsio.c` | `choice.c`, `ui.h` |
| `race1` | Race art | code |  |  |
| `race2` | Race art | code |  |  |
| `race3` | Race art | code |  |  |
| `race4` | Race art | code |  |  |
| `race5` | Race art | code |  |  |
| `race6` | Race art | code |  |  |
| `race7` | Race art | code |  |  |
| `race8` | Race art | code |  |  |
| `racecard` | Race card | both | `chocoio.c`, `chocoio.h` |  |
| `ranking` | Rankings | both | `listio.c`, `listio.h` |  |
| `shop` | Shop | both | `blocks.c`, `shopio.c` | `bazaar.c` |
| `shopbuy` | Buy | both | `shopio.c`, `yesnoio.c` |  |
| `shopmain` | Shop: Buy, Sell | both | `blocks.c`, `shopio.c` |  |
| `shopsell` | Sell | both | `auctionio.c`, `shopio.c`, `yesnoio.c` | `bazaar.c` |
| `stringdl` | Recipient name | both | `sendio.c` |  |
| `wepsort` | Weapon types | both | `blocks.c` |  |

<a id="config"></a>

## Config

13 pages. Every setting is listed in menu-tree.md, section 2.4.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `cfilter` | Chat Filters | both | `settings.cpp` |  |
| `conf1` | Keyboard | code |  |  |
| `conf11l` | Log, large | both | `settings.cpp` |  |
| `conf11m` | Log | both | `settings.cpp` |  |
| `conf11s` | Log, small | both | `settings.cpp` |  |
| `conf12wi` | Misc. 3 | both | `settings.cpp` |  |
| `conf13wi` | Misc. 4 | both | `settings.cpp` |  |
| `conf1us` | Keyboard, English. No code reference | DAT |  |  |
| `conf1win` | Keyboard. No code reference | code |  |  |
| `conf2win` | Gameplay | both | `settings.cpp` |  |
| `conf3win` | Misc. | both | `settings.cpp` |  |
| `conf4` | Global | both | `settings.cpp` |  |
| `conf5m` | Windows: Shared, 1, 2 | both | `settings.cpp` |  |
| `conf5w1` | Window 1 | both | `settings.cpp` |  |
| `conf5w2` | Window 2 | both | `settings.cpp` |  |
| `conf5win` | Windows, shared | both | `settings.cpp` |  |
| `conf6win` | Misc. 2 | both | `settings.cpp` |  |
| `conf7` | Mouse and camera | both | `settings.cpp` |  |
| `config` | Config root | code | `settings.cpp` |  |
| `configwi` | Config list | both | `blocks.c`, `mods.h`, `settings.cpp` | `config.c` |
| `conftxtc` | Font Colors | both | `settings.cpp` |  |
| `fxfilter` | Effects | both | `settings.cpp` |  |
| `hpcol` | HP colours | both | `settings.cpp` |  |
| `ncol` | Name colours | both | `settings.cpp` |  |
| `textcol1` | Colour samples | both | `settings.cpp` |  |
| `textcol2` | Colour samples 2 | both | `settings.cpp` |  |
| `textcol3` | R, G, B sliders | both | `settings.cpp` |  |

<a id="keys"></a>

## Key and pad config

Little use on a phone.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `abxy360` | Pad button art | DAT |  |  |
| `buttonto` | Pad button art | DAT |  |  |
| `k1assign` | Key assign 1 | both |  |  |
| `k2assign` | Key assign 2 | both |  |  |
| `key1top` | Key tops 1 | both |  |  |
| `key1topu` | Key tops 1, English | both |  |  |
| `key2top` | Key tops 2 | both |  |  |
| `keylayou` | Key layout | both |  |  |
| `keytop` | Key top art | DAT |  |  |
| `keytophd` | Key top art, HD | DAT |  |  |
| `keytops3` | Key tops 3 | both |  |  |
| `lrbutton` | Pad button art | DAT |  |  |
| `ps2butto` | Pad button art | DAT |  |  |
| `xlbutton` | Pad button art | DAT |  |  |

<a id="help"></a>

## Help Desk

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `faqmain` | Q&A results | both | `helpio.c` |  |
| `faqsub` | Help Desk list | both | `helpio.c`, `helpio.h` | `supportdesk.c` |
| `guide00` | Adventuring Primer | both | `helpio.c` |  |
| `guide01` | Adventuring Primer 2 | both | `helpio.c` |  |

<a id="prompts"></a>

## Prompts

Shared yes/no and OK boxes.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `comyn` | Yes/no | both | `auctionio.c`, `yesnoio.c` | `ask.c`, `overlay.c` |
| `confyn` | Yes/no | both | `yesnoio.c` | `ask.c`, `overlay.c` |
| `marubatu` | Yes/no marks (art) | DAT |  |  |
| `ok` | OK | both | `layoutio.c`, `yesnoio.c`, `yesnoio.h` | `nameplate.c` |
| `sortyn` | Sort yes/no | both | `yesnoio.c` | `ask.c`, `overlay.c` |
| `yesno` | Yes/no art | DAT | `yesno.cpp`, `yesnoio.c`, `yesnoio.h` |  |

<a id="lobby"></a>

## Lobby and character creation

Before the world. direct_login.h answers the first prompts.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `chdummy` | Zoning screen | both |  | `loading.c`, `title.c`, `tray.c` |
| `chfwin` | Character frame | code |  | `charsel.c` |
| `chmkface` | Create: face | code |  |  |
| `chmkhair` | Create: hair | code |  |  |
| `chmkjobs` | Create: job | code |  |  |
| `chmkname` | Create: name | code |  |  |
| `chmkpass` | Create: password | code |  |  |
| `chmkrace` | Create: race | code |  |  |
| `chmkserv` | Create: world | code |  |  |
| `chmksize` | Create: size | code |  |  |
| `chmktown` | Create: nation | code |  |  |
| `chscarea` | Create art | DAT |  |  |
| `chscjob` | Create art | DAT |  |  |
| `chsclev` | Create art | DAT |  |  |
| `chscnati` | Create art | DAT |  |  |
| `chscrace` | Create art | DAT |  |  |
| `chswin` | Character select | code |  | `charsel.c` |
| `dbnamese` | Name check | code |  | `charsel.c` |
| `hfr1` | Handle art | DAT |  |  |
| `hn1blank` | Handle slot 1, empty | code |  |  |
| `hn1exist` | Handle slot 1 | code |  |  |
| `hn2blank` | Handle slot 2, empty | code |  |  |
| `hn2exist` | Handle slot 2 | code |  |  |
| `hn3blank` | Handle slot 3, empty | code |  |  |
| `hn3exist` | Handle slot 3 | code |  |  |
| `hnbackwi` | Handle back | code |  |  |
| `hncansel` | Handle cancel | code |  |  |
| `hnf999` | Handle art | DAT |  |  |
| `hnhead` | Handle header. No code reference | code |  |  |
| `hnnaming` | Handle name | code |  |  |
| `hnwarnin` | Handle warning | code |  |  |
| `hnyesno` | Handle yes/no. No code reference | code |  |  |
| `installp` | Install | code |  |  |
| `installu` | Install | code |  |  |
| `lobbyps2` | Lobby, console | both |  |  |
| `lobbywin` | Lobby | code |  |  |
| `loby1win` | Title banner | code |  | `lobby.c` |
| `loby2win` | Title menu | code |  | `lobby.c` |
| `lobycwin` | Character list | code |  |  |
| `lobyhelp` | Title help line | code |  | `charsel.c`, `lobby.c` |
| `nation1` | Nation | code |  |  |
| `nation2` | Nation | code |  |  |
| `nation3` | Nation | code |  |  |
| `passinpu` | Password entry | both |  |  |
| `ptc10che` | Check files | code |  |  |
| `ptc1prog` | Patch progress | code |  |  |
| `ptc2warn` | Patch warning | code |  |  |
| `ptc3bar1` | Patch bar | code |  |  |
| `ptc4bar2` | Patch bar 2 | code |  |  |
| `ptc5ok` | Patch OK | DAT |  |  |
| `ptc6yesn` | Patch yes/no | code |  | `charsel.c` |
| `ptc7vup` | Version up | code |  |  |
| `ptc8lice` | Licence | code |  | `boot.c` |
| `ptc9dele` | Delete | code |  |  |
| `ptcbgwin` | Patch background | code |  |  |
| `worldsel` | World pick | code |  |  |

<a id="art"></a>

## Art, fonts and frames

Layouts that hold sprites, not windows. A replacement draws its own and can
ignore these.

| Window | What | Source | Touch | Sqwt |
|---|---|---|---|---|
| `acre` | Art | DAT |  |  |
| `adcre` | Art | DAT |  |  |
| `b1n` | Art | DAT |  |  |
| `bcre` | Art | DAT |  |  |
| `c2icon` | Icons 2 | DAT |  |  |
| `cicon` | Icons | DAT |  |  |
| `corner` | Frame corner | DAT |  |  |
| `jcre` | Art | DAT |  |  |
| `menu2fon` | Menu font | DAT |  |  |
| `mn10font` | Font, 10 px | DAT |  |  |
| `mn8font` | Font, 8 px | DAT |  |  |
| `newtex` | Texture sheet | DAT |  |  |
| `scre` | Art | DAT |  |  |
| `skmr` | Art | DAT |  |  |
| `skmw` | Art | DAT |  |  |
| `slant` | Slant art | DAT |  |  |
| `sndgls` | Art | DAT |  |  |
| `wcre` | Art | DAT |  |  |
| `yubi` | Pointing-hand cursor | DAT |  | `cmdmenu.c` |
