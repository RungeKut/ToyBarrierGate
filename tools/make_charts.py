# -*- coding: utf-8 -*-
"""Графики для документации: профиль хода, цикл работы, время работы от аккумулятора и звук.

Запуск из корня проекта: python tools/make_charts.py
Результат — PNG в docs/images/. Нужны matplotlib и numpy.

Графики звука строятся по tools/voice/build/preview.wav — это отсчёты ШИМ вывода D3, которые
выдала симуляция tests/host/run.sh. Пока превью нет, графики звука пропускаются.
"""

import os
import sys
import wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import numpy as np
import matplotlib.pyplot as plt
from matplotlib.lines import Line2D
from matplotlib.patches import Patch

import model as M
import plotstyle as S

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
OUT_DIR = os.path.join(TOOLS_DIR, "..", "docs", "images")
VOICE_BUILD = os.path.join(TOOLS_DIR, "voice", "build")
PREVIEW = os.path.join(VOICE_BUILD, "preview.wav")     # Выход D3 из симуляции: WAV 8 кГц, 8 бит
FILES = ["profile.png", "cycle.png", "runtime.png"]   # Файлы, которые всегда создаёт этот скрипт
SOUND_FILES = ["sound-voice.png", "sound-siren.png", "sound-ding.png"]   # Нужен preview.wav
VOICE_RATE = 6000                                      # Частота отсчётов фраз, как в encode_voice.py

SCHEME = {"boost5": "Повышающий до 5 В\nна пин 5V", "boostvin": "Повышающий до 7,5 В\nна Vin",
          "direct": "Банка напрямую\nна пин 5V"}
ON, OFF = True, False
COILS_LABEL = {(ON, ON): "обмотки всегда под током", (OFF, ON): "обмотки сняты только вверху",
               (ON, OFF): "обмотки сняты только внизу", (OFF, OFF): "обмотки сняты в обеих паузах"}
COILS_COLOR = {(ON, ON): "#e26969", (OFF, ON): S.AMBER, (ON, OFF): S.AMBER, (OFF, OFF): S.GREEN}


def shaded_zones(ax):
    """Зоны хода: разгон, равномерный ход, торможение."""
    t_ramp = M.RAMP_TIME_S
    ax.axvspan(0, t_ramp, color=S.AMBER, alpha=0.10, lw=0)
    ax.axvspan(t_ramp, M.MOVE_TIME_S - t_ramp, color=S.TEAL, alpha=0.08, lw=0)
    ax.axvspan(M.MOVE_TIME_S - t_ramp, M.MOVE_TIME_S, color=S.AMBER, alpha=0.10, lw=0)


