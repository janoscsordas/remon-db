#!/bin/sh
# Renders screens for looking at: dev/shots.sh DATABASE OUTPUT_DIR SCENE...
# DATABASE needs the tables of the demo shop; settings are kept in OUTPUT_DIR, not in yours.
set -e
cd "$(dirname "$0")/.."; . ./.env.sh
db=$1; out=$2; shift 2
export XDG_CONFIG_HOME="$out/config"
blood build remon.shots.main -o "$out/shots"
for s in "$@"; do "$out/shots" "$db" "$s" --headless-render "$out/$s.png" --frames 6 > /dev/null; done
