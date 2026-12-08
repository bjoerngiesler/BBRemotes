#!/bin/sh
# Makes a macOS app bundle (<Name>.app) around one of the apps' programs, with the Bavarian Builders logo as its
# icon. Called by the Makefiles of Monaco Deck and the Simulator on macOS; uses only tools macOS comes with (sips,
# iconutil, codesign).
#
#   make_app_bundle.sh <bundle dir> <app name> <program> <bundle id> <version> <icon png> [<src>=<dest> ...]
#
# <src>=<dest>: files or folders to copy into the bundle, <dest> relative to Contents/ (e.g. Resources/models).
# Inside the bundle the apps find their models in Contents/Resources/models (SDL's base path) and the Simulator its
# droid plugins in Contents/MacOS/droids (next to the program).
set -e
if [ $# -lt 6 ] || [ -z "$1" ] || [ -z "$2" ]; then
    echo "usage: make_app_bundle.sh <bundle dir> <app name> <program> <bundle id> <version> <icon png> [<src>=<dest> ...]" >&2
    exit 1
fi
out=$1 name=$2 program=$3 id=$4 version=$5 icon=$6
shift 6
app="$out/$name.app"
exe=$(basename "$program")
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp "$program" "$app/Contents/MacOS/$exe"

# The icon: the logo on a transparent square (it isn't quite square) with a margin, in every size macOS asks for
w=$(sips -g pixelWidth "$icon" | awk '/pixelWidth/ {print $2}')
h=$(sips -g pixelHeight "$icon" | awk '/pixelHeight/ {print $2}')
side=$(( (w > h ? w : h) * 112 / 100 ))
sips -p "$side" "$side" "$icon" --out "$tmp/square.png" > /dev/null
mkdir "$tmp/AppIcon.iconset"
for s in 16 32 128 256 512; do
    sips -z $s $s "$tmp/square.png" --out "$tmp/AppIcon.iconset/icon_${s}x${s}.png" > /dev/null
    sips -z $((s * 2)) $((s * 2)) "$tmp/square.png" --out "$tmp/AppIcon.iconset/icon_${s}x${s}@2x.png" > /dev/null
done
iconutil -c icns "$tmp/AppIcon.iconset" -o "$app/Contents/Resources/AppIcon.icns"

# What else the app needs: models, plugins
for pair in "$@"; do
    src=${pair%%=*} dest=${pair#*=}
    mkdir -p "$app/Contents/$(dirname "$dest")"
    cp -R "$src" "$app/Contents/$dest"
done

cat > "$app/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key>                  <string>$name</string>
    <key>CFBundleDisplayName</key>           <string>$name</string>
    <key>CFBundleExecutable</key>            <string>$exe</string>
    <key>CFBundleIdentifier</key>            <string>$id</string>
    <key>CFBundleIconFile</key>              <string>AppIcon</string>
    <key>CFBundlePackageType</key>           <string>APPL</string>
    <key>CFBundleShortVersionString</key>    <string>$version</string>
    <key>CFBundleVersion</key>               <string>$version</string>
    <key>CFBundleInfoDictionaryVersion</key> <string>6.0</string>
    <key>LSApplicationCategoryType</key>     <string>public.app-category.utilities</string>
    <key>NSHighResolutionCapable</key>       <true/>
    <key>NSBluetoothAlwaysUsageDescription</key>
    <string>Talks to droids and remotes over Bluetooth LE (Monaco over BLE, Droid Depot, Sphero).</string>
    <key>NSLocalNetworkUsageDescription</key>
    <string>Talks to droids and remotes on the local network (Monaco over UDP).</string>
</dict>
</plist>
EOF

# Signed ad hoc: runs on this Mac (and Apple silicon needs a signature); for other Macs it would need a Developer ID
codesign --force --deep --sign - "$app" 2> /dev/null
echo "$app"
