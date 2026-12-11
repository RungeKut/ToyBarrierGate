# -*- coding: utf-8 -*-
"""Схемы для документации: обложка, подключение, кнопка, звук и четыре варианта питания.

Запуск из корня проекта: python tools/make_diagrams.py
Результат — PNG в docs/images/. Нужен matplotlib.
"""

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from matplotlib.patches import Arc, Circle

import plotstyle as S

OUT_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "docs", "images")
FILES = ["hero.png", "wiring.png", "button.png", "speaker.png", "power-usb.png", "power-boost5.png",
         "power-boostvin.png", "power-direct.png"]

POST = "#556070"        # Стойка шлакбаума
CAR = "#3568c0"         # Игрушечная машинка
CAR_TOP = "#8aa4e3"
CAR_GLASS = "#dbe6f7"
BOARD = "#e6f4f5"       # Заливка блока Arduino
MODULE = "#eaf0fb"      # Заливка блока ULN2003
CONVERTER = "#fff5e3"   # Заливка блока преобразователя
WIRE_INK = "#2b3440"    # Земля и сигнальные линии
WIRE_RED = "#d64545"
COIL_COLORS = ["#3b6fd4", "#e57ea8", "#d9a800", "#e07a2a"]   # Провода мотора: A, B, C, D
COIL_NAMES = ["синий", "розовый", "жёлтый", "оранжевый"]


def sheet(w_in, h_in):
    """Холст шириной 100 единиц; единицы одинаковы по обеим осям."""
    fig, (ax,) = S.canvas(w_in, h_in)
    ax.set_xlim(0, 100)
    ax.set_ylim(0, 100.0 * h_in / w_in)
    ax.set_aspect("equal")
    return fig, ax


def circle(ax, x, y, r, fc, ec="none", lw=1.0, z=4):
    """Круг."""
    ax.add_patch(Circle((x, y), r, facecolor=fc, edgecolor=ec, lw=lw, zorder=z))


def line(ax, pts, color, lw=1.0, z=3, ls="-"):
    """Ломаная без стрелки."""
    ax.plot([p[0] for p in pts], [p[1] for p in pts], color=color, lw=lw, zorder=z, linestyle=ls,
            solid_capstyle="round", solid_joinstyle="round")


def pin(ax, x, y, color, name=None, name_dx=0.0, ha="left", faint=False):
    """Вывод на краю блока: квадрат 1,2×1,2 с центром (x, y) и подпись рядом."""
    S.rbox(ax, x - 0.6, y - 0.6, 1.2, 1.2, fc="#ffffff", ec=color, lw=1.0, r=0.15, z=5)
    if name is not None:
        S.label(ax, x + name_dx, y, name, size=8.5, weight="bold", ha=ha,
                color=S.GREY if faint else S.INK, z=6)


def chip(ax, x_right, y, text, color, size=9):
    """Плашка-вердикт: текст на светлом фоне, правый край в x_right."""
    width = len(text) * size * 0.5 / 7.2 + 3.2
    S.rbox(ax, x_right - width, y - 1.9, width, 3.8, fc=color, ec="none", r=1.4, z=2)
    S.label(ax, x_right - width / 2, y, text, size=size, weight="bold", color=S.INK)


# ================================= Обложка =================================

def boom(ax, pivot, length, deg, ghost=False):
    """Стрела с красно-белыми полосами под углом deg; ghost — контур опущенной стрелы."""
    half = 0.95
    if ghost:
        pts = [(0, -half), (length, -0.45 * half), (length, 0.45 * half), (0, half)]
        S.polygon(ax, S.place(pts, pivot[0], pivot[1], deg), "#ffffff", ec=S.GREY, lw=1.0, z=3,
                  alpha=0.55, ls=(0, (3, 2)))
        return
    tail = [(-4.0, -1.5), (-0.6, -1.5), (-0.6, 1.5), (-4.0, 1.5)]
    S.polygon(ax, S.place(tail, pivot[0], pivot[1], deg), S.INK, z=4)
    count = 6
    for k in range(count):
        u0, u1 = length * k / count, length * (k + 1) / count
        w0 = half * (1.0 - 0.5 * k / count)
        w1 = half * (1.0 - 0.5 * (k + 1) / count)
        seg = [(u0, -w0), (u1, -w1), (u1, w1), (u0, w0)]
        S.polygon(ax, S.place(seg, pivot[0], pivot[1], deg), S.RED if k % 2 == 0 else "#ffffff",
                  ec=S.RED, lw=0.7, z=5)


