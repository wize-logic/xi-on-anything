#!/bin/sh
# Updates the HorizonXI game on a Wii SD card from this PC.
#   tools/update_wii_game.sh /media/$USER/SDCARD
# Update the PC with the HorizonXI launcher first. See update_wii_game.py.
exec python3 "$(dirname "$0")/update_wii_game.py" "$@"
