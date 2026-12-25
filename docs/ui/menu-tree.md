# Main menu tree

Retail client, English, build 2026-12-03.

Read from the client, not guessed. Sources:

- Layouts: `ROM/119/51.DAT` (407 English window layouts). Each row in a
  layout carries its sprite label, a help-line id (table 55651) and a
  title id (table 55652). Labels are sprites, so they were rendered and
  read by eye.
- Text tables: 55650 labels, 55651 help lines, 55652 titles, 55653 misc,
  55645/55646/55648 system messages, 55687 command help.
- Code: `FFXiMain.unpacked.dll` build 2026-12-03. Every address below is
  from that build.

Confidence tags:

- **[H]** read straight from client data, or seen in code.
- **[M]** inferred from code that was only partly read.
- **[L]** from names or layout shape only. Treat as a lead.

The full window list is in [windows.md](windows.md).

## How windows work (shared facts)

- Window name: 16 chars, `"menu    xxxxxxxx"` (8-char short name below).
- Open by name: `menu_open(name, 1, 0)` = `0x1015fa10`, thiscall, `ecx =
  0x106229f0` [H]. Close by name: `0x1015ffd0`, same `ecx`, one arg [M].
- A window has a handler object with a vtable. Slot 1 = open, slot 6 =
  input `void (short event, short row)`, event 5 = confirm [H].
- Row states: `win->set_row_state(state, row)` `0x1011a0e0` (5 = grey,
  0xb = normal) [H]. Help line: `0x1011c330`; title: `0x1011c360` [H].
- Strings: `get_string(cat, idx)` cdecl `0x101545b0`. cat 0xe = help
  (55651), 0xd = titles (55652), 0xb = labels (55650), 0xc = 55653,
  9 = 55648, 7 = 55646 [H].
- Many lists are "15 rows of 356 px, text drawn by code" (scresult,
  friend, msglist, blklist, levelsyn...). The rows have no labels in the
  DAT. Content comes from game state.
- Opening a deep window by name alone is risky. Most need their handler
  state set up first. Use the opener functions listed per screen.

Screen kinds used below: **list** (plain rows), **choice** (2-3 buttons,
pick one), **toggle**, **slider**, **grid** (icons), **entry** (text or
number input), **yes/no**, **item list**, **map**, **text list** (code
drawn rows).

---

## 1. The tree

Row id is the id the input handler gets. Rows are in screen order.

### Page 1 `menuwind` (input `0x101418f0`, jump table `0x10141c04`) [H]

| id | Label | Help line | Opens |
|---|---|---|---|
| 1 | Status | View status. | persona mode 1 + `statcom2` |
| 2 | Equipment | Equip weapons and armor. | `equip` |
| 3 | Magic | View spell and song lists. | `mgcmenu` |
| 4 | Items | View current inventory. | `inventor` |
| 10 | Synthesis | View the list of synthesis-related options. | `cmbmenu` |
| 5 | Abilities | View job abilities, weapon skills, etc. | `abimenu` |
| 6 | Party | Organize party settings. | `0x10202df0` picks `prty1..8` |
| 7 | Trade | Trade items or money with current target. | `trade` |
| 8 | Search | Search for other players according to various conditions. | `searchma` |
| 9 | Linkshell | Set up and equip linkshell items. | gate `0x101cda10`, then `0x101e5b40` |
| 11 | Region Info | View the balance of power for each region. | `region` |
| 12 | Map / Mog House | View map of current area. / Open the Mog House menu. | map `0x101f8f20(0)` or `myroom` |

Row 12 swaps label and help by place: "Map" (help 40), "Mog House" (help
41), or grey with help 42 "You cannot open the Mog House menu while in
another person's Mog House." [H]

### Page 2 `socialme` (input `0x1014fe70`, jump table `0x10150148`) [H]

| id | Label | Help line | Opens |
|---|---|---|---|
| 1 | Missions | View list of current missions. | `missionm` |
| 2 | Quests | (help 469) | `/quest` command → `quest00` |
| 3 | Key Items | View list of key items. Key items cannot be traded or dropped. | `/keyitem` → `evitem` |
| 4 | View House | View contents of Mog House, Mog Case, and other such storage. | `mogcont` |
| 5 | Bazaar | (help 472) | `bazaar` |
| 6 | Macros | Edit equipment sets and the user-defined macros in your macro palettes. | `mcrmenu` |
| 7 | Config | Change the game's options. | `configwi` |
| 8 | Help Desk | Search for solutions to past problems or report new instances of trouble. | `0x10218bd0` → `faqsub` |
| 10 | Current Time | Display current time in Vana'diel and on Earth. Also toggles the on-screen clock and weekday display. | `/clock` (log only, no window) |
| 9 | Communication | Display the Friend List and the Emote List. | `commenu` |
| 11 | Shut Down | Log out from FINAL FANTASY XI and PlayOnline. | yes/no `0x10162020` |
| 12 | Log Out | Quit FINAL FANTASY XI and return to title screen. | yes/no `0x101620b0` |