def car(ax, x, ground):
    """Игрушечная машинка: левый нижний угол кузова в (x, ground + 1.6)."""
    y0 = ground + 1.6
    S.rbox(ax, x, y0, 13.5, 3.2, fc=CAR, ec="none", r=0.9, z=4)
    S.polygon(ax, [(x + 2.6, y0 + 3.0), (x + 4.2, y0 + 5.9), (x + 9.0, y0 + 5.9), (x + 10.6, y0 + 3.0)],
              CAR_TOP, z=4)
    S.polygon(ax, [(x + 4.6, y0 + 3.4), (x + 5.3, y0 + 5.2), (x + 7.6, y0 + 5.2), (x + 7.6, y0 + 3.4)],
              CAR_GLASS, z=5)
    S.polygon(ax, [(x + 8.2, y0 + 3.4), (x + 8.2, y0 + 5.2), (x + 8.8, y0 + 5.2), (x + 9.8, y0 + 3.4)],
              CAR_GLASS, z=5)
    for wx in (x + 3.0, x + 10.5):
        circle(ax, wx, y0, 1.6, S.INK, z=6)
        circle(ax, wx, y0, 0.65, S.GREY, z=7)


def hero():
    """Обложка: шлакбаум с поднятой стрелой и главные числа проекта."""
    fig, ax = sheet(10, 4.2)
    S.rbox(ax, 0, 0, 100, 42, fc=S.SKY, ec="#dbe5f0", lw=1.0, r=1.6, z=0)

    ground = 7.2
    px, py = 20.4, 28.2
    length, deg = 15.0, 50.0
    line(ax, [(2.5, ground), (46.5, ground)], S.INK, lw=2.0, z=2)
    for x in range(4, 46, 2):
        line(ax, [(x, ground), (x - 1.1, ground - 1.3)], S.GREY, lw=0.8, z=2)
    car(ax, 26.5, ground)
    boom(ax, (px, py), length, 0.0, ghost=True)
    ax.add_patch(Arc((px, py), 2 * (length + 2.0), 2 * (length + 2.0), theta1=0, theta2=deg, color=S.GREY,
                     lw=1.2, linestyle=(0, (4, 3)), zorder=2))
    a = math.radians(deg / 2)
    S.label(ax, px + 19.4 * math.cos(a), py + 19.4 * math.sin(a), "90°", size=11, weight="bold",
            color=S.MUTED)
    S.rbox(ax, px - 1.8, ground - 0.4, 3.6, py - ground + 0.4, fc=POST, r=0.5, z=3)
    boom(ax, (px, py), length, deg)
    circle(ax, px, py, 1.9, S.INK, z=8)
    circle(ax, px, py, 0.75, "#dfe4ea", z=9)

    S.label(ax, 50, 34.6, "Игрушечный шлагбаум", size=24, weight="bold", ha="left")
    S.label(ax, 50, 28.8, "Arduino UNO · ULN2003 · 28BYJ-48", size=12.5, color=S.MUTED, ha="left")
    S.label(ax, 50, 23.4, "Стрела поднимается и опускается на 90° за 4 секунды", size=10.5, ha="left")
    S.label(ax, 50, 20.2, "с плавным разгоном и торможением — и так по кругу", size=10.5, ha="left")

    tiles = [("4 с", "подъём\nи опускание"), ("90°", "ход\nстрелы"),
             ("408", "полушагов/с\nна пике"), ("до 40 ч", "от аккумулятора\n2000 мА·ч")]
    x = 50.0
    for big, small in tiles:
        S.rbox(ax, x, 3.0, 11.0, 11.5, fc="#ffffff", ec="#d5e0ec", lw=1.0, r=1.0, z=2)
        S.label(ax, x + 5.5, 10.4, big, size=15, weight="bold", color=S.RED, z=5)
        S.label(ax, x + 5.5, 6.2, small, size=8, color=S.MUTED, z=5)
        x += 12.33
    S.save(fig, os.path.join(OUT_DIR, "hero.png"))