def profile():
    """Один ход стрелы: угол и скорость по времени."""
    t = np.linspace(0, M.MOVE_TIME_S, 4001)
    angle = np.array([M.steps_at(x) for x in t]) * M.ANGLE_PER_MOVE_DEG / M.HALF_STEPS_PER_MOVE
    speed = np.gradient(angle, t)
    linear = M.ANGLE_PER_MOVE_DEG * t / M.MOVE_TIME_S
    linear_speed = M.ANGLE_PER_MOVE_DEG / M.MOVE_TIME_S

    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(10, 7.2), dpi=100, sharex=True)
    fig.subplots_adjust(left=0.09, right=0.91, top=0.93, bottom=0.09, hspace=0.13)
    shaded_zones(ax1)
    shaded_zones(ax2)

    ax1.plot(t, linear, color=S.GREY, lw=1.6, ls="--", label="без разгона и торможения")
    ax1.plot(t, angle, color=S.RED, lw=2.8, label="профиль прошивки")
    ax1.set_ylabel("Угол стрелы, °")
    ax1.set_ylim(0, 112)
    ax1.set_yticks([0, 15, 30, 45, 60, 75, 90])
    ax1.legend(loc="lower right")
    t_ramp = M.RAMP_TIME_S
    ax1.text(0.5 * t_ramp, 97, "разгон\n%s с" % S.ru(t_ramp, 1), ha="center", va="bottom",
             fontsize=10, color=S.AMBER, fontweight="bold")
    ax1.text(0.5 * M.MOVE_TIME_S, 97, "равномерный ход\n%s с" % S.ru(M.MOVE_TIME_S - 2 * t_ramp, 1, True),
             ha="center", va="bottom", fontsize=10, color=S.TEAL, fontweight="bold")
    ax1.text(M.MOVE_TIME_S - 0.5 * t_ramp, 97, "торможение\n%s с" % S.ru(t_ramp, 1),
             ha="center", va="bottom", fontsize=10, color=S.AMBER, fontweight="bold")

    t_first = M.first_step_time()
    ax1.plot([t_first], [M.ANGLE_PER_MOVE_DEG / M.HALF_STEPS_PER_MOVE], "o", color=S.INK, ms=5, zorder=5)
    ax1.annotate("первый шаг — через %s с" % S.ru(t_first, 2), xy=(t_first, 0), xytext=(0.3, -2.6),
                 fontsize=10, color=S.MUTED, ha="left", va="top", annotation_clip=False,
                 arrowprops=dict(arrowstyle="-", color=S.MUTED, lw=0.8, shrinkB=0))

    ax2.plot(t, [linear_speed] * len(t), color=S.GREY, lw=1.6, ls="--")
    ax2.text(3.97, linear_speed + 1.0, "%s °/с без разгона" % S.ru(linear_speed, 1), ha="right", fontsize=10,
             color=S.MUTED)
    ax2.plot(t, speed, color=S.RED, lw=2.8)
    ax2.set_ylabel("Скорость, °/с")
    ax2.set_xlabel("Время от начала хода, с")
    ax2.set_xlim(0, M.MOVE_TIME_S)
    ax2.set_ylim(0, 43)
    ax2.set_xticks(range(int(M.MOVE_TIME_S) + 1))
    peak = M.PEAK_SPEED_DEG_S
    ax2.annotate("пик %s °/с" % S.ru(peak, 0), xy=(0.5 * M.MOVE_TIME_S, peak), xytext=(2.0, 39.5), ha="center",
                 fontsize=10, color=S.RED, fontweight="bold",
                 arrowprops=dict(arrowstyle="-", color=S.RED, lw=0.8))

    right = ax2.twinx()
    half_steps = M.HALF_STEPS_PER_MOVE / M.ANGLE_PER_MOVE_DEG
    right.set_ylim(0, 43 * half_steps)
    right.set_yticks([0, 200, int(round(M.PEAK_RATE))])
    right.set_ylabel("Полушагов в секунду")
    right.grid(False)
    right.spines["right"].set_visible(True)
    right.spines["right"].set_color(S.MUTED)
    right.tick_params(colors=S.MUTED)

    S.save(fig, os.path.join(OUT_DIR, "profile.png"))


def cycle():
    """Два цикла работы: угол стрелы и ток связки при 5 В для двух режимов пауз."""
    end = M.STARTUP_S + 2.0 * M.CYCLE_S
    t = np.linspace(0, end, 9000)
    angle = np.array([M.angle_at(x) for x in t])
    i_hold = np.array([M.current_5v_at(x, True, True) for x in t]) * 1000.0
    i_release = np.array([M.current_5v_at(x, False, False) for x in t]) * 1000.0
    whole = t >= M.STARTUP_S   # Среднее берётся по целым циклам, без стартовой паузы

    def avg(values):
        return values[whole].mean()

    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(10, 7.2), dpi=100, sharex=True)
    fig.subplots_adjust(left=0.09, right=0.97, top=0.93, bottom=0.09, hspace=0.13)

    start = M.STARTUP_S
    bands = [(start, start + M.MOVE_TIME_S, "подъём\n4 с", S.RED),
             (start + M.MOVE_TIME_S, start + M.MOVE_TIME_S + M.HOLD_UP_S, "пауза\n10 с", S.GREY),
             (start + M.MOVE_TIME_S + M.HOLD_UP_S, start + 2 * M.MOVE_TIME_S + M.HOLD_UP_S, "опускание\n4 с", S.RED),
             (start + 2 * M.MOVE_TIME_S + M.HOLD_UP_S, start + M.CYCLE_S, "пауза\n20 с", S.GREY)]
    for ax in (ax1, ax2):
        for x0, x1, _, color in bands:
            ax.axvspan(x0, x1, color=color, alpha=0.09, lw=0)
    for x0, x1, text, color in bands:
        ax1.text(0.5 * (x0 + x1), 99, text, ha="center", va="bottom", fontsize=10, color=color,
                 fontweight="bold")
    # Стартовая пауза узкая (2 с): подпись вынесена выше ряда подписей, с линией-указателем
    ax1.text(0.4, 124, "старт %d с" % int(start), ha="left", va="center", fontsize=10, color=S.MUTED)
    ax1.plot([0.5 * start, 0.5 * start], [97, 117], color=S.MUTED, lw=0.8)

    ax1.plot(t, angle, color=S.RED, lw=2.8)
    ax1.set_ylabel("Угол стрелы, °")
    ax1.set_ylim(0, 132)
    ax1.set_yticks([0, 15, 30, 45, 60, 75, 90])

    ax2.fill_between(t, 0, i_hold, color=S.GREY, alpha=0.22, lw=0)
    ax2.plot(t, i_hold, color=S.MUTED, lw=1.8)
    ax2.fill_between(t, 0, i_release, color=S.RED, alpha=0.20, lw=0)
    ax2.plot(t, i_release, color=S.RED, lw=2.4)
    mid = start + 2.0 * M.MOVE_TIME_S + M.HOLD_UP_S + 0.5 * M.HOLD_DOWN_S   # Середина нижней паузы
    ax2.text(mid, 230, "обмотки держат на паузах:\n%s мА в среднем" % S.ru(avg(i_hold), 0), ha="center",
             va="bottom", fontsize=10, color=S.INK)
    ax2.text(mid, 50, "обмотки сняты на паузах:\n%s мА в среднем" % S.ru(avg(i_release), 0), ha="center",
             va="bottom", fontsize=10, color=S.RED, fontweight="bold")
    ax2.set_ylabel("Ток при 5 В, мА")
    ax2.set_xlabel("Время после включения питания, с")
    ax2.set_xlim(0, end)
    ax2.set_ylim(0, 300)
    ax2.set_yticks([0, 50, 100, 150, 200, 250])
    ax2.set_xticks(np.arange(0, end + 1, 10))

    S.save(fig, os.path.join(OUT_DIR, "cycle.png"))


