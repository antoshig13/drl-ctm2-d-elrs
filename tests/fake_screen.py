"""The color screen of a radio with EdgeTX, for the tests of the scripts. Pictures of it need pillow."""

COLORS = {"BLACK": 0x000000, "WHITE": 0xFFFFFF}
FLAGS = {"CENTER": 1 << 24, "RIGHT": 1 << 25, "MIDSIZE": 1 << 26, "DBLSIZE": 1 << 27, "BOLD": 1 << 28,
         "SMLSIZE": 1 << 29}
WIDTH, HEIGHT = 480, 272


class Screen:
    """Remembers what a script draws, and refuses what the real radio cannot do."""

    def __init__(self, lua):
        self.drawn = []
        environment = lua.globals()
        environment.LCD_W, environment.LCD_H = WIDTH, HEIGHT
        for name, value in {**COLORS, **FLAGS}.items():
            environment[name] = value
        environment.lcd = lua.table(clear=self._clear, drawText=self._text, drawFilledRectangle=self._rectangle,
                                    drawFilledTriangle=self._triangle, drawBitmap=self._bitmap,
                                    drawCircle=self._ring, drawFilledCircle=self._circle, RGB=self._rgb)

    @staticmethod
    def _rgb(red, green, blue):
        assert red <= 0xD0, "filled rectangles with more red did not show on the real radio"
        return red << 16 | green << 8 | blue

    def _circle(self, x, y, radius, color):
        assert all(isinstance(value, int) for value in (x, y, radius))
        assert radius <= x < WIDTH - radius and radius <= y < HEIGHT - radius
        self.drawn.append(("circle", x, y, radius, color))

    def _ring(self, x, y, radius, color):
        self._circle(x, y, radius, color)
        self.drawn[-1] = ("ring", x, y, radius, color)

    def _clear(self, color):
        self.drawn = [("rectangle", 0, 0, WIDTH, HEIGHT, color)]

    def _rectangle(self, x, y, w, h, color):
        assert all(isinstance(value, int) for value in (x, y, w, h))
        assert x >= 0 and y >= 0 and x + w <= WIDTH and y + h <= HEIGHT, f"{x} {y} {w} {h} is not on the screen"
        self.drawn.append(("rectangle", x, y, w, h, color))

    def _triangle(self, *arguments):
        *corners, color = arguments
        assert len(corners) == 6 and all(isinstance(value, int) for value in corners)
        assert all(0 <= x < WIDTH for x in corners[::2]) and all(0 <= y < HEIGHT for y in corners[1::2]), corners
        self.drawn.append(("triangle", *corners, color))

    def _bitmap(self, picture, x, y, percent=100):
        w, h = (side * percent // 100 for side in picture.size)
        assert x >= 0 and y >= 0 and x + w <= WIDTH and y + h <= HEIGHT
        self.drawn.append(("picture", x, y, w, h, picture))

    def _text(self, x, y, text, flags):
        assert isinstance(x, int) and isinstance(y, int)
        self.drawn.append(("text", x, y, text, flags))

    def texts(self):
        return [item[3] for item in self.drawn if item[0] == "text"]

    def save_picture(self, path):
        from PIL import Image, ImageDraw, ImageFont
        scale = 2
        image = Image.new("RGB", (WIDTH * scale, HEIGHT * scale))
        draw = ImageDraw.Draw(image)
        for item in self.drawn:
            if item[0] == "rectangle":
                _, x, y, w, h, color = item
                draw.rectangle((x * scale, y * scale, (x + w) * scale - 1, (y + h) * scale - 1), fill=f"#{color:06X}")
                continue
            if item[0] == "picture":
                _, x, y, w, h, picture = item
                enlarged = picture.image.convert("RGBA").resize((w * scale, h * scale), Image.NEAREST)
                image.paste(enlarged, (x * scale, y * scale), enlarged)
                continue
            if item[0] == "triangle":
                corners = [(item[i] * scale, item[i + 1] * scale) for i in (1, 3, 5)]
                draw.polygon(corners, fill=f"#{item[7]:06X}")
                continue
            if item[0] in ("circle", "ring"):
                kind, x, y, radius, color = item
                style = {"fill" if kind == "circle" else "outline": f"#{color:06X}"}
                draw.circle((x * scale, y * scale), radius * scale, width=scale, **style)
                continue
            _, x, y, text, flags = item
            size = next((size for name, size in (("DBLSIZE", 32), ("MIDSIZE", 24), ("SMLSIZE", 12))
                         if flags & FLAGS[name]), 16)
            anchor = "ma" if flags & FLAGS["CENTER"] else "ra" if flags & FLAGS["RIGHT"] else "la"
            draw.text((x * scale, y * scale), text, fill=f"#{flags & 0xFFFFFF:06X}", anchor=anchor,
                      font=ImageFont.truetype("DejaVuSans-Bold.ttf" if flags & FLAGS["BOLD"] else "DejaVuSans.ttf",
                                              size * scale))
        image.save(path)