# =============================== Подключение ===============================

def uno_block(ax, x, y, w, h, pin_name, pin_y, title):
    """Блок Arduino UNO с одним подписанным выводом на левом краю."""
    S.rbox(ax, x, y, w, h, fc=BOARD, ec=S.TEAL, lw=1.4, r=0.8, z=2)
    S.label(ax, x + w / 2, y + h * 0.70, title, size=11, weight="bold", color=S.TEAL, z=5)
    S.label(ax, x + w / 2, y + h * 0.36, "ULN2003 + 28BYJ-48", size=8.5, color=S.MUTED, z=5)
    S.rbox(ax, x - 0.5, pin_y - 1.4, 3.0, 2.8, fc="#ffffff", ec=S.TEAL, lw=1.0, r=0.3, z=4)
    S.label(ax, x + 1.0, pin_y, pin_name, size=8.5, weight="bold", color=S.TEAL, z=6)


def wiring():
    """Схема подключения: выводы UNO → входы модуля → мотор."""
    fig, ax = sheet(10, 5.8)
    S.label(ax, 2, 55.6, "Подключение: Arduino UNO → модуль ULN2003 → мотор 28BYJ-48", size=11,
            weight="bold", ha="left")

    # --- Arduino UNO ---
    S.rbox(ax, 3, 5, 24, 46, fc=BOARD, ec=S.TEAL, lw=1.4, r=0.8, z=2)
    S.label(ax, 15, 47.6, "Arduino UNO", size=11, weight="bold", color=S.TEAL, z=5)
    S.rbox(ax, 6, 7, 12, 35.5, fc=S.TEAL, r=0.6, z=3)
    S.label(ax, 12, 26.5, "ATmega\n328P", size=9.5, weight="bold", color="#ffffff", z=5)
    signals = [("D13", 40.5, True), ("D12", 36.0, False), ("D11", 32.0, False), ("D10", 28.0, False),
               ("D9", 24.0, False), ("D8", 20.0, True), ("5V", 13.5, False), ("GND", 9.0, False)]
    for name, y, faint in signals:
        color = S.GREY if faint else S.TEAL
        line(ax, [(18, y), (26.2, y)], color, lw=0.9, z=4)
        S.label(ax, 25.6, y, name, size=8.5, weight="bold", ha="right", color=S.GREY if faint else S.INK, z=6)
        pin(ax, 27.0, y, color, faint=faint)

    # --- Модуль ULN2003 ---
    S.rbox(ax, 45, 5, 28, 46, fc=MODULE, ec=S.BLUE, lw=1.4, r=0.8, z=2)
    S.label(ax, 59, 47.6, "Модуль ULN2003", size=11, weight="bold", color=S.BLUE, z=5)
    S.rbox(ax, 53, 19, 12, 22, fc=S.INK, r=0.6, z=3)
    S.label(ax, 59, 30, "ULN2003", size=9, weight="bold", color="#ffffff", z=5)
    for k, y in enumerate((36.0, 32.0, 28.0, 24.0)):
        pin(ax, 44.4, y, S.BLUE, "IN%d" % (k + 1), name_dx=2.2)
        line(ax, [(49.3, y), (53, y)], S.MUTED, lw=1.0, z=4)
        line(ax, [(65, y), (71.4, y)], S.MUTED, lw=1.0, z=4)
        S.label(ax, 68.2, y, "OUT%d" % (k + 1), size=7.5, color=S.MUTED, z=6)
        ax.texts[-1].set_bbox(dict(boxstyle="square,pad=0.15", fc=MODULE, ec="none"))
        pin(ax, 72.6, y, S.BLUE)
    pin(ax, 44.4, 13.5, S.BLUE, "+", name_dx=2.2)
    pin(ax, 44.4, 9.0, S.BLUE, "−", name_dx=2.2)
    pin(ax, 72.6, 13.5, S.BLUE)
    line(ax, [(49.3, 13.5), (71.4, 13.5)], WIRE_RED, lw=1.8, z=4)
    line(ax, [(49.3, 9.0), (59, 9.0), (59, 19)], WIRE_INK, lw=1.0, z=4)
    S.label(ax, 55, 15.5, "+5 В на мотор", size=7.5, color=WIRE_RED, z=6)
    ax.texts[-1].set_bbox(dict(boxstyle="square,pad=0.15", fc=MODULE, ec="none"))

    # --- Мотор 28BYJ-48 ---
    S.rbox(ax, 79, 5, 19, 46, fc="#f2f4f6", ec=S.GREY, lw=1.2, r=0.8, z=2)
    S.label(ax, 88.5, 47.6, "28BYJ-48", size=11, weight="bold", z=5)
    S.label(ax, 88.5, 44.3, "5 В · редуктор 1:64", size=8.5, color=S.MUTED, z=5)
    line(ax, [(88.8, 13.5), (88.8, 36.0)], WIRE_RED, lw=1.8, z=4)
    for k, y in enumerate((36.0, 32.0, 28.0, 24.0)):
        pin(ax, 77.4, y, S.GREY)
        line(ax, [(78.0, y), (81.5, y)], COIL_COLORS[k], lw=1.8, z=4)
        S.rbox(ax, 81.5, y - 1.3, 7.3, 2.6, fc="#ffffff", ec=S.INK, lw=0.9, r=0.3, z=4)
        S.label(ax, 84.4, y, "ABCD"[k], size=8.5, weight="bold", z=6)
        S.label(ax, 90.6, y, COIL_NAMES[k], size=8, color=S.MUTED, ha="left", z=6)
    pin(ax, 77.4, 13.5, S.GREY)
    S.wire(ax, [(78.0, 13.5), (88.0, 13.5)], WIRE_RED, lw=1.8, z=4)
    S.label(ax, 83, 15.5, "общий провод", size=7.5, color=WIRE_RED, z=6)

    # --- Соединения ---
    for y in (36.0, 32.0, 28.0, 24.0):
        S.wire(ax, [(27.6, y), (43.7, y)], WIRE_INK, lw=1.8, z=4)
    for y in (13.5, 9.0):
        S.wire(ax, [(27.6, y), (43.7, y)], WIRE_RED if y == 13.5 else WIRE_INK, lw=1.8, z=4)
    S.label(ax, 35.6, 40.9, "входы IN1…IN4\nнадеты на D12…D9", size=8.5, color=S.MUTED)
    S.label(ax, 35.6, 15.4, "+5 В", size=8.5, color=WIRE_RED)
    for k, y in enumerate((36.0, 32.0, 28.0, 24.0)):
        S.wire(ax, [(73.2, y), (76.7, y)], COIL_COLORS[k], lw=1.8, z=4)
    S.wire(ax, [(73.2, 13.5), (76.7, 13.5)], WIRE_RED, lw=1.8, z=4)
    S.label(ax, 75, 39.2, "шлейф", size=8, color=S.MUTED)
    S.save(fig, os.path.join(OUT_DIR, "wiring.png"))


