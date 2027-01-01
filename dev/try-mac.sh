#!/bin/bash
# Installs the .dmg the way a person does, without the Homebrew libraries, and uses the app with
# real key presses: dev/try-mac.sh DATABASE OUTPUT_DIR. For build machines only.
set -euo pipefail
cd "$(dirname "$0")/.."
[ -n "${CI:-}" ] || { echo "This is for build machines; set CI=1 to run it anyway." >&2; exit 1; }
db=$1; out=$2; t=$(mktemp -d); export XDG_CONFIG_HOME="$t/config"
hdiutil attach -quiet -nobrowse -mountpoint "$t/dmg" build/remon-*-macos-arm64.dmg
ls -la "$t/dmg"; cp -R "$t/dmg/remon.app" "$t/"; hdiutil detach -quiet "$t/dmg"
find "$t/remon.app" -type f | sed "s|$t/||"; codesign -dv "$t/remon.app" 2>&1 | grep -E 'Identifier|Signature'
for p in libpq openssl@3 krb5; do mv "$(brew --prefix)/opt/$p" "$t/gone-$p"; done
trap 'for p in libpq openssl@3 krb5; do mv "$t/gone-$p" "$(brew --prefix)/opt/$p"; done; kill $pid 2> /dev/null || true' EXIT
"$t/remon.app/Contents/MacOS/remon" "$db" > "$t/log" 2>&1 & pid=$!
sleep 6; kill -0 $pid; echo "running"
shot() { screencapture -x "$out/$1.png" || echo "no screen picture"; }
press() { osascript -e "tell application \"System Events\" to $1" || echo "key press refused: $1"; sleep 1; }
osascript -e "tell application \"System Events\" to set frontmost of (first process whose unix id is $pid) to true" || true
sleep 1; shot real-1-start
press 'keystroke "p" using command down'; press 'keystroke "ordit"'; shot real-2-find
press 'key code 36'; sleep 1; shot real-3-table
press 'keystroke "t" using command down'; press 'keystroke "select 40 + 2"'; press 'key code 36 using command down'; sleep 1; shot real-4-query
press 'keystroke "a" using command down'; press 'keystroke "c" using command down'; echo "copied: $(pbpaste)"
press 'key code 124'; press 'keystroke "z" using command down'; shot real-5-undo
# The tabs and the empty strip beside them lie under the title bar: the first must take a click,
# the second must move the window.
swiftc -o "$t/mouse" dev/mouse.swift
where() { osascript -e "tell application \"System Events\" to get position of window 1 of (first process whose unix id is $pid)"; }
at=$(where); x=${at%%,*}; y=${at##*, }; echo "window at $at"
"$t/mouse" click $((x + 330)) $((y + 14)); sleep 1; shot real-6-tab-clicked
"$t/mouse" drag $((x + 700)) $((y + 12)) 60 40; sleep 1; echo "after dragging: $(where)"; shot real-7-dragged
press 'key code 48 using control down'; shot real-8-next-tab
press 'keystroke "w" using command down'; kill -0 $pid && echo "Cmd+W kept the window"; shot real-9-closed
press 'keystroke "q" using command down'; sleep 2
if kill -0 $pid 2> /dev/null; then echo "Cmd+Q did not quit"; else echo "Cmd+Q quit"; fi
cat "$t/log"; ls -la "$XDG_CONFIG_HOME/remon-db"; cat "$XDG_CONFIG_HOME/remon-db/tabs.json"
