# Jotaro

Platinum Linux's mascot: a cow in Star Platinum's colours, with a gold star
on his forehead and a red scarf. Original pixel art, drawn for Platinum.

- `jotaro.txt`: the drawing, one letter per pixel (palette in the header)
- `render.py`: turns it into `jotaro.ansi` (half-block truecolour, used as
  the fastfetch logo) and optionally a PNG preview

Edit the drawing, then: `python3 render.py jotaro.txt jotaro.ansi preview.png`
