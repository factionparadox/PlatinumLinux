#!/bin/sh
# Rebuild Jotaro's previews and terminal art from the SVGs.
# Needs rsvg-convert (librsvg) and chafa.
set -e
cd "$(dirname "$0")"
rsvg-convert -w 400 -b "#E4E4E4" jotaro.svg -o jotaro.png
rsvg-convert -w 400 jotaro-term.svg -o /tmp/jotaro-term.png
chafa --format symbols --size 48x26 --colors full --symbols vhalf --work 9 \
	/tmp/jotaro-term.png > jotaro.ansi
echo "jotaro.png and jotaro.ansi updated"
