export EDITOR=mcedit
PS1='\[\033[1;32m\]\u@\h\[\033[0m\] \[\033[1;34m\]\w \$\[\033[0m\] '
alias ls='ls --color=auto' grep='grep --color=auto'
# Platinum reads the battery straight from the kernel instead of running
# upower; "upower -d" shows the same details
command -v upower >/dev/null 2>&1 || alias upower='battery #'
