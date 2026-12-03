#!/bin/sh
# esp32-S3-ws4-caravan v1.2.1
# Runs the web page on a PC with example data: the real web.cpp, web_http.cpp and web_page.h.
# Usage: sh tools/webpreview/build.sh [alarm] [sv]   then open http://localhost:8080/ (Linux or macOS, g++)
# Uses the LVGL build from tools/screenshots (made on its first run).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
SKETCH=$(cd "$HERE/../.." && pwd)
SHOTS="$SKETCH/tools/screenshots"
[ -f "$SHOTS/.build/liblvgl.a" ] || sh "$SHOTS/build.sh"
W="$SHOTS/.build"
INC="-DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE -DWEB_PORT=8080 -I$HERE/stub -I$SHOTS/stub -I$W -I$SKETCH -I$W/lvgl"
mkdir -p "$HERE/.build"
python3 "$SKETCH/tools/web_gz.py"  # the board sends the compressed page
for f in web web_http state victron history alarms schedule lang; do
  g++ -std=gnu++17 -O0 -g -w $INC -c "$SKETCH/$f.cpp" -o "$HERE/.build/$f.o"
done
gcc -O1 -w $INC -c "$SKETCH/font_latin1.c" -o "$HERE/.build/font_latin1.o"
g++ -std=gnu++17 -O0 -g -w $INC -o "$HERE/.build/preview" "$HERE/preview.cpp" "$HERE"/.build/*.o "$W/liblvgl.a" -lm -lpthread
echo "Open http://localhost:8080/  (warnings: add 'alarm'; Swedish: add 'sv')"
exec "$HERE/.build/preview" "$@"
