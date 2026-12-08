# Draws Platinum's fastfetch penguin from the pixel grid below.
#   python3 theme/fastfetch-penguin.py > system/usr/share/platinum/fastfetch-logo.txt
# D charcoal, W white, K black, Y lavender, . nothing.
# (upper half block, foreground = top pixel, background = bottom pixel)
import sys
grid = """
.....DDDDDD.....
....DDDDDDDD....
...DDDDDDDDDD...
...DDWWDDWWDD...
...DDWKDDWKDD...
...DDDDYYDDDD...
...DDDYYYYDDD...
..DDDDWWWWDDDD..
..DDDWWWWWWDDD..
.DDDWWWWWWWWDDD.
.DDWWWWWWWWWWDD.
DDDWWWWWWWWWWDDD
DDWWWWWWWWWWWWDD
DDWWWWWWWWWWWWDD
.DWWWWWWWWWWWWD.
.DDWWWWWWWWWWDD.
..DDWWWWWWWWDD..
...DDDDDDDDDD...
..YYYY....YYYY..
.YYYYY....YYYYY.
""".split()
col = {"D": (68, 68, 68), "W": (255, 255, 255), "K": (0, 0, 0), "Y": (102, 102, 204)}
out = []
for r in range(0, len(grid), 2):
    top, bot = grid[r], grid[r + 1]
    line = ""
    for t, b in zip(top, bot):
        if t == "." and b == ".":
            line += "\033[0m "
        elif t == ".":
            line += "\033[0m\033[38;2;%d;%d;%dm▄" % col[b]
        elif b == ".":
            line += "\033[0m\033[38;2;%d;%d;%dm▀" % col[t]
        else:
            line += "\033[38;2;%d;%d;%dm\033[48;2;%d;%d;%dm▀" % (col[t] + col[b])
    out.append(line + "\033[0m")
sys.stdout.write("\n".join(out) + "\n")