# =============================== Кнопка и звук ===============================

def uno_side(ax, y0, h, pins):
    """Блок Arduino UNO слева с подписанными выводами на правом крае; pins — [(имя, y)]."""
    S.rbox(ax, 3, y0, 24, h, fc=BOARD, ec=S.TEAL, lw=1.4, r=0.8, z=2)
    S.label(ax, 15, y0 + h - 2.2, "Arduino UNO", size=11, weight="bold", color=S.TEAL, z=5)
    for name, y in pins:
        line(ax, [(18, y), (26.2, y)], S.TEAL, lw=0.9, z=4)
        S.label(ax, 25.6, y, name, size=8.5, weight="bold", ha="right", z=6)
        pin(ax, 27.0, y, S.TEAL)


def button():
    """Кнопка: между D13 и GND, без резистора — подтяжка включена в контроллере."""
    fig, ax = sheet(10, 2.0)
    top, bottom = 10.2, 4.7          # Провода D13 и GND
    left, right = 58.5, 69.5         # Неподвижные выводы кнопки
    S.label(ax, 2, 18.6, "Кнопка: между выводом D13 и GND", size=11, weight="bold", ha="left")
    uno_side(ax, 2.6, 11.2, [("D13", top), ("GND", bottom)])

    S.rbox(ax, 54.0, 5.7, 20.0, 10.5, fc="none", ec=S.GREY, lw=1.0, r=0.6, ls=(0, (4, 3)), z=1)
    S.wire(ax, [(27.6, top), (left - 0.7, top)], WIRE_INK, lw=1.8, arrow=False)
    circle(ax, left, top, 0.6, S.INK, z=6)
    circle(ax, right, top, 0.6, S.INK, z=6)
    line(ax, [(left - 1.6, top + 2.1), (right + 1.6, top + 1.3)], S.INK, lw=2.2, z=6)   # Планка над выводами
    S.wire(ax, [(right + 0.6, top), (77.5, top), (77.5, bottom), (27.6, bottom)], WIRE_INK, lw=1.8,
           arrow=False)
    S.label(ax, 64.0, 14.8, "SB1 — тактовая кнопка", size=8.5, weight="bold", z=6)
    S.label(ax, 64.0, 7.9, "планка замыкает выводы", size=8, color=S.MUTED, z=6)

    S.label(ax, 29.6, 8.8, "резистор не нужен: подтяжка к 5 В", size=8, color=S.MUTED, ha="left")
    S.label(ax, 29.6, 7.5, "уже в контроллере. Нажатие", size=8, color=S.MUTED, ha="left")
    S.label(ax, 29.6, 6.2, "соединяет D13 с GND", size=8, color=S.MUTED, ha="left")
    S.label(ax, 2, 1.1, "Кнопка нормально разомкнутая, любая на замыкание. Дребезг контактов обрабатывает "
            "прошивка.", size=8.5, color=S.MUTED, ha="left")
    S.save(fig, os.path.join(OUT_DIR, "button.png"))


