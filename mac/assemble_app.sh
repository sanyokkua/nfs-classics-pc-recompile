#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# The game's app from the program build_game.sh made:
#   assemble_app.sh <program> <kit> <game id> <title> <app out> <version> [icon.icns|-]
# Contents/MacOS/<id> (the program), Contents/Frameworks (SDL3, MoltenVK: the runtime loads it from there), Contents/Resources (licences, notices, icon),
# Info.plist (bundle id io.github.sanyokkua.nfs-classics-pc.<id>), signed ad hoc. An existing app is replaced; the
# player folder (~/Library/Application Support/<title>/) is not touched.
set -euo pipefail
PROGRAM="$1"; KIT="$2"; ID="$3"; TITLE="$4"; APP="$5"; VERSION="$6"; ICON="${7:--}"
TMP="$APP.new"
rm -rf "$TMP" && mkdir -p "$TMP/Contents/MacOS" "$TMP/Contents/Frameworks" "$TMP/Contents/Resources"
cp "$PROGRAM" "$TMP/Contents/MacOS/$ID"
cp "$KIT"/Frameworks/*.dylib "$TMP/Contents/Frameworks/"
cp -R "$KIT/licenses" "$TMP/Contents/Resources/licenses"
cp "$KIT/COPYING" "$KIT/NOTICE" "$KIT/THIRD_PARTY_NOTICES.md" "$KIT/SOURCE.txt" "$TMP/Contents/Resources/"
ICON_KEY=""
if [ "$ICON" != "-" ] && [ -f "$ICON" ]; then
  cp "$ICON" "$TMP/Contents/Resources/app.icns"
  ICON_KEY="<key>CFBundleIconFile</key><string>app</string>"
fi
cat > "$TMP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleName</key><string>$TITLE</string>
  <key>CFBundleDisplayName</key><string>$TITLE</string>
  <key>CFBundleIdentifier</key><string>io.github.sanyokkua.nfs-classics-pc.$ID</string>
  <key>CFBundleExecutable</key><string>$ID</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$VERSION</string>
  <key>CFBundleVersion</key><string>$VERSION</string>
  <key>LSMinimumSystemVersion</key><string>15.0</string>
  <key>LSApplicationCategoryType</key><string>public.app-category.racing-games</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>GCSupportsControllerUserInteraction</key><true/>
  $ICON_KEY
</dict></plist>
PLIST
codesign --force --deep --sign - "$TMP" >/dev/null
rm -rf "$APP" && mv "$TMP" "$APP"
echo "app: $APP"
