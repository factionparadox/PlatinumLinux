# Draws Little Blue, Platinum's penguin (fastfetch's logo), from the pixel grid
# below, two pixels to a character cell (an upper half block: foreground = top
# pixel, background = bottom pixel). He's a little blue penguin, the smallest kind.
#   python3 theme/fastfetch-penguin.py > system/usr/share/platinum/fastfetch-logo.txt
# D grey, W white, K black, Y lavender (beak, feet), P purple (belly patch), C pink (cheeks),
# . nothing.
import sys
grid = [
"........DDDDDDDD........",
"......DDDDDDDDDDDD......",
".....DDDDDDDDDDDDDD.....",
"....DDDDDDDDDDDDDDDD....",
"....DDDWWWWWWWWWWDDD....",
"...DDDWWWWWWWWWWWWDDD...",
"...DDWWWKKWWWWKKWWWDD...",
"...DDWWWKKWWWWKKWWWDD...",
"...DDWCCWWWYYWWWCCWDD...",
"...DDDWWWWYYYYWWWWDDD...",
"....DDDWWWWYYWWWWDDD....",
"....DDDDWWWWWWWWDDDD....",
"...DDDWWWWWWWWWWWWDDD...",
".DDDDDWWPPPPPPPPWWDDDDD.",
"DDD..DWPPPPPPPPPPWD..DDD",
"D....DWPPPPPPPPPPWD....D",
".....DWPPPPPPPPPPWD.....",
".....DWWPPPPPPPPWWD.....",
".....DDWWPPPPPPWWDD.....",
"......DDWWWWWWWWDD......",
".......DDDDDDDDDD.......",
"........................",
"....YYYYYD....DYYYYY....",
"...YYYYYYY....YYYYYYY...",
]
for r in grid: assert len(r) == 24, (r, len(r))
col = {"D": (136, 136, 136), "W": (255, 255, 255), "K": (0, 0, 0), "Y": (102, 102, 204), "P": (136, 85, 204), "C": (232, 160, 200)}
out = []
for r in range(0, len(grid), 2):
    line = ""
    for t, b in zip(grid[r], grid[r + 1]):
        if t == "." and b == ".": line += "\033[0m "
        elif t == ".": line += "\033[0m\033[38;2;%d;%d;%dm▄" % col[b]
        elif b == ".": line += "\033[0m\033[38;2;%d;%d;%dm▀" % col[t]
        else: line += "\033[38;2;%d;%d;%dm\033[48;2;%d;%d;%dm▀" % (col[t] + col[b])
    out.append(line + "\033[0m")
sys.stdout.write("\n".join(out) + "\n")
