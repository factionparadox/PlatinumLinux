# LUKS helpers shared by install.sh and platinum-install. Sourced.
# One passphrase protects swap, settings and /home, so boot asks only once.
# shellcheck shell=sh

# ask_passphrase: sets PASS, asking twice to catch typos
ask_passphrase() {
	while :; do
		printf 'Choose the disk password (asked once at every boot): '
		stty -echo; read -r PASS; stty echo; echo
		printf 'Type it again: '
		stty -echo; read -r again; stty echo; echo
		[ -n "$PASS" ] && [ "$PASS" = "$again" ] && break
		echo "They didn't match (or it was empty). Try again."
	done
	again=""
}

# ask_existing: sets PASS for partitions that are already encrypted
ask_existing() {
	printf 'Disk password: '
	stty -echo; read -r PASS; stty echo; echo
}

# luks_make <device> <name> <swap|ext4>: encrypt, then format inside
luks_make() {
	printf '%s' "$PASS" | cryptsetup luksFormat -q --type luks2 --key-file=- "$1"
	printf '%s' "$PASS" | cryptsetup open --key-file=- "$1" "pl-new-$2"
	case "$3" in
		swap) mkswap -q -L "platinum-$2" "/dev/mapper/pl-new-$2" ;;
		ext4) mkfs.ext4 -q -F -L "platinum-$2" "/dev/mapper/pl-new-$2" ;;
	esac
	cryptsetup close "pl-new-$2"
}

# luks_reformat <device> <name>: wipe the filesystem inside an existing LUKS
luks_reformat() {
	printf '%s' "$PASS" | cryptsetup open --key-file=- "$1" "pl-new-$2" || return 1
	mkfs.ext4 -q -F -L "platinum-$2" "/dev/mapper/pl-new-$2"
	cryptsetup close "pl-new-$2"
}