def runtime():
    """Время работы от аккумулятора для всех вариантов питания и режимов пауз."""
    rows = []
    for _, mode, up, down in M.VARIANTS:
        hours = M.discharge(mode, up, down, M.cutoff_of(mode))[0]
        low, high = M.sensitivity(mode, up, down)
        rows.append((mode, up, down, hours, low, high))
    rows.sort(key=lambda r: r[3])

    fig, ax = plt.subplots(figsize=(10, 6.4), dpi=100)
    fig.subplots_adjust(left=0.27, right=0.93, top=0.90, bottom=0.13)
    y = np.arange(len(rows))
    colors = [COILS_COLOR[(r[1], r[2])] for r in rows]
    hours = np.array([r[3] for r in rows])
    low = np.array([r[4] for r in rows])
    high = np.array([r[5] for r in rows])
    ax.barh(y, hours, color=colors, height=0.62, zorder=3)
    ax.errorbar(hours, y, xerr=[hours - low, high - hours], fmt="none", ecolor=S.INK, elinewidth=1.2,
                capsize=4, zorder=4)
    for yi, h, hi in zip(y, hours, high):
        ax.text(hi + 0.6, yi, "%s ч" % S.ru(h, 1), va="center", ha="left", fontsize=11, fontweight="bold",
                color=S.INK, zorder=5)
    ax.set_yticks(y)
    ax.set_yticklabels(["%s\n%s" % (SCHEME[r[0]], COILS_LABEL[(r[1], r[2])]) for r in rows], fontsize=9.5)
    ax.set_xlabel("Часов работы")
    ax.set_xlim(0, max(high) * 1.16)
    ax.grid(axis="y", visible=False)
    ax.set_title("Время работы от Li-ion 2000 мА·ч: столбец — расчёт, усы — разброс", pad=14)
    ax.text(0, -0.15, "Банка напрямую — до 3,5 В; с повышающим преобразователем — до 3,0 В.",
            transform=ax.transAxes, fontsize=10, color=S.MUTED)
    ax.legend(handles=[Patch(color=COILS_COLOR[k], label=v) for k, v in
                       [((ON, ON), COILS_LABEL[(ON, ON)]), ((OFF, ON), "обмотки сняты только в одной паузе"),
                        ((OFF, OFF), COILS_LABEL[(OFF, OFF)])]],
              loc="lower right", fontsize=10)
    S.save(fig, os.path.join(OUT_DIR, "runtime.png"))


