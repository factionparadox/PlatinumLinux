# On the bare text console (no desktop) there are only 16 colours and no
# half-block glyphs, so Jotaro can't be drawn: show fastfetch without him.
if [ "$TERM" = linux ]; then
	alias fastfetch='command fastfetch --logo none'
fi

# Platinum reads the battery straight from the kernel instead of running
# upower; "upower -d" and friends show the same details
command -v upower >/dev/null 2>&1 || alias upower='battery #'