def resistor(ax, x, y, text, w=9.0):
    """Резистор горизонтально: левый край в x, ось на y."""
    S.rbox(ax, x, y - 1.3, w, 2.6, fc="#ffffff", ec=S.INK, lw=1.0, r=0.4, z=4)
    S.label(ax, x + w / 2, y, text, size=8.5, weight="bold", z=6)


def diode(ax, x, anode_y, cathode_y, name):
    """Диод вертикально между двумя точками линии: анода на anode_y, катода (плашка со штрихом)
    на cathode_y; сама линия-провод уже проведена."""
    S.polygon(ax, [(x - 1.3, anode_y), (x + 1.3, anode_y), (x, cathode_y)], "#ffffff", ec=S.INK, lw=1.0, z=4)
    line(ax, [(x - 1.3, cathode_y), (x + 1.3, cathode_y)], S.INK, lw=1.8, z=5)
    S.label(ax, x + 1.8, 0.5 * (anode_y + cathode_y), name, size=8.5, weight="bold", ha="left", z=6)


def transistor_npn(ax, cx, cy):
    """Транзистор NPN: база слева, коллектор вправо-вверх, эмиттер со стрелкой вправо-вниз."""
    circle(ax, cx, cy, 3.6, "#ffffff", ec=S.INK, lw=1.1, z=4)
    bar = cx - 1.9
    line(ax, [(bar, cy - 1.9), (bar, cy + 1.9)], S.INK, lw=2.2, z=5)
    line(ax, [(bar, cy + 0.9), (cx + 2.0, cy + 2.9)], S.INK, lw=1.1, z=5)
    line(ax, [(bar, cy - 0.9), (cx + 2.0, cy - 2.9)], S.INK, lw=1.1, z=5)
    length = math.hypot(2.0, 1.8)
    ux, uy = 2.0 / length, -1.8 / length   # Направление эмиттера
    tip = (cx + 2.0, cy - 2.9)
    tail = (tip[0] - ux * 1.5, tip[1] - uy * 1.5)
    S.polygon(ax, [tip, (tail[0] - uy * 0.55, tail[1] + ux * 0.55), (tail[0] + uy * 0.55, tail[1] - ux * 0.55)],
              S.INK, z=6)
    S.label(ax, cx + 0.1, cy, "NPN", size=7, weight="bold", color=S.MUTED, z=6)


