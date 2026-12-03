#!/usr/bin/env python3
# esp32-S3-ws4-caravan v1.2.0
"""Compresses the web page for the board: web_page.h -> web_page_gz.h

  python3 tools/web_gz.py

Run it after every change to web_page.h (the build stops with a reminder if you
forget). The board sends the compressed page, about a third of the size: 7 kB
instead of 20 kB, so it arrives sooner and ties up less of the board's memory.
web_page.h stays the file you edit; the board also reads its texts for /lang.
"""
import gzip, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "web_page.h")
OUT = os.path.join(ROOT, "web_page_gz.h")

def first_line(path):
    with open(path, encoding="utf-8") as f:
        return f.readline().rstrip("\n")

def main():
    src = open(SRC, encoding="utf-8").read()
    m = re.search(r'R"PAGE\((.*)\)PAGE"', src, re.S)
    if not m:
        sys.exit("web_page.h: the page (R\"PAGE( ... )PAGE\") was not found")
    page = m.group(1).encode("utf-8")
    gz = gzip.compress(page, compresslevel=9, mtime=0)  # mtime 0: same input, same bytes
    rows = [", ".join("0x%02x" % b for b in gz[i:i + 16]) for i in range(0, len(gz), 16)]
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write(first_line(SRC) + "\n")
        f.write("// Made by tools/web_gz.py from web_page.h - don't edit, run the tool again.\n")
        f.write("#pragma once\n")
        f.write("#define WEB_PAGE_GZ_SRC_LEN %d  // length of the page it was made from (checked in web.cpp)\n" % len(page))
        f.write("static const uint8_t WEB_PAGE_GZ[] PROGMEM = {\n  " + ",\n  ".join(rows) + "\n};\n")
    print("web_page_gz.h: %d bytes -> %d bytes" % (len(page), len(gz)))

if __name__ == "__main__":
    main()
