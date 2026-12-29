#!/bin/bash
# SPDX-FileCopyrightText: 2026 Morzilla
# SPDX-License-Identifier: GPL-2.0-or-later
#
# hidden.sh SYSMONDRIVE OUTDIR WxH ACTION…: runs sysmondrive in a KWin that nobody sees, with its own home, bus
# (without services) and runtime folder. It sees the computer's real processes, so an ACTION must only ever close
# what it started itself.
#   SCHEME=file.colors  colours to use        LOOK=en_GB.UTF-8  language
#   ICONS=theme         icon theme            FONT=15[,13]      size of the texts, and of the small ones
#   SCALE=1.25          of the screen
#   BEFORE='command &'  run inside first      NOSTATS=1  without the sensors' service
DRIVE=$1; OUT=$2; shift; mkdir -p "$OUT"
export XDG_RUNTIME_DIR=$(mktemp -d /tmp/sysmon.XXXXXX); chmod 700 "$XDG_RUNTIME_DIR"
REAL=$HOME; export HOME=$XDG_RUNTIME_DIR/home; mkdir -p "$HOME/.config"
cp -L "$REAL"/.config/{kdeglobals,breezengrc} "$HOME/.config/" 2>/dev/null
[ -n "$SCHEME" ] && python3 -I - "$SCHEME" "$HOME/.config/kdeglobals" <<'X'
import sys
def sections(path):
    found, name = {}, None
    for line in open(path, encoding="utf-8"):
        if line.startswith("["):
            name = line.strip(); found.setdefault(name, [])
        elif name and line.strip():
            found[name].append(line)
    return found
colours, config = sections(sys.argv[1]), sections(sys.argv[2])
config = {k: v for k, v in config.items() if not k.startswith(("[Colors:", "[ColorEffects:"))}
config.update({k: v for k, v in colours.items() if k.startswith(("[Colors:", "[ColorEffects:", "[WM]"))})
open(sys.argv[2], "w", encoding="utf-8").write("\n".join(k + "\n" + "".join(v) for k, v in config.items()))
X
if [ -n "$ICONS" ]; then
    # (the file may have none, when the theme comes from the look and feel)
    grep -q '^\[Icons\]' "$HOME/.config/kdeglobals" || printf '\n[Icons]\n' >> "$HOME/.config/kdeglobals"
    sed -i "/^Theme=/d; s/^\[Icons\]$/[Icons]\nTheme=$ICONS/" "$HOME/.config/kdeglobals"
fi
if [ -n "$FONT" ]; then
    for key in font menuFont toolBarFont; do kwriteconfig6 --file "$HOME/.config/kdeglobals" --group General --key $key "Noto Sans,${FONT%,*},-1,5,400,0,0,0,0,0,0,0,0,0,0,1"; done
    kwriteconfig6 --file "$HOME/.config/kdeglobals" --group General --key smallestReadableFont "Noto Sans,${FONT#*,},-1,5,400,0,0,0,0,0,0,0,0,0,0,1"
fi
export XDG_CONFIG_HOME=$HOME/.config XDG_CACHE_HOME=$HOME/.cache XDG_DATA_HOME=$HOME/.local/share XDG_STATE_HOME=$HOME/.local/state
# (this window's own app, under the name of the program that runs here)
mkdir -p "$XDG_DATA_HOME/applications"
sed "s|^Exec=.*|Exec=$DRIVE|" "$(dirname "$(realpath "$0")")/../org.ng.systemmonitor.desktop" > "$XDG_DATA_HOME/applications/org.ng.systemmonitor.desktop"
unset DBUS_SESSION_BUS_ADDRESS WAYLAND_DISPLAY DISPLAY
export QT_FORCE_STDERR_LOGGING=1 LANG=${LOOK:-it_IT.UTF-8} KWIN_WAYLAND_NO_PERMISSION_CHECKS=1
unset LC_ALL LANGUAGE
cat > "$XDG_RUNTIME_DIR/bus.conf" <<X
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:dir=$XDG_RUNTIME_DIR</listen><auth>EXTERNAL</auth><policy context="default"><allow send_destination="*" eavesdrop="true"/><allow eavesdrop="true"/><allow own="*"/></policy></busconfig>
X
{
    [ -z "$NOSTATS" ] && echo 'ksystemstats >/dev/null 2>&1 & STATS=$!'
    echo "$BEFORE"
    echo 'sleep 1'
    printf '%q ' timeout "${LIMIT:-80}" "$DRIVE" "$@"
    echo
    echo '[ -n "$STATS" ] && kill $STATS 2>/dev/null; jobs -p | xargs -r kill 2>/dev/null; true'
} > "$XDG_RUNTIME_DIR/cmd"
export CMDF=$XDG_RUNTIME_DIR/cmd
timeout 110 dbus-run-session --config-file="$XDG_RUNTIME_DIR/bus.conf" -- \
    kwin_wayland --virtual --no-lockscreen --no-global-shortcuts --width 1920 --height 1080 --scale "${SCALE:-1}" --socket sysmondrive --exit-with-session "/bin/bash $CMDF" 2>&1 \
    | grep -vE "^(kwin|kf\.|libEGL|MESA|QThreadStorage)"
case $XDG_RUNTIME_DIR in /tmp/sysmon.??????) rm -rf "$XDG_RUNTIME_DIR";; esac
