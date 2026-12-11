# -*- coding: utf-8 -*-
"""Модель шлакбаума для расчётов и графиков: профиль хода и цикл — те же формулы,
что в прошивке Shlakbaum.ino; токи и разряд аккумулятора — оценка по даташитам.

Числа настроек повторяют константы скетча. Если меняете скетч — правьте и здесь.
"""

# --- Настройки прошивки (Shlakbaum.ino) ---
MOVE_TIME_S = 4.0             # Время подъёма или опускания стрелы, с
RAMP_FRACTION = 0.375         # Доля времени хода на разгон; торможение — столько же
HOLD_UP_S = 10.0              # Пауза с поднятой стрелой, с
HOLD_DOWN_S = 20.0            # Пауза с опущенной стрелой, с
STARTUP_S = 2.0               # Пауза после включения питания, с
HALF_STEPS_PER_MOVE = 1020    # Полушагов на ход стрелы
ANGLE_PER_MOVE_DEG = 90.0     # Ход стрелы, градусы
HOLD_UP_WITH_COILS = False    # Держать стрелу обмотками на верхней паузе
HOLD_DOWN_WITH_COILS = False  # Держать стрелу обмотками на нижней паузе

RAMP_TIME_S = MOVE_TIME_S * RAMP_FRACTION                       # Время разгона, с
PEAK_RATE = HALF_STEPS_PER_MOVE / (MOVE_TIME_S - RAMP_TIME_S)   # Пиковая скорость, полушагов/с
RAMP_STEPS = 0.5 * PEAK_RATE * RAMP_TIME_S                      # Полушагов за разгон
CYCLE_S = 2.0 * MOVE_TIME_S + HOLD_UP_S + HOLD_DOWN_S            # Период цикла, с
PEAK_SPEED_DEG_S = PEAK_RATE * ANGLE_PER_MOVE_DEG / HALF_STEPS_PER_MOVE

# --- Токи при 5 В, А (оценка по даташитам) ---
I_BOARD = 0.035       # Плата UNO без мотора: контроллер 16 МГц, USB-микросхема, светодиод
I_REG = 0.005         # Собственный ток линейного стабилизатора платы (питание через Vin)
R_COIL = 50.0         # Обмотка мотора 28BYJ-48 (5 В), Ом
V_CE = 0.95           # Падение на открытом ключе ULN2003, В
I_INPUT = 0.0013      # Вход ULN2003 на активный канал, А
I_LED = 0.003         # Светодиод модуля на горящий канал при 5 В, А

# --- Аккумулятор и преобразователь ---
CAP_MAH = 2000.0      # Номинальная ёмкость банки, мА·ч (от 4,2 до 2,5 В)
R_INT = 0.12          # Внутреннее сопротивление банки с платой защиты, Ом
ETA_HEAVY = 0.87      # КПД повышающего преобразователя под нагрузкой около 1 Вт
ETA_LIGHT = 0.82      # То же около 0,3 Вт
V_BOOST_VIN = 7.5     # Выход повышающего преобразователя для питания через Vin, В
V_CUT_LION = 3.0      # Отсечка по банке при питании через преобразователь, В
V_CUT_DIRECT = 3.5    # Практический предел питания банки напрямую, В

# Типовая кривая разомкнутого напряжения Li-ion 18650: заряд, % -> В
OCV = [(100, 4.20), (90, 4.08), (80, 4.00), (70, 3.94), (60, 3.89), (50, 3.85), (40, 3.81),
       (30, 3.77), (20, 3.72), (15, 3.68), (10, 3.62), (5, 3.50), (3, 3.40), (2, 3.30),
       (1, 3.10), (0, 2.50)]