def speaker(ax, x, y):
    """Динамик: коробка от x и раструб вправо; выводы слева и справа на оси y."""
    S.rbox(ax, x, y - 2.6, 4.0, 5.2, fc="#ffffff", ec=S.INK, lw=1.0, r=0.3, z=4)
    S.polygon(ax, [(x + 4.0, y - 2.6), (x + 9.2, y - 4.3), (x + 9.2, y + 4.3), (x + 4.0, y + 2.6)],
              "#ffffff", ec=S.INK, lw=1.0, z=4)


def sound_circuit():
    """Звук: D3 через резистор на базу транзистора; динамик с конденсатором и двумя диодами."""
    fig, ax = sheet(10, 3.4)
    S.label(ax, 2, 32.6, "Звук: D3 → резистор → транзистор → конденсатор → динамик → 5 В", size=11,
            weight="bold", ha="left")
    uno_side(ax, 5.5, 21.0, [("D3", 20.0), ("GND", 12.5), ("5V", 8.5)])
    rail, tap_y = 29.0, 23.0        # Провод +5 В поверху; высота ветви от коллектора к конденсатору
    coll_x, diode_x = 57.5, 61.0    # Вертикаль коллектора и вертикаль диодов
    cap_x = 65.4                    # Левая обкладка конденсатора

    # База: D3 → R1 → база VT1
    S.wire(ax, [(27.6, 20.0), (30.4, 20.0)], WIRE_INK, lw=1.8, arrow=False)
    resistor(ax, 30.4, 20.0, "1 кОм")
    line(ax, [(39.4, 20.0), (46.0, 20.0), (46.0, 16.0), (53.6, 16.0)], WIRE_INK, lw=1.8, z=4)
    S.label(ax, 49.8, 17.3, "база", size=7.5, color=S.MUTED, z=6)
    S.label(ax, 52.0, 19.3, "VT1", size=8.5, weight="bold", ha="right", z=6)

    # Транзистор: эмиттер вниз на GND, коллектор вверх до ветви
    transistor_npn(ax, 55.5, 16.0)
    line(ax, [(coll_x, 13.1), (coll_x, 12.5)], WIRE_INK, lw=1.8, z=4)
    line(ax, [(coll_x, 18.9), (coll_x, tap_y)], WIRE_INK, lw=1.8, z=4)

    # Два диода между GND и +5 В: путь току катушки, когда транзистор закрыт
    line(ax, [(diode_x, rail), (diode_x, 12.5)], WIRE_INK, lw=1.4, z=3)
    line(ax, [(27.6, 12.5), (diode_x, 12.5)], WIRE_INK, lw=1.8, z=4)
    line(ax, [(coll_x, tap_y), (cap_x, tap_y)], WIRE_INK, lw=1.8, z=4)
    diode(ax, diode_x, tap_y + 1.2, rail - 0.8, "VD1")
    diode(ax, diode_x, 16.4, 19.6, "VD2")
    for x, y in ((coll_x, 12.5), (diode_x, 12.5), (coll_x, tap_y), (diode_x, tap_y)):
        circle(ax, x, y, 0.45, S.INK, z=7)

    # Конденсатор: плюсовой обкладкой к динамику — она со стороны 5 В; за ним динамик
    line(ax, [(cap_x, tap_y - 1.7), (cap_x, tap_y + 1.7)], S.INK, lw=1.8, z=5)
    line(ax, [(cap_x + 1.4, tap_y - 1.7), (cap_x + 1.4, tap_y + 1.7)], S.INK, lw=1.8, z=5)
    S.label(ax, cap_x + 2.3, tap_y + 2.0, "+", size=9, weight="bold", ha="left", z=6)
    line(ax, [(cap_x + 1.4, tap_y), (70.0, tap_y)], WIRE_INK, lw=1.8, z=4)
    speaker(ax, 70.0, tap_y)
    S.label(ax, 66.2, 19.0, "C1 220…470 мкФ", size=8, color=S.MUTED, ha="left", z=6)
    S.label(ax, 76.0, 16.6, "динамик\nиз игрушки", size=8, color=S.MUTED, z=6)

    # Провод +5 В: от линии диодов поверху, вниз и назад на вывод 5V; динамик включён в него
    line(ax, [(diode_x, rail), (93.0, rail), (93.0, 8.5), (27.6, 8.5)], WIRE_RED, lw=1.8, z=3)
    line(ax, [(79.2, tap_y), (86.5, tap_y), (86.5, rail)], WIRE_RED, lw=1.8, z=4)
    circle(ax, 86.5, rail, 0.45, WIRE_RED, z=7)
    S.label(ax, 31.0, 10.0, "+5 В", size=8.5, weight="bold", color=WIRE_RED, ha="left", z=6)
    S.label(ax, 31.0, 14.0, "GND", size=8.5, weight="bold", color=WIRE_INK, ha="left", z=6)

    S.label(ax, 2, 4.6, "VT1 — BC337, 2N2222, S8050, КТ815. VD1, VD2 — любые выпрямительные: 1N4007, КД105, "
            "1N5819.", size=8.5, color=S.MUTED, ha="left")
    S.label(ax, 2, 2.7, "Диоды дают току катушки путь, когда транзистор закрыт: без них этот ток гасит сам "
            "транзистор и греет его.", size=8.5, color=S.MUTED, ha="left")
    S.label(ax, 2, 0.8, "D3 — выход ШИМ. Пока звука нет, транзистор закрыт, и ток через динамик не идёт.",
            size=8.5, color=S.MUTED, ha="left")
    S.save(fig, os.path.join(OUT_DIR, "speaker.png"))