Note: the Shut Down and Log Out help lines look swapped in the client
data itself. Row 11 sprite is "Shut Down", row 12 "Log Out" [H].

### Status → `statcom2` (input `0x1014a2d0`) [H labels, M targets]

Profile · Job Levels · Master Levels · Combat Skl. · Magic Skl. · Craft
Skl. · Currencies · Currencies 2 · Unity · Play Time · Merit Points · Job
Points · Trust Ascension.

- Profile, Job Levels, skills: info screens through a name table at
  `0x103726f0` (`profile` and others) [M].
- Master Levels → `masterle` [H]. Currencies → `0x1022bd30` [M].
- Unity → `ut_menu`: Unity Info · Ranking Info · Unity Lists [H].
- Play Time → runs `/playtime` (log text) [H].
- Merit Points → `levmerit` [H], then `merit1`: Categories (→ `meritcat`
  list, 11 rows) · Mode Switch (→ `merit2`: EXP · Limit Points);
  `merit3`: Raise · Lower; `merityn` yes/no [H].
- Job Points → `jbpcat` (10-row job list with page arrows) [H].
- Trust Ascension: help "View alter ego points and change celestial..."
  [H]; target window not traced.
- The older 6-row `statcom` has no code reference. Unused [H].

### Equipment → `equip` (16-slot grid) [H]

Main, Sub, Ranged, Ammo / Head, Neck, L.Ear, R.Ear / Body, Hands,
L.Ring, R.Ring / Back, Waist, Legs, Feet. Help lines 243-258. Picking a
slot opens an item list.

### Magic → `mgcmenu` [H]

White Magic · Black Magic · Songs · Ninjutsu · Summoning · Blue Magic ·
Geomancy · Trust. Each opens a spell list. Trust lists the alter egos.

### Items → `inventor` (item list, 10 rows) [H]

- Sort menu `itmsortw`: Auto · Manual · Switch. `itmsort2`: Auto ·
  Manual · Recycle Bin.
- Bag switch `itmstora`: Inventory · Mog Safe · Safe 2 · Storage · Mog
  Locker · Satchel · Mog Sack · Mog Case · M.Ward. 1-8 (list).
- On an item `iuse`: Use · Drop. Count picker `itemctrl`.

### Synthesis → `cmbmenu` [H]

Crystal Synthesis · History (→ `cmbhlst` list; `cmbhwin`: Favorite ·
Unfavorite).

### Abilities → `abimenu` [H]

Job Traits · Job Abil. · Weapon Skl. · Ranged Atk. · Mount (→ `mount`
12-row list) · Pet Command. Each is a list (`ability`, 182x200).

### Party → `0x10202df0` picks one window by party state [H labels]

| Window | When [M] | Rows |
|---|---|---|
| `prty1` | solo, flag off | Seek Party · Find Member · Request · View Request · Autogroup · Languages · Alarm Type |
| `prty6` | solo, flag on | Play Solo · Find Member · Request · View Request · Play Solo/Autogroup · Languages |
| `prty2` | member | Member List · Request · View Request · Rearrange · Focus · Distribution · Disband (help: "Leave party.") |
| `prty3` | leader | Find Member · Member List · Request · View Request · Distribution · Chg. Leader · Rearrange · Focus · Rmv. Member · Disband · Alliance · Level Sync |
| `prty7` | alliance leader | as `prty3`, Alliance replaced by Dissolve |
| `prty4` | Alliance sub | Form · Dissolve |
| `prty8` | Distribution | Lottery · Quartermaster |
| `prty5us` | Languages | English · French · German · Japanese · Other |
| `alarm` | Alarm Type | Off + sound 1-7 (8 small buttons) |
| `levelsyn` | Level Sync | 15-row member list |
| `prtyjoin` | invite popup | Yes · No |

Some rows have a grey or second sprite for state (e.g. Chg. Leader →
"Change Leader"). Both prty2 "Leave" and prty3 "Disband" sprites read
"Disband" [H].

### Trade → `trade` [H]

Grid: 8 item slots, a gil field (`numctrl`), OK and Cancel buttons.

### Search → `searchma` — see section 2.1.

### Linkshell [H labels, M states]

| Window | Rows |
|---|---|
| `link1` | Name Link · Drop (new, unnamed shell) |
| `link2`/`link3` | Link List · Equip · Create Pearl (shell / sack holder) |
| `link4` | Link List · Equip (pearl) |
| `link13` | Set as No. 1 · Set as No. 2 · Drop |
| `link14` | Drop |
| `link5`/`link12` | 10-row lists (shells, members) |
| `link7` | Tell · To Sack · Kick |
| `link8` | Tell · To Pearl · Kick |
| `link9` | Tell · Kick |
| `link10` | Tell |
| `link11` | Name entry + R/G/B color sliders + OK/Cancel |
| `lscswin` | View All · Japanese · English · Other |

