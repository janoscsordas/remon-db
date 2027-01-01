#!/bin/sh
# Installs remon for you alone, in ~/.local. PREFIX=/usr/local installs it elsewhere.
# ./install.sh --uninstall removes it again; your connections in ~/.config/remon-db stay.
set -eu
prefix=${PREFIX:-$HOME/.local}
here=$(cd "$(dirname "$0")" && pwd)
bin="$prefix/bin/remon"
entry="$prefix/share/applications/remon.desktop"
icon="$prefix/share/icons/hicolor/scalable/apps/remon.svg"
licenses="$prefix/share/licenses/remon"

if [ "${1:-}" = --uninstall ]; then
    rm -f "$bin" "$entry" "$icon"
    rm -rf "$licenses"
    echo "remon is removed."
    exit 0
fi

missing=$(ldd "$here/bin/remon" 2>&1 | grep 'not found' || true)
if [ -n "$missing" ]; then
    echo "remon needs libraries this system does not have:" >&2
    echo "$missing" >&2
    echo >&2
    echo "Install them, then run this again:" >&2
    echo "  Debian, Ubuntu:  sudo apt install libpq5 libsqlite3-0 libharfbuzz0b libfontconfig1 libfreetype6 libwayland-client0 libxkbcommon0 libxcb1 libxcb-randr0" >&2
    echo "  Fedora:          sudo dnf install libpq sqlite-libs harfbuzz fontconfig freetype libwayland-client libxkbcommon libxcb" >&2
    echo "  Arch:            sudo pacman -S postgresql-libs sqlite harfbuzz fontconfig freetype2 wayland libxkbcommon libxcb" >&2
    exit 1
fi

mkdir -p "$(dirname "$bin")" "$(dirname "$entry")" "$(dirname "$icon")" "$licenses"
# Installed beside and moved into place, so a running remon is not disturbed.
cp "$here/bin/remon" "$bin.new" && chmod 755 "$bin.new" && mv "$bin.new" "$bin"
# The launcher may not have ~/.local/bin on its path.
sed "s|^Exec=remon|Exec=\"$bin\"|" "$here/share/applications/remon.desktop" > "$entry"
cp "$here/share/icons/hicolor/scalable/apps/remon.svg" "$icon"
cp "$here"/share/licenses/remon/* "$licenses/"
command -v update-desktop-database > /dev/null && update-desktop-database -q "$(dirname "$entry")" || true
echo "remon is installed. Find it in your app launcher, or run: $bin"