def read_preview():
    """Выход D3 из превью: (частота, отсчёты, время). Нет превью — None."""
    if not os.path.exists(PREVIEW):
        return None
    src = wave.open(PREVIEW, "rb")
    try:
        rate = src.getframerate()
        raw = src.readframes(src.getnframes())
    finally:
        src.close()
    values = (np.frombuffer(raw, dtype=np.uint8).astype(float) - 128.0) / 127.0
    return rate, values, np.arange(len(values)) / float(rate)


def sound_figure(name, title, start, end, draw=None):
    """Две панели по отрезку превью: сигнал во времени и спектрограмма; draw рисует верхнюю панель."""
    draw = draw_wave if (draw is None) else draw
    rate, values, t = read_preview()
    part = (t >= start) & (t <= end)
    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(10, 5.8), dpi=100, sharex=True)
    fig.subplots_adjust(left=0.10, right=0.90, top=0.87, bottom=0.10, hspace=0.14)
    fig.suptitle(title, x=0.10, ha="left", fontsize=13, fontweight="bold", color=S.INK)
    draw(ax1, t[part], values[part], rate, start)
    ax1.set_ylabel("Выход D3,\nдоля шкалы", fontsize=10)
    ax1.set_ylim(-1.15, 1.15)
    ax1.set_yticks([-1, -0.5, 0, 0.5, 1])
    with np.errstate(divide="ignore"):   # В тишине спектр нулевой: логарифм бесконечен, он отбрасывается
        ax2.specgram(values[part], NFFT=256, Fs=rate, noverlap=224, cmap="YlGnBu", vmin=-75, vmax=-15,
                     xextent=(start, end))
    ax2.set_xlim(start, start + float(np.sum(part)) / rate)   # Без пустых полей по краям спектрограммы
    ax2.set_ylim(0, 3400)
    ax2.set_yticks([0, 520, 1100, 2000, 3000])
    ax2.set_ylabel("Частота, Гц", fontsize=10)
    ax2.set_xlabel("Время от включения питания, с", fontsize=10)
    ax2.grid(False)
    S.save(fig, os.path.join(OUT_DIR, name))


def draw_wave(ax, t, values, rate, start):
    """Сигнал на верхней панели."""
    ax.plot(t, values, color=S.RED, lw=0.7)
    ax.axhline(0, color=S.GREY, lw=0.8)


def sound_voice():
    """«Привет!» при включении: выход прошивки поверх образца и спектрограмма."""
    ref_path = os.path.join(VOICE_BUILD, "hello.pcm")
    reference = None
    if os.path.exists(ref_path):
        reference = np.fromfile(ref_path, dtype="<i2").astype(float) / 32767.0

    def wave_with_reference(ax, t, values, rate, start):
        if reference is not None:
            ax.plot(np.arange(len(reference)) / float(VOICE_RATE), reference, color=S.GREY, lw=2.6,
                    solid_capstyle="round")
        draw_wave(ax, t, values, rate, start)
        ax.legend(handles=[Line2D([], [], color=S.GREY, lw=2.6, label="образец — синтез голоса"),
                           Line2D([], [], color=S.RED, lw=1.2, label="выход D3 — как посчитала прошивка")],
                  loc="upper right", fontsize=10)

    duration = (len(reference) / float(VOICE_RATE)) if (reference is not None) else 1.0
    fig_end = duration + 0.15
    sound_figure("sound-voice.png", "«Привет!» при включении питания", 0.0, fig_end, draw=wave_with_reference)


def sound_siren():
    """Сирена: «клац» в начале хода и подъёмы тона до конца хода."""
    sound_figure("sound-siren.png", "Сирена хода: «клац» и подъёмы тона 520…1100 Гц", 20.40, 24.60)


def sound_ding():
    """«Динь»: два тона, когда стрела поднята."""
    sound_figure("sound-ding.png", "«Динь»: стрела поднята — 1319 и 1047 Гц", 5.95, 6.50, draw=draw_wave)


def main():
    S.setup()
    os.makedirs(OUT_DIR, exist_ok=True)
    profile()
    cycle()
    runtime()
    if os.path.exists(PREVIEW):
        sound_voice()
        sound_siren()
        sound_ding()
    else:
        print("нет %s — графики звука пропущены. Их создаст tests/host/run.sh" % os.path.normpath(PREVIEW))
    for name in FILES + SOUND_FILES:
        path = os.path.join(OUT_DIR, name)
        if os.path.exists(path):
            print("  %-16s %6d КБ" % (name, os.path.getsize(path) // 1024))


if __name__ == "__main__":
    main()
