# -*- coding: utf-8 -*-
"""Время работы шлакбаума от аккумулятора: расчёт по модели для всех вариантов питания.

Запуск из корня проекта: python tools/runtime_calc.py
Числа — оценка по даташитам, не измерение: чтобы подставить свои токи, правьте model.py.
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import model as M

# Способы питания: (ключ модели, название)
SCHEMES = [("boost5", "Повышающий до 5 В, пин 5V"), ("boostvin", "Повышающий до 7,5 В, Vin"),
           ("direct", "Банка напрямую, пин 5V")]
# Режимы пауз: (держать вверху, держать внизу, название)
COILS = [(True, True, "обмотки всегда под током"), (False, True, "сняты только вверху"),
         (True, False, "сняты только внизу"), (False, False, "сняты в обеих паузах")]


def ru(x, nd=1):
    """Число в русской записи: с десятичной запятой."""
    return ("%.*f" % (nd, x)).replace(".", ",")


def main():
    print("Аккумулятор Li-ion %s мА·ч, отсечка: с преобразователем — %s В, напрямую — %s В."
          % (ru(M.CAP_MAH, 0), ru(M.V_CUT_LION), ru(M.V_CUT_DIRECT)))
    print("Токи при 5 В (оценка): плата %s мА, обмотки держат %s мА, ход %s мА."
          % (ru(M.I_BOARD * 1000.0, 0), ru(M.i_hold(5.0) * 1000.0, 0), ru(M.i_move(5.0) * 1000.0, 0)))
    print()
    print("Средний ток связки за цикл, мА:")
    for up, down, title in COILS:
        print("  %-26s %s" % (title, ru(M.i_board_avg(5.0, up, down) * 1000.0, 1)))
    print()
    print("%-28s %-26s %14s %11s %16s" % ("Питание", "Обмотки на паузах", "Часов", "Разброс", "Ток банки"))
    for mode, scheme in SCHEMES:
        for up, down, title in COILS:
            hours, used, i_first, i_last = M.discharge(mode, up, down, M.cutoff_of(mode))
            low, high = M.sensitivity(mode, up, down)
            print("%-28s %-26s %14s %5s…%-5s %4s→%s мА (%s %%)"
                  % (scheme, title, ru(hours), ru(low), ru(high), ru(i_first * 1000.0, 0),
                     ru(i_last * 1000.0, 0), ru(used, 0)))
    print()
    print("Разброс — КПД преобразователя 0,80…0,92 и ток платы 25…45 мА.")
    print("Ток банки: в начале разряда → в конце; в скобках — сколько ёмкости израсходовано до отсечки.")


if __name__ == "__main__":
    main()