def steps_at(t):
    """Путь стрелки в полушагах через t секунд после начала хода (0..HALF_STEPS_PER_MOVE).

    S-образный профиль: на разгоне ускорение растёт, потом падает до нуля, в середине хода
    скорость постоянна, торможение зеркально. Формулы — как в StepsAt() прошивки.
    """
    t = min(max(t, 0.0), MOVE_TIME_S)
    second_half = t > 0.5 * MOVE_TIME_S
    if second_half:
        t = MOVE_TIME_S - t
    if t < 0.5 * RAMP_TIME_S:
        y = t / RAMP_TIME_S
        steps = (4.0 / 3.0) * RAMP_STEPS * y ** 3
    elif t < RAMP_TIME_S:
        y = t / RAMP_TIME_S
        z = 1.0 - y
        steps = 2.0 * RAMP_STEPS * (y - 0.5 + (2.0 / 3.0) * z ** 3)
    else:
        steps = RAMP_STEPS + PEAK_RATE * (t - RAMP_TIME_S)
    return HALF_STEPS_PER_MOVE - steps if second_half else steps


def first_step_time():
    """Момент первого шага хода, с: профиль к этому времени прошёл полшага."""
    return RAMP_TIME_S * (0.5 / ((4.0 / 3.0) * RAMP_STEPS)) ** (1.0 / 3.0)


def _phase(t):
    """Фаза цикла: ('startup'|'raise'|'up'|'lower'|'down', время от начала фазы)."""
    if t < STARTUP_S:
        return "startup", t
    tau = (t - STARTUP_S) % CYCLE_S
    if tau < MOVE_TIME_S:
        return "raise", tau
    tau -= MOVE_TIME_S
    if tau < HOLD_UP_S:
        return "up", tau
    tau -= HOLD_UP_S
    if tau < MOVE_TIME_S:
        return "lower", tau
    return "down", tau - MOVE_TIME_S


def angle_at(t):
    """Угол стрелы в градусах от опущенного положения через t секунд после включения."""
    phase, tau = _phase(t)
    part = steps_at(tau) / HALF_STEPS_PER_MOVE
    if phase == "raise":
        return ANGLE_PER_MOVE_DEG * part
    if phase == "up":
        return ANGLE_PER_MOVE_DEG
    if phase == "lower":
        return ANGLE_PER_MOVE_DEG * (1.0 - part)
    return 0.0


def coils_on_at(t, hold_up=HOLD_UP_WITH_COILS, hold_down=HOLD_DOWN_WITH_COILS):
    """Под током ли обмотки через t секунд после включения.

    Перед первым подъёмом обмотки включены: плата подаёт на них фазу сразу при старте.
    """
    phase = _phase(t)[0]
    if phase == "up":
        return hold_up
    if phase == "down":
        return hold_down
    return phase in ("startup", "raise", "lower")


def i_hold(v):
    """Ток модуля, А: две обмотки под током (стрела на паузе)."""
    return 2.0 * (v - V_CE) / R_COIL + 2.0 * I_INPUT + 2.0 * I_LED * v / 5.0


def i_move(v):
    """Ток модуля, А: полушаговый ход — в среднем полторы обмотки."""
    return 1.5 * (v - V_CE) / R_COIL + 1.5 * I_INPUT + 1.5 * I_LED * v / 5.0


def i_motor_avg(v, hold_up, hold_down):
    """Средний за цикл ток модуля, А."""
    charge = 2.0 * MOVE_TIME_S * i_move(v)
    charge += (HOLD_UP_S if hold_up else 0.0) * i_hold(v)
    charge += (HOLD_DOWN_S if hold_down else 0.0) * i_hold(v)
    return charge / CYCLE_S


def i_board_avg(v, hold_up, hold_down, with_reg=False):
    """Средний за цикл ток платы с мотором, А."""
    return (I_REG if with_reg else 0.0) + I_BOARD * v / 5.0 + i_motor_avg(v, hold_up, hold_down)


def current_5v_at(t, hold_up=HOLD_UP_WITH_COILS, hold_down=HOLD_DOWN_WITH_COILS):
    """Ток всей связки при 5 В через t секунд после включения, А."""
    phase = _phase(t)[0]
    motor = i_move(5.0) if phase in ("raise", "lower") else (i_hold(5.0) if coils_on_at(t, hold_up, hold_down) else 0.0)
    return I_BOARD + motor


