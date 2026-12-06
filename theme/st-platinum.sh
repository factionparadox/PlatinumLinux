#!/bin/sh
# Turn st's config.def.h into Platinum Linux's config.h.
# Usage: st-platinum.sh path/to/config.def.h > config.h
# Changes only the font, the colour table and the bell (on, so platinum-bell
# plays the alert sound), so it works across st versions.
set -eu
[ -f "$1" ] || { echo "usage: $0 config.def.h" >&2; exit 1; }

awk '
/^static char \*font = / {
	print "static char *font = \"Fira Mono:size=10:antialias=true:autohint=true\";"
	next
}
/^static int bellvolume = / {
	print "static int bellvolume = 100;"
	next
}
/^static const char \*colorname\[\] = \{/ {
	print "static const char *colorname[] = {"
	print "\t/* Platinum: black text on soft platinum grey, muted OS 9 colours */"
	print "\t\"#000000\", \"#AA0000\", \"#007700\", \"#806000\","
	print "\t\"#2222AA\", \"#882288\", \"#006677\", \"#555555\","
	print "\t\"#6E6E6E\", \"#DD2222\", \"#119911\", \"#AA8800\","
	print "\t\"#5555CC\", \"#7777DD\", \"#0099AA\", \"#222222\","
	print "\t[255] = 0,"
	print "\t\"#000000\", /* 256: cursor */"
	print "\t\"#9999FF\", /* 257: reverse cursor */"
	print "\t\"#000000\", /* 258: foreground */"
	print "\t\"#E4E4E4\", /* 259: background */"
	print "};"
	skip = 1
	next
}
skip && /^};/ { skip = 0; next }
skip { next }
{ print }
' "$1"