Openers: `0x101e5c40`, `0x101e5f90`, `0x101e7880`, `0x101e7c10` [H].

### Region Info → `region` [H]

Conquest · Besieged · Campaign · Colonization. Leaves are map and score
screens (`cnqframe`, `conquer1`, `conq2rul`..`conq6sta`, `beseige1/2`,
`imperial`, `campsan`, `camparea`, `campresu`, `allied`, `coloresu`,
`colorank`, `colopoin`) [L].

### Map (row 12 outside the Mog House) [H labels]

- `map0`: Markers · Wide Scan · Change Map.
- `mapv1`: Markers · Wide Scan. `mapv2`: Check/Mark · Markers (place or
  remove) · Change Name. `mapv3`: 10-row marker list with arrows.
- `mapscan`: Track · Remote Scan. `scanlist`: 10-row scan result list.
- `maplist`: map picker list.

### Mog House (row 12 at home) → `myroom` [H]

| Row | Help | Opens |
|---|---|---|
| Storage | Check all items in your Mog Safe and other storage systems. | `storage` list: Mog Safe · Safe 2 · Storage · Mog Locker · Satchel · Mog Sack · Mog Case · M.Ward. 1-8 |
| Delivery Box | Use the delivery system. | `mogpost`: Receive · Send → `delivery`/`post` grids; item actions `post2`: Take · Drop · Return |
| Change Jobs | Change jobs. | `jobchang`: Main Job · Support Job → `jobcselu` (22-job grid) |
| Gardening | Grow plants in flowerpots. | `plnt1..6`: Examine · Sow/Feed Crystal/Harvest · Dry Flowers · Empty Pot · Exit (by pot state) |
| Layout | Rearrange the furniture in your Mog House. | `rmlo1`: Layout · Remove All · Back; `rmlo2`: Rearrange · Remove · Layout · Remove All; `rmlo4` adds Equip (mannequin) |
| Open Mog / Close Mog | Open your Mog House to party and alliance members. | toggle (three sprites) |
| Remodel | Change house style. | style picker [L] |

- `mogext` (Mog House menu away from home): Storage · Delivery Box ·
  Change Jobs [H].
- `rmpost`: Delivery Box · Mog Locker (help says "Read your mail.") ·
  Exit [H].

### Missions → `missionm` [H]

Nations · Zilart · Promathia · Aht Urhgan · Altana · Adoulin · Add-ons.
Each opens `miss00` (8 rows per page, page arrows, text drawn by code).
Add-on story titles in 55652: A Crystalline Prophecy, A Moogle Kupo
d'Etat, A Shantotto Ascension, Rhapsodies of Vana'diel, The Voracious
Resurgence, Coalition assignments. Where RoV and TVR sit (Add-ons or
extra rows added by code) is not confirmed.

### Quests → `/quest` → `quest00` (5 rows) → `quest01` (8 rows per page) [M]

Categories from 55652, each "Current" and "Completed": San d'Oria,
Bastok, Windurst, Jeuno, Other Areas, Outlands, Aht Urhgan, Crystal War,
Abyssea, Adoulin, Coalition (assignments) [H strings, M placement].

### Key Items → `/keyitem` → `evitem` (8 rows) → `evitem01` [L]

Rows drawn by code. Key item names and descriptions are in table 55705
and its language twins [H].

### View House → `mogcont` [H]

Mog Safe · Safe 2 · Storage · Mog Locker · Satchel · Mog Sack · Mog Case
· M.Ward. 1-8. Each opens an item list. Help says items can only be
moved inside the Mog House (or Rent-a-Room for the safe).

### Bazaar → `bazaar` [H]

Set Prices · Edit Comment (→ `comment`: 3 lines of up to 40 letters).

### Macros → `mcrmenu` [H labels, M flow]

- Edit Macro → `mcrselec` (20 macro books, page arrows) → `mcrselop`:
  Confirm/Mark · Change Name · Copy · Paste · Delete → palette editor
  (`mcr1edit`/`mcr2edit` Ctrl/Alt rows of 10, `mcr1long`/`mcr1edlo` wide
  versions) → button menu `mcrbedit`: Copy · Paste · Delete; line menu
  `mcrledit`: Copy Line · Paste Line · Delete Line.
- Edit Equip. Set → `mcres20` (20 sets, page arrows) → `mcresmn`: Edit ·
  Change Name · Copy · Paste · Delete · Use Current · Equip · Style Lock
  → `mcresed` (16-slot grid) → `mcrmogc` (bag picker, 16 rows).