def ocv(soc):
    """Разомкнутое напряжение банки при заряде soc, %."""
    for (s0, v0), (s1, v1) in zip(OCV, OCV[1:]):
        if s1 <= soc <= s0:
            return v1 + (v0 - v1) * (soc - s1) / (s0 - s1)
    return OCV[-1][1]


def _terminal(vo, current_at):
    vt = vo
    for _ in range(4):
        vt = vo - current_at(vt) * R_INT
    return vt, current_at(vt)


def discharge(mode, hold_up, hold_down, vcut, eta=None, i_board=I_BOARD):
    """Разряд банки шагами по 0,05 % ёмкости.

    mode: 'boost5' — 5 В на пин 5V; 'boostvin' — через Vin с выхода повышающего
    преобразователя; 'direct' — банка напрямую на пин 5V.
    Возвращает (часов, израсходовано %, ток в начале А, ток в конце А).
    """
    soc, hours = 100.0, 0.0
    i_first = i_last = None
    while True:
        vo = ocv(soc)
        if mode == "direct":
            _, current = _terminal(vo, lambda vt: i_board * vt / 5.0 + i_motor_avg(vt, hold_up, hold_down))
        else:
            i5 = i_board + i_motor_avg(5.0, hold_up, hold_down)
            eff = eta or (ETA_HEAVY if 5.0 * i5 >= 0.7 else ETA_LIGHT)
            p_bat = V_BOOST_VIN * (i5 + I_REG) / eff if mode == "boostvin" else 5.0 * i5 / eff
            _, current = _terminal(vo, lambda vt: p_bat / vt)
        vt = vo - current * R_INT
        if vt < vcut:
            break
        if i_first is None:
            i_first = current
        i_last = current
        hours += CAP_MAH * 0.0005 / (current * 1000.0)
        soc -= 0.05
        if soc <= 0.0:
            break
    return hours, 100.0 - soc, i_first, i_last


def cutoff_of(mode):
    return V_CUT_DIRECT if mode == "direct" else V_CUT_LION


def sensitivity(mode, hold_up, hold_down):
    """Разброс времени работы: КПД 0,80..0,92, ток платы 25..45 мА. Возвращает (мин, макс), ч."""
    vcut = cutoff_of(mode)
    if mode == "direct":
        return (discharge(mode, hold_up, hold_down, vcut, i_board=0.045)[0],
                discharge(mode, hold_up, hold_down, vcut, i_board=0.025)[0])
    low = min(discharge(mode, hold_up, hold_down, vcut, eta=e, i_board=b)[0]
              for e in (0.80, 0.82, 0.87) for b in (0.045,))
    high = max(discharge(mode, hold_up, hold_down, vcut, eta=e, i_board=b)[0]
               for e in (0.87, 0.92) for b in (0.025,))
    return low, high


# Варианты питания: (название, способ питания, держать обмотки вверху, держать внизу)
ON, OFF = True, False
VARIANTS = [
    ("Повышающий до 5 В на пин 5V, обмотки всегда под током", "boost5", ON, ON),
    ("Повышающий до 5 В на пин 5V, обмотки сняты только вверху", "boost5", OFF, ON),
    ("Повышающий до 5 В на пин 5V, обмотки сняты только внизу", "boost5", ON, OFF),
    ("Повышающий до 5 В на пин 5V, обмотки сняты в обеих паузах", "boost5", OFF, OFF),
    ("Повышающий до 7,5 В на Vin, обмотки всегда под током", "boostvin", ON, ON),
    ("Повышающий до 7,5 В на Vin, обмотки сняты в обеих паузах", "boostvin", OFF, OFF),
    ("Банка напрямую на пин 5V, обмотки всегда под током", "direct", ON, ON),
    ("Банка напрямую на пин 5V, обмотки сняты в обеих паузах", "direct", OFF, OFF),
]
