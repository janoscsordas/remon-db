#!/bin/bash
# Builds the Mac release on a Mac: packaging/mac/build.sh  ->  build/remon-VERSION-macos-arm64.dmg
# Needs Blood on the path, the Xcode command line tools, and `brew install libpq`.
set -euo pipefail
cd "$(dirname "$0")/../.."
version=$(sed -n 's/^ *version: "\(.*\)"/\1/p' package.blood)
oldest=15.0
name="remon-$version-macos-arm64"
pq=$(brew --prefix libpq)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
app="$work/dmg/remon.app"; libs="$app/Contents/Frameworks"; res="$app/Contents/Resources"
mkdir -p build "$app/Contents/MacOS" "$libs" "$res/licenses"

# The padding leaves room for the new library paths below.
printf '#!/bin/sh\nexec clang -mmacosx-version-min=%s -I%s/include -L%s/lib -Wl,-headerpad_max_install_names "$@"\n' "$oldest" "$pq" "$pq" > "$work/cc"
chmod +x "$work/cc"
BLOOD_CC="$work/cc" BLOOD_CPU=generic blood build remon.main --release -o "$work/remon"
cp "$work/remon" "$app/Contents/MacOS/remon"
strip -x "$app/Contents/MacOS/remon"

# Takes the Homebrew libraries a file needs into the app, and theirs, and points the file at them.
adopt() {
    local file=$1 at=$2 own dep base real
    own=$(otool -D "$file" | tail -n +2)
    for dep in $(otool -L "$file" | tail -n +2 | awk '{print $1}'); do
        case $dep in
            /usr/lib/*|/System/*) continue ;;
            "$own") continue ;;
            @*) real="$3/$(basename "$dep")" ;;
            *) real=$dep ;;
        esac
        base=$(basename "$dep")
        if [ ! -e "$libs/$base" ]; then
            cp -L "$real" "$libs/$base"; chmod 644 "$libs/$base"
            adopt "$libs/$base" @loader_path "$(dirname "$(realpath "$real")")"
            install_name_tool -id "@rpath/$base" "$libs/$base" 2> /dev/null
        fi
        install_name_tool -change "$dep" "$at/$base" "$file" 2> /dev/null
    done
}
adopt "$app/Contents/MacOS/remon" @executable_path/../Frameworks ""

for f in "$app/Contents/MacOS/remon" "$libs"/*; do
    if otool -L "$f" | grep -E '/opt/homebrew|/usr/local'; then echo "$f still needs Homebrew" >&2; exit 1; fi
    min=$(vtool -show-build "$f" | awk '/minos/ {print $2; exit}')
    if [ "$(printf '%s\n%s\n' "$min" "$oldest" | sort -V | tail -1)" != "$oldest" ]; then echo "$f needs macOS $min" >&2; exit 1; fi
done

mkdir "$work/remon.iconset"
for s in 16 32 128 256 512; do
    sips -z $s $s packaging/mac/icon.png --out "$work/remon.iconset/icon_${s}x$s.png" > /dev/null
    sips -z $((s * 2)) $((s * 2)) packaging/mac/icon.png --out "$work/remon.iconset/icon_${s}x$s@2x.png" > /dev/null
done
iconutil -c icns "$work/remon.iconset" -o "$res/remon.icns"
sed -e "s/VERSION/$version/" -e "s/OLDEST/$oldest/" packaging/mac/Info.plist > "$app/Contents/Info.plist"
plutil -lint -s "$app/Contents/Info.plist"

cp LICENSE "$res/licenses/remon-LICENSE"
cp packaging/licenses/blood-* "$res/licenses/"
# Every library that came along brings its licence.
for f in "$libs"/*; do
    case $(basename "$f") in
        libpq*) from=$pq ;;
        libssl*|libcrypto*) from=$(brew --prefix openssl@3) ;;
        libkrb5*|libk5crypto*|libgssapi_krb5*|libcom_err*) from=$(brew --prefix krb5) ;;
        *) echo "No licence is known for $(basename "$f")" >&2; exit 1 ;;
    esac
    text=$(find -L "$from" -maxdepth 1 \( -iname 'LICENSE*' -o -iname 'COPYRIGHT*' -o -iname 'NOTICE*' \) | head -1)
    [ -n "$text" ] || { echo "No licence text in $from" >&2; exit 1; }
    cp "$text" "$res/licenses/$(basename "$from")-LICENSE"
done

# Signed without an identity: Apple Silicon runs nothing unsigned, but macOS still warns about it.
for f in "$libs"/*; do codesign --force -s - "$f"; done
codesign --force -s - "$app"
codesign --verify --deep --strict "$app"

ln -s /Applications "$work/dmg/Applications"
for try in 1 2 3; do
    hdiutil create -quiet -ov -fs HFS+ -volname remon -srcfolder "$work/dmg" -format UDZO "build/$name.dmg" && break
    [ $try = 3 ] && exit 1
    sleep 5
done
echo "build/$name.dmg"
