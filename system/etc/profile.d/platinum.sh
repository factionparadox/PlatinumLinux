# Platinum Linux, for every login shell
export EDITOR=mcedit
export MC_SKIN=platinum
# Platinum reads the battery straight from the kernel instead of running
# upower; "upower -d" shows the same details
command -v upower >/dev/null 2>&1 || alias upower='battery #'
