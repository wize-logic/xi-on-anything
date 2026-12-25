#!/bin/bash

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi

source $controlfolder/control.txt
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR="/$directory/ports/xionanything"
BINARY="xionanything.${DEVICE_ARCH}"

cd "$GAMEDIR" || exit 1
> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1
grep -E "MemTotal|MemAvailable|SwapTotal" /proc/meminfo

GAME=$(find -L gamedata -maxdepth 3 -iname FFXiMain.dll | head -n 1)
if [ -z "$GAME" ]; then
  pm_show_error "Copy your FINAL FANTASY XI folder into ports/xionanything/gamedata, then start again."
  exit 1
fi

# The first start's settings: the game at the screen's own size.
mkdir -p data cache
if [ ! -f data/settings.reg ]; then
  sed -e "s/WIDTH/$(printf %08x "$DISPLAY_WIDTH")/" \
    -e "s/HEIGHT/$(printf %08x "$DISPLAY_HEIGHT")/" display.reg > data/settings.reg
fi

# settings.txt has the player's server, account and frame rate.
setting() { sed -n "s/^$1=//p" settings.txt | tail -n 1 | tr -d '\r'; }
ARGS=(--game "${GAME%/*}" --data-dir data --reg ffxi.reg
  --reg-overlay data/saved.reg --reg-final data/settings.reg)
[ "$(setting fps)" = 60 ] && ARGS+=(--fps-divisor 1) || ARGS+=(--fps-divisor 2)
[ -n "$(setting server)" ] && ARGS+=(--server "$(setting server)")
[ -n "$(setting user)" ] && ARGS+=(--user "$(setting user)")
[ -n "$(setting password)" ] && export FFXI_PASSWORD="$(setting password)"

export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
# Two screens: the game goes on the top one.
export SDL_VIDEO_DISPLAY_PRIORITY="${SDL_KMSDRM_FIRST:-DSI-2}"
export XDG_CACHE_HOME="$GAMEDIR/cache"
# 1 GB of memory: one malloc heap, and no scene effects.
export MALLOC_ARENA_MAX=2 FFXI_FX=0

$ESUDO chmod +x "$GAMEDIR/$BINARY"
$GPTOKEYB2 "$BINARY" &
pm_platform_helper "$GAMEDIR/$BINARY"
"./$BINARY" "${ARGS[@]}"

pm_finish
