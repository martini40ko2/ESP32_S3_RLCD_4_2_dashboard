#!/usr/bin/env python3
"""
Host-side preview renderer for the four device screens.

The real panel is 400x300 1-bit (ST7305) and is drawn by src/main.cpp with U8g2.
This script mirrors the *coordinates and logic* of the drawing code so the README
can show what each screen looks like without a camera. It is NOT firmware code and
is never compiled into the device image: fonts are approximated with Arial
(helvB* ~ Arial Bold, logisoso46 ~ Arial Narrow Bold) and the weather icons are the
real 2-bit bitmaps from src/weathericons.h.

Usage:  python tools/render_screens.py
Output: docs/img/view0-dashboard.png ... view3-config.png (800x600, 2x scale)
"""
import math
import os
import re

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "img")
W, H = 400, 300
S = 2  # render scale

ARIAL = r"C:\Windows\Fonts\arialbd.ttf"
ARIAL_NARROW = r"C:\Windows\Fonts\ARIALNB.TTF"
CAP_RATIO = 0.716  # Arial cap height / font size

# ---------------------------------------------------------------- primitives


class G:
    def __init__(self):
        self.im = Image.new("L", (W * S, H * S), 255)
        self.d = ImageDraw.Draw(self.im)
        self.font = None
        self._fonts = {}

    # fonts -------------------------------------------------------------
    def set_font(self, cap, narrow=False):
        path = ARIAL_NARROW if narrow else ARIAL
        key = (path, cap)
        if key not in self._fonts:
            self._fonts[key] = ImageFont.truetype(path, round(cap / CAP_RATIO * S))
        self.font = self._fonts[key]

    def text(self, x, y, s, fill=0):
        self.d.text((x * S, y * S), s, font=self.font, fill=fill, anchor="ls")

    def text_w(self, s):
        return self.d.textlength(s, font=self.font) / S

    # shapes ------------------------------------------------------------
    def box(self, x, y, w, h, fill=0):
        self.d.rectangle([x * S, y * S, (x + w) * S - 1, (y + h) * S - 1], fill=fill)

    def frame(self, x, y, w, h):
        self.d.rectangle([x * S, y * S, (x + w) * S - 1, (y + h) * S - 1], outline=0, width=S)

    def rframe(self, x, y, w, h, r):
        self.d.rounded_rectangle([x * S, y * S, (x + w) * S - 1, (y + h) * S - 1],
                                 radius=r * S, outline=0, width=S)

    def hline(self, x, y, w):
        self.d.rectangle([x * S, y * S, (x + w) * S - 1, y * S + S - 1], fill=0)

    def vline(self, x, y, h):
        self.d.rectangle([x * S, y * S, x * S + S - 1, (y + h) * S - 1], fill=0)

    def circle(self, cx, cy, r):
        self.d.ellipse([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], outline=0, width=S)

    def disc(self, cx, cy, r):
        self.d.ellipse([(cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S], fill=0)

    def line(self, x0, y0, x1, y1):
        self.d.line([x0 * S, y0 * S, x1 * S, y1 * S], fill=0, width=S)

    def pixel(self, x, y):
        self.d.point((x * S, y * S), fill=0)

    def poly(self, pts):
        self.d.polygon([(x * S, y * S) for x, y in pts], fill=0)

    def icon(self, path, cx, cy):
        im = Image.open(path).convert("RGBA")
        w, h = im.size
        x, y = cx - w // 2, cy - h // 2
        px = im.load()
        for j in range(h):
            for i in range(w):
                if px[i, j][3] > 128:
                    self.d.rectangle([(x + i) * S, (y + j) * S, (x + i) * S + S - 1, (y + j) * S + S - 1], fill=0)

    def save(self, name):
        os.makedirs(OUT, exist_ok=True)
        self.im.save(os.path.join(OUT, name), optimize=True)


def centered(g, baseline_y, s, fill=0):
    g.text((W - g.text_w(s)) / 2, baseline_y, s, fill=fill)


# ---------------------------------------------------------------- weather icons

ICON_W, ICON_H = {}, {}


def load_icons():
    txt = open(os.path.join(ROOT, "src", "weathericons.h"), encoding="utf-8", errors="replace").read()
    for name in ("sunny", "partlysunny", "partlycloudy", "mostlycloudy", "cloudy",
                 "rain", "chancerain", "tstorms", "snow", "sleet", "fog", "hazy", "clear",
                 "minisunny", "minipartlysunny", "minipartlycloudy", "minimostlycloudy",
                 "minicloudy", "minirain", "minichancerain", "minitstorms", "minisnow"):
        m = re.search(r"const char %s\[\] PROGMEM = \{(.*?)\};" % name, txt, re.S)
        if not m:
            continue
        data = bytes(int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]{2})", m.group(1)))
        ICON_W[name] = ((data[2] << 8) | data[3], (data[4] << 8) | data[5], data)


