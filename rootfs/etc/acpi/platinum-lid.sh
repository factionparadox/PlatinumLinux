#!/bin/sh
# Lock and sleep when the lid closes.
. /etc/platinum.conf
case "$*" in
	*close*)
		su "$PLATINUM_USER" -c 'DISPLAY=:0 platinum-lock' &
		sleep 1
		echo mem > /sys/power/state
		;;
esac
