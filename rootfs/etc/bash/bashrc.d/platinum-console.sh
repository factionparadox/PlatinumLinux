# On the bare text console (no desktop) there are only 16 colours and no
# half-block glyphs, so Jotaro can't be drawn: show fastfetch without him.
if [ "$TERM" = linux ]; then
	alias fastfetch='command fastfetch --logo none'
fi