def draw_icon(g, cx, cy, name):
    w, h, data = ICON_W[name]
    bpr = (w + 3) // 4
    x0, y0 = cx - w // 2, cy - h // 2
    for row in range(h):
        for col in range(w):
            if (data[6 + row * bpr + col // 4] >> (6 - 2 * (col % 4))) & 3:
                g.pixel(x0 + col, y0 + row)


# ---------------------------------------------------------------- 7-segment

DIGITS = [0b00111111, 0b00000110, 0b01011011, 0b01001111, 0b01100110,
          0b01101101, 0b01111101, 0b00000111, 0b01111111, 0b01101111]


def hseg(g, x, y, l, t):
    t2 = t // 2
    g.poly([(x, y), (x + t2, y - t2), (x + t2, y - t2 + t - 1)])
    g.poly([(x + l - 1, y), (x + l - 1 - t2, y - t2), (x + l - 1 - t2, y - t2 + t - 1)])
    g.box(x + t2, y - t2, l - 2 * t2, t)


def vseg(g, x, y, l, t):
    t2 = t // 2
    g.poly([(x, y), (x - t2, y + t2), (x - t2 + t - 1, y + t2)])
    g.poly([(x, y + l - 1), (x - t2, y + l - 1 - t2), (x - t2 + t - 1, y + l - 1 - t2)])
    g.box(x - t2, y + t2, t, l - 2 * t2)


def draw_digit(g, x, y, d, w, h, t):
    seg = DIGITS[d]
    gap = 2
    if seg & 0x01: hseg(g, x + gap, y, w - 2 * gap, t)
    if seg & 0x02: vseg(g, x + w, y + gap, h // 2 - gap - gap // 2, t)
    if seg & 0x04: vseg(g, x + w, y + h // 2 + gap // 2, h // 2 - gap - gap // 2, t)
    if seg & 0x08: hseg(g, x + gap, y + h, w - 2 * gap, t)
    if seg & 0x10: vseg(g, x, y + h // 2 + gap // 2, h // 2 - gap - gap // 2, t)
    if seg & 0x20: vseg(g, x, y + gap, h // 2 - gap - gap // 2, t)
    if seg & 0x40: hseg(g, x + gap, y + h // 2, w - 2 * gap, t)


# ---------------------------------------------------------------- view 0

PL_MONTHS = ["Styczen", "Luty", "Marzec", "Kwiecien", "Maj", "Czerwiec",
             "Lipiec", "Sierpien", "Wrzesien", "Pazdziernik", "Listopad", "Grudzien"]
WEEKDAYS = ["Pn", "Wt", "Sr", "Cz", "Pt", "Sb", "Nd"]
MINI_WEEKDAYS = ["P", "W", "S", "C", "P", "S", "N"]


def draw_battery(g, percent):
    x, y = 350, 10
    g.frame(x, y, 30, 15)
    g.box(x + 30, y + 4, 3, 7)
    fw = percent * 26 // 100
    if fw:
        g.box(x + 2, y + 2, fw, 11)
    g.set_font(8)
    g.text(x - 30, y + 12, "%d%%" % percent)


def draw_clock(g, hh, mm, ss):
    digitW, digitH, thick, space, colonW = 32, 58, 8, 14, 6
    total = 6 * digitW + 2 * colonW + 7 * space
    x, y = (W - total) // 2, 38
    for idx, d in enumerate([hh // 10, hh % 10, None, mm // 10, mm % 10, None, ss // 10, ss % 10]):
        if d is None:
            g.box(x, y + digitH // 3 - colonW // 2, colonW, colonW)
            g.box(x, y + 2 * digitH // 3 - colonW // 2, colonW, colonW)
            x += colonW + space
        else:
            draw_digit(g, x, y, d, digitW, digitH, thick)
            x += digitW + space


def draw_calendars(g, month, year, today, today_wday, days_curr, days_next):
    startY = 120
    first_wday = (today_wday - (today - 1)) % 7
    next_month = (month + 1) % 12
    next_year = year + (1 if next_month == 0 else 0)
    first_next = (first_wday + days_curr) % 7

    mainX, cellW, cellH, gridY = 5, 35, 24, startY + 25
    g.set_font(14)
    g.text(mainX + 5, startY, "%s %04d" % (PL_MONTHS[month], year))
    g.rframe(mainX + 5 * cellW + 2, gridY - 14, 2 * cellW - 4, 6 * cellH + 22, 4)

    g.set_font(10)
    for i, wd in enumerate(WEEKDAYS):
        g.text(mainX + i * cellW + 9, gridY, wd)

    row = 1
    g.set_font(12)
    for d in range(1, days_curr + 1):
        col = (first_wday + d - 1) % 7
        x = mainX + col * cellW + (13 if d < 10 else 9)
        y = gridY + row * cellH
        if d == today:
            g.box(mainX + col * cellW + 2, y - 13, 31, 18, fill=0)
            g.text(x, y, str(d), fill=255)
        else:
            g.text(x, y, str(d))
        if col == 6:
            row += 1

    g.vline(256, startY - 15, 195)

    miniX, miniCellW, miniCellH, miniGridY = 265, 18, 18, startY + 22
    g.set_font(10)
    g.text(miniX + 5, startY, "%s %04d" % (PL_MONTHS[next_month], next_year))
    g.rframe(miniX + 5 * miniCellW + 1, miniGridY - 11, 2 * miniCellW - 2, 6 * miniCellH + 16, 3)

    g.set_font(8)
    for i, wd in enumerate(MINI_WEEKDAYS):
        g.text(miniX + i * miniCellW + 6, miniGridY, wd)

    row = 1
    for d in range(1, days_next + 1):
        col = (first_next + d - 1) % 7
        x = miniX + col * miniCellW + (6 if d < 10 else 3)
        y = miniGridY + row * miniCellH
        g.text(x, y, str(d))
        if col == 6:
            row += 1


def draw_environment(g, temp, hum):
    lineY = 258
    g.hline(256, lineY, 144)
    g.set_font(12)
    s = "%.1f\u00b0C  %.1f%%" % (temp, hum)
    g.text(256 + (144 - g.text_w(s)) / 2, lineY + 28, s)


def view0():
    g = G()
    draw_battery(g, 87)
    draw_clock(g, 14, 32, 7)      # Sun 27 Dec 2026, 14:32
    draw_calendars(g, 11, 2026, 27, 6, 31, 31)
    draw_environment(g, 21.4, 43.0)
    g.save("view0-dashboard.png")


# ---------------------------------------------------------------- view 1 / 3

COG = os.path.join(ROOT, "tools", "assets", "cog-6x.png")


def panel_header(g, title, icon_y, title_y):
    g.frame(10, 10, 380, 280)
    g.frame(12, 12, 376, 276)
    g.icon(COG, W // 2, icon_y)
    g.set_font(18)
    g.text((W - g.text_w(title)) / 2, title_y, title)


def exit_hint(g, y):
    g.set_font(8)
    centered(g, y, "[ Press KEY to return ]")


def view1():
    g = G()
    panel_header(g, "SERVICE MODE", 90, 140)
    g.set_font(12)
    centered(g, 180, "USB port is now active.")
    centered(g, 205, "You can safely upload code.")
    g.set_font(8)
    centered(g, 250, "System time: 14:32:07")
    exit_hint(g, 270)
    g.save("view1-service.png")


def view3():
    g = G()
    panel_header(g, "CONFIG MODE", 80, 125)
    g.set_font(12)
    centered(g, 152, "Network (AP):")
    centered(g, 172, "ESP32-Konf")
    centered(g, 196, "Password: esp32konfig")
    centered(g, 222, "http://192.168.4.1")
    g.set_font(8)
    centered(g, 238, "Clients connected: 1")
    centered(g, 252, "Connect your phone to this network and open the URL.")
    exit_hint(g, 270)
    g.save("view3-config.png")


# ---------------------------------------------------------------- view 2

WX_MARGIN = 6
WX_BAND_H = 22
WX_HERO_Y0 = 24
WX_HERO_W = 226
WX_RAIL_X = 230
WX_RAIL_W = 164
WX_CARD_Y0 = 24
WX_CARD_H = 66
WX_CARD_GAP = 4
WX_INDOOR_Y = 236
WX_INDOOR_H = 40
WX_FOOT_Y = 280
FULL_WEEKDAYS = ["Poniedzialek", "Wtorek", "Sroda", "Czwartek", "Piatek", "Sobota", "Niedziela"]


def draw_wind_arrow(g, cx, cy, r, deg):
    a = math.radians(deg + 180.0)
    dx, dy = round(math.sin(a) * r), round(-math.cos(a) * r)
    g.line(cx - dx // 2, cy - dy // 2, cx + dx // 2, cy + dy // 2)
    h1, h2 = a + 2.6, a - 2.6
    tipx, tipy = cx + dx // 2, cy + dy // 2
    g.line(tipx, tipy, tipx - round(math.sin(h1) * 6), tipy + round(math.cos(h1) * 6))
    g.line(tipx, tipy, tipx - round(math.sin(h2) * 6), tipy + round(math.cos(h2) * 6))


def draw_moon(g, cx, cy, r, ill):
    g.circle(cx, cy, r)
    waxing = ill <= 0.5 or ill >= 0.5  # keep simple: illuminate left->right
    for y in range(cy - r, cy + r + 1):
        dy = int(math.sqrt(max(0, r * r - (y - cy) ** 2)))
        if dy == 0:
            continue
        left, right = cx - dy, cx + dy
        term = left + int(2 * dy * (1.0 - ill))
        for x in range(term + 1, right + 1):
            g.pixel(x, y)


def view2():
    g = G()
    # --- top band
    g.box(0, 0, W, WX_BAND_H)
    g.set_font(10)
    g.text(WX_MARGIN, 15, "Ruda Slaska", fill=255)
    g.set_font(8)
    date = "Sun 27.12.2026"
    g.text((W - g.text_w(date)) / 2, 15, date, fill=255)
    g.set_font(12)
    tm = "14:32"
    g.text(W - g.text_w(tm) - WX_MARGIN, 16, tm, fill=255)
    g.hline(0, WX_BAND_H, W)

    # --- hero
    top = WX_HERO_Y0
    g.set_font(8)
    g.text(WX_MARGIN, top + 16, "TERAZ")
    draw_icon(g, 58, top + 70, "partlycloudy")

    temp = "2.4"
    whole, frac = temp.split(".")
    g.set_font(46, narrow=True)
    tw = g.text_w(whole)
    g.text(116, top + 76, whole)
    g.set_font(10)
    g.text(116 + tw + 1, top + 76, "." + frac)
    fw = g.text_w("." + frac)
    g.circle(116 + tw + fw + 7, top + 48, 4)
    g.set_font(14)
    g.text(116 + tw + fw + 13, top + 62, "C")

    g.set_font(8)
    g.text(116, top + 94, "odcz. 0.8\u00b0C")
    g.set_font(12)
    desc = "Zachmurzenie male"
    # firmware przycina opis do WX_HERO_W - 2*WX_MARGIN
    while len(desc) > 3 and g.text_w(desc) > WX_HERO_W - 2 * WX_MARGIN:
        desc = desc[:-1]
    g.text(WX_MARGIN, top + 140, desc)
    draw_wind_arrow(g, 12, top + 152, 9, 225)
    g.set_font(8)
    g.text(26, top + 156, "4.2 m/s SW . 78% . 1012 hPa")

    # --- forecast cards
    days = [
        (0, 28, "minipartlycloudy", -1.0, 2.4),
        (1, 29, "minicloudy", 1.0, 0.0),
        (2, 30, "minirain", 3.0, 0.6),
    ]
    max_rain = max(max(d[4] for d in days), 3.0)
    for i, (wd, dom, icon, t, rain) in enumerate(days):
        fx = WX_RAIL_X
        fy = WX_CARD_Y0 + i * (WX_CARD_H + WX_CARD_GAP)
        g.rframe(fx, fy, WX_RAIL_W, WX_CARD_H, 4)
        g.box(fx + 1, fy + 1, WX_RAIL_W - 2, 13)
        g.set_font(10)
        g.text(fx + 8, fy + 12, "%s %d" % (FULL_WEEKDAYS[wd], dom), fill=255)
        draw_icon(g, fx + 42, fy + 39, icon)
        g.set_font(14)
        g.text(fx + 80, fy + 31, "%.0f\u00b0C" % t)
        g.set_font(8)
        g.text(fx + 80, fy + 43, "%.1f mm" % rain)
        g.frame(fx + 80, fy + 50, 68, 7)
        fill = int(rain / max_rain * 66)
        if fill > 0:
            g.box(fx + 81, fy + 51, fill, 5)

    # --- sun arc + moon
    cx, cy, Rx, Ry = 113, 236, 98, 46
    for a in range(0, 181, 2):
        rad = math.radians(a)
        g.pixel(cx - round(math.cos(rad) * Rx), cy - round(math.sin(rad) * Ry))
    g.hline(cx - Rx, cy, 2 * Rx)
    p = (14 * 60 + 32 - (7 * 60 + 42)) / ((15 * 60 + 45) - (7 * 60 + 42))
    rad = p * math.pi
    sx, sy = cx - round(math.cos(rad) * Rx), cy - round(math.sin(rad) * Ry)
    g.circle(sx, sy, 6)
    g.disc(sx, sy, 3)

    g.set_font(8)
    g.text(cx - Rx, cy + 12, "wsch 06:12")
    s = "zach 15:52"
    g.text(cx + Rx - g.text_w(s), cy + 12, s)
    draw_moon(g, 22, 262, 10, 0.78)
    g.set_font(8)
    g.text(40, 266, "Pelnia")

    # --- indoor card
    g.rframe(WX_RAIL_X, WX_INDOOR_Y, WX_RAIL_W, WX_INDOOR_H, 4)
    g.box(WX_RAIL_X + 1, WX_INDOOR_Y + 1, WX_RAIL_W - 2, 13)
    g.set_font(10)
    g.text(WX_RAIL_X + 8, WX_INDOOR_Y + 12, "Wewnatrz", fill=255)
    g.set_font(14)
    g.text(WX_RAIL_X + 10, WX_INDOOR_Y + 33, "21.4\u00b0C")
    s = "43%"
    g.text(WX_RAIL_X + WX_RAIL_W - g.text_w(s) - 10, WX_INDOOR_Y + 33, s)

    # --- footer
    g.hline(0, WX_FOOT_Y - 4, W)
    g.set_font(8)
    g.text(WX_MARGIN, WX_FOOT_Y + 10, "< widok")
    s = "akt. 14:30"
    g.text(W - g.text_w(s) - WX_MARGIN, WX_FOOT_Y + 10, s)

    g.save("view2-weather.png")


if __name__ == "__main__":
    load_icons()
    view0()
    view1()
    view2()
    view3()
    print("wrote 4 previews into", OUT)
