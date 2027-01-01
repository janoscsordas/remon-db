#!/bin/sh
# The part of build.sh that runs in the container.
set -eu
name=$1
mkdir -p /tmp/home /tmp/work "/tmp/$name"
cp -r /src/src /src/native /src/package.blood /src/package.lock /tmp/work/
cat > /tmp/cc <<'CC'
#!/bin/sh
exec clang -DUI_LINUX_HAS_WGPU=1 -I/usr/include/postgresql -L/usr/local/lib "$@"
CC
chmod +x /tmp/cc
cd /tmp/work
BLOOD_CC=/tmp/cc BLOOD_CPU=generic /blood/bin/blood build remon.main --release -o /tmp/remon
strip=$(command -v llvm-strip-19 || command -v strip)
"$strip" /tmp/remon
d="/tmp/$name"
mkdir -p "$d/bin" "$d/share/applications" "$d/share/icons/hicolor/scalable/apps" "$d/share/licenses/remon"
cp /tmp/remon "$d/bin/"
cp /src/packaging/remon.desktop "$d/share/applications/"
cp /src/packaging/remon.svg "$d/share/icons/hicolor/scalable/apps/"
cp /src/LICENSE /src/packaging/licenses/* "$d/share/licenses/remon/"
cp /src/packaging/install.sh /src/README.md "$d/"
chmod +x "$d/install.sh"
tar -C /tmp --sort=name --owner=0 --group=0 --numeric-owner -czf "/out/$name.tar.gz" "$name"
