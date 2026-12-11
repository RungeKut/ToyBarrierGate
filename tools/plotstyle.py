# -*- coding: utf-8 -*-
"""Общий вид рисунков проекта: палитра, шрифт, холст и базовые фигуры."""

import os

import matplotlib

matplotlib.use("Agg")

import matplotlib.pyplot as plt
from matplotlib.patches import FancyBboxPatch, Polygon

INK = "#1f2933"      # Основной текст и линии
MUTED = "#6b7785"    # Второстепенный текст
GRID = "#e3e8ee"     # Сетка
PAPER = "#ffffff"    # Фон
RED = "#d64545"      # Акцент: стрела шлакбаума
AMBER = "#e8960c"    # Второй акцент: разгон, промежуточный вариант
TEAL = "#00878f"     # Плата Arduino
BLUE = "#3568c0"     # Модуль ULN2003
GREEN = "#2f9e5f"    # Рекомендованное решение
GREY = "#9aa5b1"     # Нейтральные элементы
SKY = "#eef4fa"      # Небо на обложке

FONT_STACK = ["Segoe UI", "Arial", "DejaVu Sans"]


def setup():
    """Применить общий стиль ко всем рисункам."""
    plt.rcParams.update({
        "font.family": "sans-serif",
        "font.sans-serif": FONT_STACK,
        "axes.edgecolor": MUTED,
        "axes.labelcolor": INK,
        "axes.titlecolor": INK,
        "text.color": INK,
        "xtick.color": MUTED,
        "ytick.color": MUTED,
        "axes.facecolor": PAPER,
        "figure.facecolor": PAPER,
        "savefig.facecolor": PAPER,
        "axes.grid": True,
        "grid.color": GRID,
        "grid.linewidth": 0.8,
        "axes.spines.top": False,
        "axes.spines.right": False,
        "font.size": 11,
        "axes.titlesize": 13,
        "axes.titleweight": "bold",
        "axes.titlelocation": "left",
        "legend.frameon": False,
    })


def canvas(w_in, h_in, rows=1):
    """Холст без координатных осей; возвращает фигуру и список осей."""
    fig, axes = plt.subplots(rows, 1, figsize=(w_in, h_in), dpi=100)
    axes = list(axes) if rows > 1 else [axes]
    for ax in axes:
        ax.set_axis_off()
    fig.subplots_adjust(left=0, right=1, top=1, bottom=0)
    return fig, axes


def save(fig, path, dpi=150):
    """Сохранить рисунок и закрыть фигуру."""
    fig.savefig(path, dpi=dpi, bbox_inches="tight", pad_inches=0.12, facecolor=PAPER)
    plt.close(fig)
    print("сохранено:", os.path.normpath(path))


def rbox(ax, x, y, w, h, fc, ec="none", lw=1.2, r=0.5, z=2, alpha=1.0, ls="-"):
    """Прямоугольник со скруглёнными углами."""
    patch = FancyBboxPatch((x, y), w, h, boxstyle="round,pad=0,rounding_size=%s" % r,
                           fc=fc, ec=ec, lw=lw, zorder=z, alpha=alpha, linestyle=ls)
    ax.add_patch(patch)
    return patch


def polygon(ax, pts, fc, ec="none", lw=1.0, z=2, alpha=1.0, ls="-"):
    """Многоугольник по списку вершин."""
    patch = Polygon(pts, closed=True, fc=fc, ec=ec, lw=lw, zorder=z, alpha=alpha, linestyle=ls)
    ax.add_patch(patch)
    return patch


def place(pts, cx, cy, deg):
    """Разместить фигуру, заданную в локальных координатах: начало в (cx, cy), поворот на deg."""
    import math

    a = math.radians(deg)
    ca, sa = math.cos(a), math.sin(a)
    return [(cx + x * ca - y * sa, cy + x * sa + y * ca) for x, y in pts]


def wire(ax, pts, color, lw=2.2, z=3, arrow=True, alpha=1.0, ls="-"):
    """Ломаная линия-провод; при arrow=True — со стрелкой на конце."""
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    ax.plot(xs, ys, color=color, lw=lw, solid_capstyle="round", solid_joinstyle="round",
            zorder=z, alpha=alpha, linestyle=ls)
    if arrow and len(pts) >= 2:
        dx, dy = pts[-1][0] - pts[-2][0], pts[-1][1] - pts[-2][1]
        norm = max((dx * dx + dy * dy) ** 0.5, 1e-9)
        tip = (pts[-1][0] - dx / norm * 0.01, pts[-1][1] - dy / norm * 0.01)
        ax.annotate("", xy=tip, xytext=(tip[0] - dx / norm * 0.28, tip[1] - dy / norm * 0.28),
                    arrowprops=dict(arrowstyle="-|>", color=color, lw=lw, shrinkA=0, shrinkB=0,
                                    mutation_scale=16), zorder=z, alpha=alpha)


def label(ax, x, y, s, size=11, color=INK, weight="normal", ha="center", va="center", z=6, alpha=1.0):
    """Надпись на рисунке."""
    ax.text(x, y, s, fontsize=size, color=color, fontweight=weight, ha=ha, va=va, zorder=z, alpha=alpha)


def ru(x, nd=1, trim=False):
    """Число в русской записи: с десятичной запятой; при trim=True без хвостовых нулей."""
    text = "%.*f" % (nd, x)
    if trim:
        text = text.rstrip("0").rstrip(".")
    return text.replace(".", ",")