### Config → `configwi` — see section 2.4.

### Help Desk → `faqsub` (text list) [M]

Opener `0x10218bd0` → `[0x106656e8]->0x10217d10` → `menu_open("faqsub")`.
Rows are built at `0x10218160` from table 55648:

Q&A (keyword search; "Entering a space between keywords...") · Help
Desk ("Transferring to the Help Desk.") · Mentor Search · Config
("Transferring to the Config Menu.") · Enable Mentor Status / Disable
Mentor Status · Cancel New Adventurer Status · What is a New Adventurer?
· Adventuring Primer · Back.

`faqmain` (15 rows) holds Q&A results; `guide00`/`guide01` likely hold
the primer [L]. GM call windows `gmtell`, `query` exist [H names].

### Communication → `commenu` (input `0x101ed490`) [H]

- Friend List → `flistmai` — see 2.2.
- Emote List → `0x10226b70(1)` → `emote` (12-row list); `emosortw`:
  Manual (sort).

### Current Time, Shut Down, Log Out — see page 2 table.

---

## 2. Screens that get their own design

### 2.1 Search

**Menu `searchma`** (title "Search"; input `0x1020ea50`, jump table
`0x1020eca0`) [H rows and targets]:

| id | Label | Help | Action |
|---|---|---|---|
| 1 | Area | Search for people by area. | area list object `[0x10665678]` → `0x10210580` (`arealist`) |
| 2 | Name | Search for people by name. | `scname`: name entry + Search · Cancel |
| 3 | Job | Search for people by job. | `searchjo`: 22 jobs WAR..RUN |
| 4 | Country | Search for people by allegiance. | `searchna`: San d'Oria · Bastok · Windurst |
| 5 | Race | Search for people by race. | `searchra`: Hume · Elvaan · Tarutaru · Mithra · Galka |
| 6 | Level | Search for people by level. | `scchar`: min and max level entry + Search · Cancel |
| 17 | Master Level | Search for people by master level. | `scmlev`: min and max |
| 7 | Rank | Search for people by mission rank. | `searchle`: rank 1-10 |
| 16 | Request | Search for players currently requesting to join. | runs search, flag `0x10000000` |
| 14 | Unity | Designate a Unity and perform a search. | `[0x10665678]->0x10210ab0(0,0)` (Unity pick) |
| 8 | Friend | Search for people on your Friend List. | runs search, friend mode |
| 9 | Linkshell | Search for people in your current linkshell group. | gets equipped LS 1 (`0x100e9960`), runs search |
| 15 | Linkshell 2 | ... current linkshell 2 group. | same with LS 2 |
| 10 | Ballista | ... entered, or currently participating in Ballista. | runs search, flag `0xf0000` |
| 13 | Monstrosity | Search for monipulators ready to be engaged in belligerency. | `[0x10665678]->0x10210920` |
| 11 | Comment | Search for people by comment. | `[0x1066567c]->0x1020eed0(1)` |
| 12 | Edit Comment | Edit your search comment. | `[0x1066567c]->0x1020eed0(0)` |

Rows with a grey sprite: Master Level, Request, Unity, Friend, Linkshell,
Linkshell 2, Ballista (greyed when not usable) [H].

**Area list** `arealist` (title "Search by Area", 5 visible rows, drawn
by code). Help lines: "Select area to search.", "Search all areas.",
"Search current region." [H]. Row contents beyond that not traced [L].

**Comment search and edit** (`comgenre` → sub-genre) [H labels]:

- `comgenre`: EXP Party · Battle Content · Missions & Quests · Item ·
  Linkshell · Looking for Friends · Others (colored dots).
- `sccompar` (party types): Seek Party · Find Member · Other.
- `sccomite` (item): Want to Sell · Want to Buy · Other.
- `sccomls` (linkshell): Looking for LS · Recruiting · Other.
- The comment itself is 3 lines (`/seacom [line] "text"`, help 50 says
  40 letters per line) [H].

**Refine** `scsibori`: same filters as the menu (Area, Name, Job,
Country, Race, Level, Master Level, Rank, Request, Unity, Friend,
Linkshell, Linkshell 2, Ballista, Comment) applied to current results
[H labels]. Opened from the result list [H].

**Text command** (55687, [H]): `/search [param]` with all, inv, rec, away,
friend, linkshell, linkshell 2, [country], [PC name], [area abbrev],
[job], [race], region, home, area, Ballista, level min<max, rank
min<max, Unity, mlevel. No param = current area.

**Running a search** [M]:

- `0x1020c0e0` thiscall on the search object `[0x1066564c]`. Mode in
  `+0x58` (0..8), query params at `+0x5c`. It sends the request through
  one of `0x100e1c80`, `0x100e2ab0`, `0x100e3000`, `0x100e2df0`,
  `0x100e2bb0`, `0x100e2c50` (one per mode) with callback `0x1020c340`.