# ================================= Питание =================================

def battery(ax, x=3.0, cy=12.5):
    """Аккумулятор 18650: левый край в x."""
    S.rbox(ax, x, cy - 4.5, 18, 9, fc="#ffffff", ec=S.INK, lw=1.2, r=0.9, z=2)
    S.rbox(ax, x + 18, cy + 0.9, 1.3, 2.6, fc=S.INK, r=0.3, z=2)
    S.label(ax, x + 9, cy + 1.9, "Li-ion 18650", size=10, weight="bold", z=5)
    S.label(ax, x + 9, cy - 1.7, "3,0…4,2 В · 2000 мА·ч", size=8.5, color=S.MUTED, z=5)


def usb_source(ax, x=3.0, cy=12.5):
    """Источник USB: компьютер, зарядка или повербанк."""
    S.rbox(ax, x, cy - 4.5, 18, 9, fc="#ffffff", ec=S.INK, lw=1.2, r=0.9, z=2)
    S.label(ax, x + 9, cy + 2.1, "USB, 5 В", size=10, weight="bold", z=5)
    S.label(ax, x + 9, cy - 1.7, "компьютер, зарядка,\nповербанк", size=8, color=S.MUTED, z=5)


def boost(ax, x=29.0, cy=12.5, text="выход 5 В · КПД ≈ 85 %"):
    """Плата повышающего преобразователя: левый край в x."""
    S.rbox(ax, x, cy - 4.5, 24, 9, fc=CONVERTER, ec=S.AMBER, lw=1.2, r=0.9, z=2)
    S.label(ax, x + 12, cy + 1.9, "Повышающий DC/DC", size=10, weight="bold", color="#a86a00", z=5)
    S.label(ax, x + 12, cy - 1.7, text, size=8.5, color=S.MUTED, z=5)


def warning(ax, x, y, text):
    """Предупреждение: треугольник с восклицательным знаком и текст справа."""
    S.polygon(ax, [(x, y + 1.5), (x - 1.4, y - 1.0), (x + 1.4, y - 1.0)], S.AMBER, z=5)
    S.label(ax, x, y - 0.1, "!", size=8, weight="bold", color="#ffffff", z=6)
    S.label(ax, x + 2.4, y, text, size=8.5, color="#8a5a00", ha="left")


# Вывод платы, на который приходит питание, для каждого заголовка рисунка
UNO_PIN = {"Питание от USB": "USB", "Аккумулятор + повышающий до 5 В": "5V",
           "Аккумулятор + повышающий до 7,5…9 В": "Vin", "Аккумулятор напрямую": "5V"}


def power_frame(title, verdict, verdict_fill):
    """Общие части рисунка питания: холст, заголовок, verdict-плашка и плата UNO справа.

    Возвращает холст и координату x, где начинается вывод платы.
    """
    fig, ax = sheet(10, 2.35)
    S.label(ax, 3, 21.5, title, size=10.5, weight="bold", ha="left")
    chip(ax, 97, 21.5, verdict, verdict_fill)
    uno_block(ax, 71, 5.5, 26, 14, UNO_PIN[title], 12.5, "Arduino UNO")
    return fig, ax, 70.5


