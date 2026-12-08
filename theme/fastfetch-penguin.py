# Draws Azur, Platinum's penguin (fastfetch's logo), from the pixel grid
# below, two pixels to a character cell (an upper half block: foreground = top
# pixel, background = bottom pixel). He's a little blue penguin chick, the
# smallest kind, sitting three-quarters on with a happy open beak.
#   python3 theme/fastfetch-penguin.py > system/usr/share/platinum/fastfetch-logo.txt
# O outline, D grey, S grey in shade, W white, B platinum blue (eyes), K black
# (pupils), Y lavender (beak, feet), M inside the beak, T tongue, P purple (belly),
# C pink (cheeks), . nothing.
import sys
grid = [
"..........O..O..........",
".........ODOODO.........",
".........ODDDDDO........",
".......OODDDDDDDOO......",
"......ODDDDDDDDDDDO.....",
"......ODDDDDDDDDDDDO....",
".....OWWWWWDDWWWWDDDO...",
"....ODWWWWWWWWWWWWDDDO..",
"....OWWWWWWWWWWWWWDDDO..",
"....OWBBWWWBBBWWWWDDDO..",
"....OWKBWWWKWBWWWWWDDSO.",
"....OWKBWWWKKBWWWWWDDSO.",
"...ODWBBWWWBBBWWWWWDDSO.",
"...ODWWWWWWWWWWWWWWDDSO.",
"...ODWWOYYYYYOWWWWDDDSO.",
"...ODCOYYYYYYOCCWWDDDSO.",
"...ODDWOMMMMOWWWWWDDDSO.",
"...ODDWOMTTMOWWWWWDDDOO.",
"...ODDWWOYYOWWWWWWDDOSO.",
"...ODDWWWOOWWWWWWWDDOSO.",
"..ODDDWWWWWWWWWWWWDDOSOO",
"..ODDDWWWWWWWWWWWWDOSSOO",
".OSDDDWWWPPPPPPWWWOSSSOO",
".SSDDDWWPPPPPPPPWOSSSSOO",
"OSDDDDWPPPPPPPPPPOSSSSOO",
"OSDDDDWPPPPPPPPPPOSSSSOO",
"OODDDDWPPPPPPPPPPOSSSSOO",
"..ODDDWPPPPPPPPPPWOSSSOO",
"...ODDWWPPPPPPPPWWWOSSOO",
"...ODDDWWPPPPPPWOOOOSOO.",
"....ODDWWWWWWWWWWDDDDSO.",
"....OYYYYWWWWWDYYYYYYO..",
"..OOYYYYYOOOOOOYYYYYYYOO",
"..OOOOOOO......OYYYYYYOO",
"................OOOOOO..",
"........................",
]
for r in grid: assert len(r) == 24, (r, len(r))
col = {"O": (46, 46, 58), "D": (138, 138, 147), "S": (104, 104, 114), "W": (250, 250, 252),
       "B": (143, 176, 214), "K": (20, 20, 28), "Y": (102, 102, 204), "M": (91, 45, 80),
       "T": (238, 143, 182), "P": (136, 85, 204), "C": (232, 160, 200)}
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
