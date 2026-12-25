# Replacement progress

How many of the windows the game can open have a touch replacement. Made by
`tools/ui_progress.py` from [windows.md](windows.md). Do not edit by hand.

**262 of 412 windows done (64%)**, 9 in progress. Sqwt covers 99.

- Done: a touch mod in git covers it.
- In progress: only files not yet in git cover it.
- Left out of the total: art, fonts, layouts the code never opens by name,
  and windows with no code reference.

Updated 2026-12-23.

| Area | Done | Total | | Share | In progress | Sqwt |
|---|---|---|---|---|---|---|
| HUD: always on screen | 8 | 29 | `######..............` | 28% | 0 | 12 |
| Chat and text entry | 14 | 20 | `##############......` | 70% | 0 | 4 |
| Main menu | 3 | 5 | `############........` | 60% | 0 | 4 |
| Status and character | 20 | 21 | `###################.` | 95% | 0 | 17 |
| Items and equipment | 11 | 25 | `#########...........` | 44% | 0 | 6 |
| Magic, abilities and the command menu | 20 | 23 | `#################...` | 87% | 0 | 8 |
| Macros and equip sets | 19 | 19 | `####################` | 100% | 0 | 5 |
| Party and alliance | 13 | 13 | `####################` | 100% | 0 | 5 |
| Search, friends and messages | 28 | 32 | `##################..` | 88% | 0 | 3 |
| Linkshells | 13 | 15 | `#################...` | 87% | 0 | 2 |
| Trade and bazaar | 7 | 7 | `####################` | 100% | 0 | 5 |
| Map | 7 | 7 | `####################` | 100% | 0 | 0 |
| Region Info | 3 | 15 | `####................` | 20% | 0 | 1 |
| Missions, quests and key items | 6 | 6 | `####################` | 100% | 0 | 1 |
| Synthesis | 3 | 7 | `#########...........` | 43% | 0 | 3 |
| Mog House | 19 | 21 | `##################..` | 90% | 0 | 3 |
| NPCs and town services | 36 | 61 | `############........` | 59% | 9 | 5 |
| Config | 24 | 25 | `###################.` | 96% | 0 | 1 |
| Key and pad config | 0 | 7 | `....................` | 0% | 0 | 0 |
| Help Desk | 4 | 4 | `####################` | 100% | 0 | 1 |
| Prompts | 4 | 4 | `####################` | 100% | 0 | 4 |
| Lobby and character creation | 0 | 46 | `....................` | 0% | 0 | 9 |

## Not done yet

- **HUD: always on screen**: `buff`, `casttime`, `cnttime`, `compass`,
  `compassd`, `compassf`, `contents`, `dmgnum`, `eventtim`, `frames`,
  `framesde`, `framesfr`, `framesus`, `holdtime`, `msgline`, `netbar`,
  `netmeter`, `netwait`, `pname`, `scroll`, `windowps`
- **Chat and text entry**: `chatctrl`, `comwin`, `comwinde`, `comwinfr`,
  `gmtell`, `numctrl`
- **Main menu**: `persona`, `social`
- **Status and character**: `ut_point`
- **Items and equipment**: `item10in`, `item11in`, `item12in`, `itemx10i`,
  `itemx11i`, `itemx12i`, `itemx4in`, `itemx5in`, `itemx6in`, `itemx7in`,
  `itemx8in`, `itemx9in`, `itemxinf`, `itemyinf`
- **Magic, abilities and the command menu**: `bluehelp`, `bluepoin`,
  `statpup`
- **Search, friends and messages**: `acoption`, `arealist`, `sc_item`,
  `sc_item_`
- **Linkshells**: `lnowin`, `lscswin`
- **Region Info**: `beseige1`, `beseige2`, `camparea`, `campresu`,
  `campsan`, `colopoin`, `colorank`, `coloresu`, `conq3pts`, `conq6sta`,
  `conquer1`, `imperial`
- **Synthesis**: `resyn`, `resynde`, `resynfr`, `resynus`
- **Mog House**: `mogext`, `roommenu`
- **NPCs and town services**: `fe_equip` (in progress), `fe_inven`,
  `fe_main` (in progress), `fp_cat` (in progress), `fp_cat2` (in progress),
  `fp_info`, `mp_abisc`, `mp_cstm` (in progress), `mp_dead` (in progress),
  `mp_invnt` (in progress), `mp_kncst`, `mp_mncst`, `mp_mnnm` (in progress),
  `mp_mntp2` (in progress), `mp_stat`, `prvdungp`, `prvdunsi`, `race1`,
  `race2`, `race3`, `race4`, `race5`, `race6`, `race7`, `race8`
- **Config**: `conf1`
- **Key and pad config**: `k1assign`, `k2assign`, `key1top`, `key1topu`,
  `key2top`, `keylayou`, `keytops3`
- **Lobby and character creation**: `chdummy`, `chfwin`, `chmkface`,
  `chmkhair`, `chmkjobs`, `chmkname`, `chmkpass`, `chmkrace`, `chmkserv`,
  `chmksize`, `chmktown`, `chswin`, `dbnamese`, `hn1blank`, `hn1exist`,
  `hn2blank`, `hn2exist`, `hn3blank`, `hn3exist`, `hnbackwi`, `hncansel`,
  `hnnaming`, `hnwarnin`, `installp`, `installu`, `lobbyps2`, `lobbywin`,
  `loby1win`, `loby2win`, `lobycwin`, `lobyhelp`, `nation1`, `nation2`,
  `nation3`, `passinpu`, `ptc10che`, `ptc1prog`, `ptc2warn`, `ptc3bar1`,
  `ptc4bar2`, `ptc6yesn`, `ptc7vup`, `ptc8lice`, `ptc9dele`, `ptcbgwin`,
  `worldsel`
