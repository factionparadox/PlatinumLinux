# Platinum Linux: tty1 logs in automatically and starts the desktop.
[ -f ~/.bashrc ] && . ~/.bashrc
if [ -z "$DISPLAY" ] && [ "$(tty)" = /dev/tty1 ]; then
	mkdir -p "$HOME/.cache"
	exec startx -- -nolisten tcp vt1 >"$HOME/.cache/xsession.log" 2>&1
fi