- The search object is also the result window handler. Vtable
  `0x1033ca90`, size 0x928, built by `0x1020cc10` (called from
  `0x101d2880`).

**Result list** `scresult` (15 rows x 356 px, drawn by code). Row
builder `0x1020be50` (vtable slot 30) [M]:

| Column | Source |
|---|---|
| Status icon | chosen from flag bits at entry `+0x34` (0x4000, 0x400, 0x800, 0x100, 0x20, 0x8000, 0x10000000, bit 0); color by GM or mentor class bits `0xe0000` |
| Extra icon | if flag 0x10: icon from `+0x38` bits 4-7 |
| Name | entry `+0x04` |
| Area | zone id `+0x2c` (u16), name via `0x101cd2d0`. Skipped when it equals a stored current zone |
| Job / level | `+0x30` (u16), shown only for some flags or mode 2 |

Which flag means seeking party, anon, away, mentor or new adventurer is
not decoded. The `/search` params (inv, rec, away) and help 601 (mentor
note on mentor rows) show those states exist [H]. A note "(the list of
people found has been truncated)" is shown when capped [H].

**Sort:** no sort control exists in any search layout or help line.
Order is whatever the reply gives [M].

**Actions on a result.** Result input `0x1020d960` (slot 23) [H]:

- `scoption`: Tell ("Chat in tell mode.") · Request ("Express desire to
  join another's party.") · Cancel Request · Send Message ("Send friend a
  PlayOnline message.") · Invite ("Invite selected character to join
  your party.").
- If the entry has flag `0x20000000` (a muted player) it opens
  `acoption`: Delete ("Remove from the Mute list."). The result window
  doubles as the Mute List (title 189) [M].
- Other key → `scsibori` (Refine) [H].

There is no "Check" or "Add friend" action on a search result in this
client [H]. Friend requests go through `/befriend` (see 2.2).

### 2.2 Friend List

This is the PlayOnline friend list, keyed by POL handle, not the game
character [H: help 330 "Use the PlayOnline viewer's Friend List
functions."].

**Main `flistmai`** (title "Friend List"; input `0x101ed350`) [H]:

| id | Label | Help | Action |
|---|---|---|---|
| 1 | To List | Edit Friend List. | `[0x1066483c]->0x101ecd30(0)` → `friend` list |
| 2 | Messages | View PlayOnline messages. | `[0x10664c74]->0x102022f0(0,0,0)` → `msglist` |
| 3 | Online Stat. | Change your online status. | `olstat` |

If Messages fails it logs 55646:122 "Cannot do that action while
processing another PlayOnline message." [H]

**List `friend`** (15 rows x 356 px, no title, drawn by code) [M]:

- Entry getter `0x101ec3c0(index)`. Entries hold a 64-bit id at
  `+0x28/+0x2c` and a status byte at `+0x80` [M].
- Rows show the handle and a status icon [L]. Help 44 "Toggle display of
  this category of friends." means rows are grouped by category with
  collapsible headers [M].
- Zone and job are not part of the friend row. To see a friend's game
  character, zone and job, use Search → Friend. That needs the friend to
  have Config → Misc. → Character Information set to Show (help 167:
  "Make FINAL FANTASY XI character data public for party searches and
  Friend List searches.") [H text, M link].

**Row actions `flmes`** (handler `0x101ed0a0`) [H labels]:

- Tell: puts `/tell <name> ` in the chat input (`'%s %s '` with `/tell`)
  [H].
- Send Message: compose a POL message, `0x10201270(entry)` [M].
- View Messages: messages from that friend, `0x102022f0(entry, ...)` [M].
- Rows are greyed by the friend's status byte (`0x101ecf50`) [M].
- A fourth branch calls `0x100e83d0` with callback `0x101ed200`; help 267
  "View away message." fits [L].

**Online status `olstat`** (input `0x101ed3e0`) [H]: Online · Away ·
Invisible (icon buttons). Help also has Busy (364), not in the window.

**Privacy level**: help 263 "Change your privacy level." and levels 366-368
("Lv. 1: Friends playing FINAL FANTASY XI.", "Lv. 2: All friends on your
Friend List.", "Lv. 3: Everyone who has you on their Friend List.") and a
handler (vtable `0x1033ade8`, input `0x101ed450`) exist, but the `oplev`
layout is missing from the English DAT and no code opens it. Not
reachable in English [M].

**Add and remove** [H unless marked]:

- Add: `/befriend [PC_name]` sends a "Let's be friends!" PlayOnline
  message. It fails if the person is already listed.
- The other side gets `mes2frnd`: Accept · Decline · Ignore Sender ·
  Leave Unread.
- Limit: 200 friends (55646:121).
- Remove: no remove row found in `flmes` or `flistmai`. How removal works
  is not confirmed.

### 2.3 Messaging

What this client has [H unless marked]:

| Feature | How |
|---|---|
| Tell | `/tell name text`; Tell rows in Friend List, search results, linkshell member menus, chat-line menu. Reply: `/Reply to tell` key (55650:130). |
| PlayOnline messages (mail) | Friend List → Messages → `msglist` (15 rows). Open one: `mes1rcv`: Reply · Ignore Sender · Leave Unread · Exit. Friend request: `mes2frnd`. Compose: `mes3send`: Send · Cancel (no code reference found [M]). Line view `msgline`. |
| Ignore List (POL) | "Ignore Sender" in message view adds the sender ("Added name to Ignore List.") |
| Blacklist (game) | `/blacklist [list\|add\|delete] name`. "This is different from the Friend List menu's Ignore List." List `blklist` (15 rows, title "Blacklist") + `blkmain`: Delete. Opener `0x101e05d0` (from the command at `0x1007c7b0`). |
| Mute List | Assist channel mute. "Mute Player" on chat lines; viewed in the search result window, `acoption`: Delete. "No characters are currently muted." |
| Chat-line menu `charlnk` | Tell · Request · Cancel Request · Copy to Clipboard · Search · Target · Warn Player · Thumbs Up · Mute Player. Opened from the log (`0x10138d30`, `0x10139720`). |
| Linkshell message | `/lsmes` (view), `/lsmes set "text"`, `/lsmes clear`, `/lsmes level ls\|ps\|all`. No window; shown in the log. "No linkshell message exists." |
| Party invite | Popup `prtyjoin`: Yes · No (opened by `0x10207ae0`). Sound: Party → Alarm Type. Send: `/pcmd add` or party menu Find Member. Flags: `/invite on\|off`, `/autogroup on\|off`. |
| Request to join | Party menu Request (acceptance mode) and View Request; search result Request / Cancel Request. |
| Alliance | Party → Alliance → Form · Dissolve. `/acmd`. |
| Spam filters | Chat filters "Tell messages deemed spam", "Shout/Yell messages deemed spam"; Misc. 4 Term Filter. |

### 2.4 Config

**Menu `configwi`** (title "Config"; input `0x10197e30`, jump table
`0x10197f64`; builder `0x101aa420`) [H]:

| Screen order | id | Label | Help | Opens |
|---|---|---|---|---|
| 1 | 1 | Gameplay | Adjust in-game settings exclusive to FINAL FANTASY XI. | `conf2win` |
| 2 | 2 | Chat Filters | Adjust the filter settings for text in the log window. | `cfilter` |
| 3 | 3 | Font Colors | Adjust the color of different types of text in the log window. | `conftxtc` |
| 4 | 4 | Windows | Adjust log window settings. | `conf5m` |
| 5 | 10 | Log | Designate which messages appear in which window. | `conf11m` |
| 6 | 5 | Misc. | Adjust miscellaneous settings for FINAL FANTASY XI. | `conf3win` |
| 7 | 6 | Misc. 2 | Adjust other miscellaneous settings... | `conf6win` |
| 8 | 11 | Misc. 3 | Adjust further miscellaneous settings... | `conf12wi` |
| 9 | 12 | Misc. 4 | Adjust yet more miscellaneous settings... | `conf13wi` |
| 10 | 7 | Effects | Remove onscreen battle effects to improve frame rate. | `fxfilter` |
| 11 | 8 | Mouse/Cam. | Adjust the mouse and camera settings. | `conf7` |
| 12 | 9 | Global | Adjust global options that affect all of PlayOnline. | `conf4` |
| 13 | 13 | Gamepad | Boots up the FINAL FANTASY XI GAMEPAD Config program. | `0x101be220` (outside program) |

Setting labels below were read off the rendered page backgrounds [H].
Slider ranges and stored values were not traced.

**Gameplay** `conf2win` (banner "Game Settings"):

| Setting | Type | Choices |
|---|---|---|
| Controls: Auto-target during battle | toggle | ON · OFF |
| Sound: Sound Effects Volume | slider | Min–Max |
| Sound: Music Volume | slider | Min–Max |
| Gamma Adjustment: Red, Green, Blue | 3 sliders | Min–Max |
| Inventory: Sort | toggle | ON · OFF ("Automatically sort items as they enter your inventory.") |
| Inventory: Type | choice | Type 1 (by category) · Type 2 (by name, stack) |

**Chat Filters** `cfilter` (title "Chat Filters"; 14 rows per page, 55
entries, each a toggle). Label table `0x1037aaf0`, 55 x {u16 filter id,
u16 label index in 55650}:

Say · Tell · Party · Linkshell · Linkshell 2 · Assist J · Assist E · Unity
· Emotes · Shout · Yell · Special actions started on/by you · Special
action effects on/by you · Attacks by you · Missed attacks by you ·
Attacks you evade · Damage you take · (the same six for party, allies,
foes, others) · Special actions started on/by NPCs · Special action
effects on/by NPCs · Attacks by NPCs · Missed attacks by NPCs · Others'
synthesis and fishing results · Lot results · Campaign-Related Data ·
Tell messages deemed spam · Shout/Yell messages deemed spam ·
Job-specific emote · Messages from alter egos · System Lv. 1 ("Check"
notices) · System Lv. 2 (Bazaar notices) · System Lv. 3 (Countdowns).

**Effects** `fxfilter` (title "Effects"; 18 toggles, table `0x1037abd0`):
All effects during battle · You→you · You→monster · You→party · You→non-
party PC · Monster→you · Monster→monster · Monster→party · Monster→non-
party PC · Party→you · Party→monster · Party→party · Party→non-party PC ·
Non-party PC→you · Non-party PC→monster · Non-party PC→party · Non-party
PC→non-party PC · Screen shaking.

**Font Colors** `conftxtc`: Chat · For Self · For Others · System ·
Default.
- Chat, Self, Others, System open `textcol1` (11-row list of sample
  lines). Items (55650 63-87): Say, Shout, Tell, Party, Linkshell,
  Linkshell 2, Unity, emote, Friend List message, NPC text; HP recover,
  damage, buff, debuff, no effect, miss (for you, then for allies); spell
  start, call for help, craft skill-up [H strings, M grouping].
- A sample opens `textcol3`: R, G, B sliders + OK · Cancel.
- Default: yes/no reset.

**Windows** `conf5m`: Shared · Window 1 · Window 2.

- Shared `conf5win` (banner "Window Settings (Shared)"):

| Setting | Type | Choices |
|---|---|---|
| Log Window: Multi-window | choice | Vertical · Horizontal · OFF |
| Log Window: Timestamp | choice | 00:00 · 00:00:00 · OFF |
| Window Type | choice | 1-8 |
| Window Effect | toggle | ON · OFF |

- Window 1 `conf5w1`, Window 2 `conf5w2` (same layout):

| Setting | Type |
|---|---|
| Reactive window sizing | toggle ON · OFF |
| Maximum lines displayed | slider |
| Minimum lines displayed | slider |
| Window Width | slider |
| Resize Time | slider |

**Log** `conf11m` (title "Log Settings"): Window 1 · Window 2 · Default.
Each window → `conf11l`: Chat · For Self · For Others · System → `conf11s`
(14-row grid, which messages go to that window). Likely labels: 55650
36-62 (Say ... NPC conversations, HP/MP you recover ..., Standard battle
messages, Calls for help, Basic system messages) [M]. Only active with
two log windows (help 900-905).

**Misc.** `conf3win`:

| Setting | Type | Choices |
|---|---|---|
| Damage Display: On-screen damage display | choice | Log · Both · Screen |
| Character Information | choice | Show · Hide |
| Shadows | choice | High · Normal · Off |
| Weather Effects | toggle | ON · OFF |
| Character Models Displayed | slider | Min–Max |
| Icon Type | choice | Type 1 · Type 2 |
| PC Armor Display | choice | Normal · Static |

**Misc. 2** `conf6win`:

| Setting | Type | Choices |
|---|---|---|
| Clipping Plane | slider | |
| Footstep Effects | toggle | ON · OFF |
| Animation Frame Rate | slider | |
| Keyboard Size | choice | Full · Compact 1 · Compact 2 |
| Background Aspect Ratio | slider | |
| Key Assignment | buttons | Movement (`k1assign`) · Commands (`k2assign`) · Default (yes/no "Reset keyboard assignment to default?") |
| Macro Palette Size | choice | Full · Compact |
| Macro Palette Position | choice | Dynamic · Static |

Key lists `k1assign`/`k2assign`: 14 rows per page; actions from 55650
89-142 (Move Up ... Hide/Show Window). `keylayou`: keyboard picture
picker [H].

**Misc. 3** `conf12wi`:

| Setting | Choices |
|---|---|
| Weapon Effect | ON · OFF |
| Style Lock | Normal · Static |
| Area Display (AoE outlines) | ON · OFF |
| Target Expressions | ON · OFF |
| Status Icons: Party Icon Display | ON · OFF |
| Status Icons: Timer Display | ON · OFF |
| Furniture Camera Collision | ON · OFF |

**Misc. 4** `conf13wi`:

| Setting | Choices |
|---|---|
| Software Keyboard | Off · Full · Compact |
| Term Filter | On · Display Name Only · Off |

**Mouse/Cam.** `conf7` (banner "Mouse/Camera"):

| Setting | Choices |
|---|---|
| Mouse Control | Type 1 (cursor-relative) · Type 2 (character-relative) |
| Screen Edge Panning | ON · OFF |
| Camera View | Normal · Chase Cam |
| Third-Person Camera Y Axis | Normal · Inverted |
| Third-Person Camera X Axis | Normal · Inverted |
| First-Person Camera Y Axis | Normal · Inverted |
| First-Person Camera X Axis | Normal · Inverted |

**Global** `conf4`:

| Setting | Choices |
|---|---|
| Language Filter: Chat Language Filter | ON · OFF |
| Auto-Disconnect: Idle time (min.) | 10 · 20 · 30 · 40 · 50 · 60 · OFF |

`conf1us` ("Keyboard": Keyboard Type Full/Compact; Key Assignment) has no
code reference. Old page, unused [H].

---

## 3. How to open or replace each screen (2026-12-03)

| Screen | Open | Replace hook |
|---|---|---|
| Main menu page 1 / 2 | `main_menu_open` `0x10160500` | input `0x101418f0` / `0x1014fe70` |
| Status list | page 1 row 1 | `statcom2` input `0x1014a2d0` (vtable `0x103358c0`) |
| Search menu | `menu_open("menu    searchma")` after the search object exists | input `0x1020ea50` (vtable `0x1033ca48`) |
| Run a search | `0x1020c0e0` on `[0x1066564c]` | result callback `0x1020c340` |
| Search results | — | row builder `0x1020be50`, input `0x1020d960` (vtable `0x1033ca90`) |
| Comment edit | `[0x1066567c]->0x1020eed0(0)` | — |
| Communication | `menu_open("menu    commenu ")` | input `0x101ed490` (vtable `0x10339420`) |
| Friend List main | `menu_open("menu    flistmai")` | input `0x101ed350` (vtable `0x1033ae78`) |
| Friend list | `[0x1066483c]->0x101ecd30(0)` (`/friendlist` uses this from `0x1007cb80`) | vtable `0x1033aec0`; row actions `0x101ed0a0` |
| Online status | `menu_open("menu    olstat  ")` | input `0x101ed3e0` |
| POL messages | `[0x10664c74]->0x102022f0(0,0,0)` | — |
| Blacklist | `0x101e05d0` | — |
| Emote list | `0x10226b70(1)` | — |
| Config | `menu_open("menu    configwi")` | input `0x10197e30` |
| Help Desk | `0x10218bd0` | rows `0x10218160` |
| Party | `0x10202df0` | — |
| Linkshell | `0x101e5b40` (after gate `0x101cda10`) | — |

Window holders (pointer to the handler object): searchma `0x10665658`, scresult `0x1066564c`,
scoption `0x10665650`, acoption `0x10665654`, scsibori `0x1066565c`,
arealist `0x10665678`, comgenre `0x1066567c`; friend `0x1066483c`,
flistmai `0x10664844`, olstat `0x10664848`, commenu `0x10664850`, msglist
`0x10664c74`, blklist `0x1066464c`, blkmain `0x10664650`; configwi
`0x106638d0`.

Only 2026-12-03 addresses were gathered. Other builds need the usual
carry-over.

---

## 4. Not confirmed

- Search result flag bits: which bit is seeking party, anon, away,
  mentor, new adventurer. Column meaning of `+0x30` (job/level packing).
- Search query packet format and where the raw reply is stored before
  rows are built.
- Area list rows (regions, zones) and Unity pick rows.
- Friend row contents and category headers; how to remove a friend.
- Whether `mes3send` is used (no direct code reference).
- Slider ranges and where each config value is stored.
- Which info windows the Status rows open (Profile, skills, Currencies,
  Trust Ascension).
- Key item and quest category lists (drawn by code).
- Where RoV and TVR missions are listed.
- Region Info leaf screens.

## Summary

- The full tree is mapped: both main menu pages, every sub-menu down to
  the leaves, with exact English labels and help lines read from the
  client DAT. Window names and row ids are given for each level.
- Config is complete: 13 pages, every setting with its type and choices
  (labels read from rendered pages). Chat filter (55) and effect filter
  (18) lists come from code tables.
- Search: all 17 filters, the refine menu, comment genres, result
  actions (Tell, Request, Cancel Request, Send Message, Invite; Delete
  for the Mute list) and the code path. No sort option exists. Result
  row columns are known; flag meanings are not.
- Friend List is the PlayOnline list (handles). Tell, Send Message, View
  Messages, Online/Away/Invisible. Add by `/befriend`. No zone or job in
  the row; Search → Friend gives that.
- Messaging: tells, PlayOnline mail with replies and friend requests,
  POL Ignore List, game blacklist, Assist mute list, `/lsmes`, party
  invite popup and request-to-join.
- Every opener and input handler needed to open or replace these screens
  is listed for build 2026-12-03.