def power_usb():
    """Вариант 1: питание от USB."""
    fig, ax, x_in = power_frame("Питание от USB", "5 В стабильно · для наладки", "#e4e9ef")
    usb_source(ax)
    S.wire(ax, [(21, 12.5), (x_in, 12.5)], WIRE_INK, lw=2.0)
    S.label(ax, 45, 14.5, "USB-кабель", size=8.5, color=S.MUTED)
    S.label(ax, 45, 5.0, "до 0,5 А от порта — хватает и для хода мотора", size=8.5, color=S.MUTED)
    S.save(fig, os.path.join(OUT_DIR, "power-usb.png"))


def power_boost5():
    """Вариант 2: аккумулятор и повышающий преобразователь до 5 В — рекомендуемый."""
    fig, ax, x_in = power_frame("Аккумулятор + повышающий до 5 В", "рекомендуется · до 20 ч", "#d9f0e2")
    battery(ax)
    S.wire(ax, [(22.3, 12.5), (28.3, 12.5)], WIRE_INK, lw=2.0)
    S.label(ax, 25.3, 14.5, "3,0…4,2 В", size=7.5, color=S.MUTED)
    boost(ax)
    S.wire(ax, [(53, 12.5), (x_in, 12.5)], WIRE_RED, lw=2.0)
    S.label(ax, 61.5, 14.5, "5 В", size=8.5, color=WIRE_RED)
    S.label(ax, 45, 5.0, "Стабильные 5 В, пока банка не сядет до 3,0 В", size=8.5, color=S.MUTED)
    S.save(fig, os.path.join(OUT_DIR, "power-boost5.png"))


def power_boostvin():
    """Вариант 3: повышающий преобразователь до 7,5…9 В на вход Vin."""
    fig, ax, x_in = power_frame("Аккумулятор + повышающий до 7,5…9 В", "до 12 ч", "#fbe9c4")
    battery(ax)
    S.wire(ax, [(22.3, 12.5), (28.3, 12.5)], WIRE_INK, lw=2.0)
    S.label(ax, 25.3, 14.5, "3,0…4,2 В", size=7.5, color=S.MUTED)
    boost(ax, text="выход 7,5…9 В")
    S.wire(ax, [(53, 12.5), (x_in, 12.5)], WIRE_RED, lw=2.0)
    S.label(ax, 61.5, 14.5, "7,5…9 В", size=8.5, color=WIRE_RED)
    S.label(ax, 45, 5.0, "Излишек гасит стабилизатор платы — часть заряда впустую", size=8.5, color=S.MUTED)
    S.save(fig, os.path.join(OUT_DIR, "power-boostvin.png"))


def power_direct():
    """Вариант 4: аккумулятор напрямую на пин 5V."""
    fig, ax, x_in = power_frame("Аккумулятор напрямую", "до 41 ч, но без стабилизации", "#fbe9c4")
    battery(ax)
    S.wire(ax, [(22.3, 12.5), (x_in, 12.5)], WIRE_INK, lw=2.0)
    S.label(ax, 45, 14.5, "3,0…4,2 В — без стабилизации", size=8.5, color="#8a5a00")
    warning(ax, 26.5, 7.3, "напряжение на моторе падает вместе с банкой:")
    S.label(ax, 28.9, 4.7, "надёжно примерно до 3,5 В, дальше мотор может пропускать шаги", size=8.5,
            color="#8a5a00", ha="left")
    S.save(fig, os.path.join(OUT_DIR, "power-direct.png"))


def main():
    S.setup()
    os.makedirs(OUT_DIR, exist_ok=True)
    hero()
    wiring()
    button()
    sound_circuit()
    power_usb()
    power_boost5()
    power_boostvin()
    power_direct()
    for name in FILES:
        path = os.path.join(OUT_DIR, name)
        print("  %-18s %6d КБ" % (name, os.path.getsize(path) // 1024))


if __name__ == "__main__":
    main()
