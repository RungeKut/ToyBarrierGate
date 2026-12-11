/**
 * \brief  Игрушечный шлакбаум на Arduino UNO: модуль ULN2003 и шаговый мотор 28BYJ-48.
 *
 * Цикл: подъём стрелы на 90° за 4 с → пауза 10 с → опускание за 4 с → пауза 20 с → снова.
 * Опущенное положение задаётся вручную: стрела ставится на место проворачиванием вала
 * при снятом питании, датчиков и поиска нуля нет.
 *
 * Входы IN1..IN4 модуля надеты на выводы D12..D9 — это биты PB4..PB1 порта PORTB, все
 * четыре обмотки переключаются одной записью в порт. PWM шаговому мотору не нужен:
 * скорость задаётся темпом шагов в программе.
 */

#include <Arduino.h>

// ============================== Настройки ==============================

/// Направление вращения вала, которым стрела поднимается: 1 или -1.
/// Если после включения стрела пошла вниз — поменять знак.
constexpr int8_t ARM_UP_DIR = 1;

/// Время подъёма или опускания стрелы, мс.
constexpr uint32_t MOVE_TIME_MS = 4000;

/// Доля времени хода, уходящая на разгон (на торможение — столько же), 0..0.5.
/// Разгон и торможение плавные, без рывка: скорость нарастает и спадает по S-образной кривой.
/// 0.375 — это разгон 1,5 с, равномерный ход 1 с и торможение 1,5 с при пиковой скорости
/// около 408 полушагов/с. Если под тяжёлой стрелой мотор теряет шаги, значение уменьшить:
/// пик скорости станет ниже.
constexpr float RAMP_FRACTION = 0.375f;

/// Пауза с поднятой стрелой, мс.
constexpr uint32_t HOLD_UP_MS = 10000;

/// Пауза с опущенной стрелой, мс.
constexpr uint32_t HOLD_DOWN_MS = 20000;

/// Пауза после включения питания до первого подъёма, мс.
constexpr uint32_t STARTUP_MS = 2000;

/// Держать ли стрелу обмотками на паузах. false — на паузе обмотки выключаются и ток через
/// модуль не идёт: от аккумулятора выходит примерно втрое дольше, но стрела держится только
/// трением редуктора, и её можно сдвинуть рукой. В поднятом положении это безопасно,
/// в опущенном — если стрела без тока не проседает (проверить при снятом питании).
constexpr bool HOLD_UP_WITH_COILS = false;
constexpr bool HOLD_DOWN_WITH_COILS = false;

/// Писать смену состояний в последовательный порт — для контроля по Serial Monitor.
constexpr bool LOG_TO_SERIAL = true;

/// Скорость последовательного порта для журнала, бод.
constexpr uint32_t LOG_BAUD = 9600;

static_assert((0.0f < RAMP_FRACTION) && (RAMP_FRACTION <= 0.5f), "RAMP_FRACTION must be in 0..0.5");

// ============================= Мотор 28BYJ-48 =============================

/// Полушагов на ход стрелы — 90° оборота выходного вала: 64 × 63,684 / 4 ≈ 1019.
/// Число взято чётным, чтобы в обоих концах хода были включены обе обмотки — так держит
/// сильнее. Один полушаг — 0,088°: если стрела встаёт не ровно на 90°, число подбирается.
constexpr uint16_t HALF_STEPS_PER_MOVE = 1020;

/// Биты порта PORTB, к которым подключены входы модуля: IN1 — D12, IN2 — D11, IN3 — D10,
/// IN4 — D9.
constexpr uint8_t IN1_BIT = 4;
constexpr uint8_t IN2_BIT = 3;
constexpr uint8_t IN3_BIT = 2;
constexpr uint8_t IN4_BIT = 1;

/// Маска битов PORTB с обмотками (D9..D12).
constexpr uint8_t COILS_MASK =
    (1U << IN1_BIT) | (1U << IN2_BIT) | (1U << IN3_BIT) | (1U << IN4_BIT);

/// Порядок фаз полушагового режима: A, AB, B, BC, C, CD, D, DA.
const uint8_t PHASES[8] = {
    (1U << IN1_BIT),                        // A
    (1U << IN1_BIT) | (1U << IN2_BIT),      // AB
    (1U << IN2_BIT),                        // B
    (1U << IN2_BIT) | (1U << IN3_BIT),      // BC
    (1U << IN3_BIT),                        // C
    (1U << IN3_BIT) | (1U << IN4_BIT),      // CD
    (1U << IN4_BIT),                        // D
    (1U << IN4_BIT) | (1U << IN1_BIT)       // DA
};

/// Номер фазы A+B в PHASES.
constexpr uint8_t PHASE_AB = 1;

/**
 * \brief  Драйвер мотора 28BYJ-48 на модуле ULN2003: четыре обмотки, полушаговый режим.
 */
class Stepper28Byj48
{
public:
    void Begin();
    void Step(int8_t dir);
    void Release();
    void Enable();

private:
    void ApplyPhase();

    uint8_t phase = PHASE_AB;   ///< Текущая фаза, номер в PHASES
};

/**
 * \brief  Настроить выводы порта и включить фазу A+B.
 *
 * Включение питания не сбивает выставленное вручную положение: ротор подтянется к
 * ближайшему положению этой фазы не более чем на два полушага мотора, что на выходном валу
 * меньше 0,2°.
 */
void Stepper28Byj48::Begin()
{
    DDRB |= COILS_MASK;
    ApplyPhase();
}

/**
 * \brief  Сделать один полушаг.
 *
 * \param  dir  Направление: 1 или -1.
 */
void Stepper28Byj48::Step(int8_t dir)
{
    phase = (uint8_t)((phase + dir) & 0x07U);
    ApplyPhase();
}

/**
 * \brief  Выключить обмотки: ток через модуль не идёт, ротор держится только зубцами.
 */
void Stepper28Byj48::Release()
{
    PORTB = (uint8_t)(PORTB & (uint8_t)~COILS_MASK);
}

/**
 * \brief  Переключить обмотки на текущую фазу одной записью в порт.
 */
void Stepper28Byj48::ApplyPhase()
{
    PORTB = (uint8_t)((PORTB & (uint8_t)~COILS_MASK) | PHASES[phase]);
}

/**
 * \brief  Снова включить обмотки на текущей фазе — ротор вернётся на своё место.
 */
void Stepper28Byj48::Enable()
{
    ApplyPhase();
}

// ============================== Профиль хода ==============================

constexpr uint32_t MOVE_TIME_US = MOVE_TIME_MS * 1000U;       ///< Ход стрелы, мкс
constexpr float MOVE_TIME_S = (float)MOVE_TIME_MS * 1.0e-3f;  ///< Ход стрелы, с
constexpr float RAMP_TIME_S = MOVE_TIME_S * RAMP_FRACTION;    ///< Время разгона, с
constexpr float INV_RAMP_TIME_S = 1.0f / RAMP_TIME_S;         ///< Обратное время разгона, 1/с

/// Скорость равномерного хода, полушагов/с — наибольшая за ход. Вместе с разгоном и
/// торможением она укладывает весь ход ровно в MOVE_TIME_S.
constexpr float PEAK_RATE = HALF_STEPS_PER_MOVE / (MOVE_TIME_S - RAMP_TIME_S);

/// Полушагов, проходимых за время разгона (за торможение — столько же).
constexpr float RAMP_STEPS = 0.5f * PEAK_RATE * RAMP_TIME_S;

/**
 * \brief  Положение стрелы в заданный момент хода — куда ей положено подъехать к этому времени.
 *
 * Профиль S-образный. На разгоне ускорение сначала растёт, потом линейно падает до нуля,
 * поэтому скорость входит в равномерный ход без ступеньки; торможение зеркально. Каждая
 * итерация loop() спрашивает профиль, где стреле положено быть сейчас, и делает столько
 * шагов, сколько нужно, чтобы догнать это положение.
 *
 * \param  elapsedUs  Время от начала хода, мкс, не больше MOVE_TIME_US.
 * \return  Положение стрелы в полушагах от начала хода, 0..HALF_STEPS_PER_MOVE.
 */
static uint16_t StepsAt(uint32_t elapsedUs)
{
    float t = (float)elapsedUs * 1.0e-6f;
    const bool isSecondHalf = (0.5f * MOVE_TIME_S) < t;
    if (isSecondHalf)
    {
        t = MOVE_TIME_S - t;     // вторая половина зеркальна — считать от конца хода
    }

    float steps;
    if ((0.5f * RAMP_TIME_S) > t)
    {
        // Разгон, ускорение растёт: пройденный путь пропорционален кубу времени
        const float y = t * INV_RAMP_TIME_S;
        steps = (4.0f / 3.0f) * RAMP_STEPS * y * y * y;
    }
    else if (RAMP_TIME_S > t)
    {
        // Разгон, ускорение падает до нуля
        const float y = t * INV_RAMP_TIME_S;
        const float z = 1.0f - y;
        steps = 2.0f * RAMP_STEPS * (y - 0.5f + (2.0f / 3.0f) * z * z * z);
    }
    else
    {
        // Равномерный ход
        steps = RAMP_STEPS + PEAK_RATE * (t - RAMP_TIME_S);
    }

    if (isSecondHalf)
    {
        steps = HALF_STEPS_PER_MOVE - steps;
    }
    return (uint16_t)(steps + 0.5f);
}

// ============================ Автомат шлакбаума ============================

/// Состояния стрелы.
enum class State : uint8_t
{
    BOOT,       ///< Включение питания: настроить оборудование
    STARTUP,    ///< Пауза после включения, стрела опущена
    RAISING,    ///< Подъём на 90°
    HOLD_UP,    ///< Поднята
    LOWERING,   ///< Опускание
    HOLD_DOWN   ///< Опущена
};

/**
 * \brief  Журнал: напечатать метку состояния с текущим временем.
 *
 * \param  text  Метка состояния.
 */
static void LogState(const char* text)
{
    if (LOG_TO_SERIAL)
    {
        Serial.print(millis());
        Serial.print(F(" ms: "));
        Serial.println(text);
    }
}

/**
 * \brief  Автомат шлакбаума: подъём → пауза → опускание → пауза → снова.
 *
 * На паузах обмотки либо удерживают стрелу, либо выключаются — HOLD_UP_WITH_COILS,
 * HOLD_DOWN_WITH_COILS.
 */
class BarrierGate
{
public:
    void Tick();

private:
    void Begin();
    void StartMove(State moveState);
    void PollMove();

    Stepper28Byj48 motor;              ///< Мотор со стрелой
    State state = State::BOOT;         ///< Текущее состояние
    uint32_t stateStartMs = 0;         ///< millis() входа в паузу (0 — момент включения)
    uint32_t moveStartUs = 0;          ///< micros() начала хода
    uint16_t armPos = 0;               ///< Положение стрелы, полушагов от опущенного
};

/**
 * \brief  Продвинуть автомат; вызывать из loop() так часто, как возможно, без delay().
 */
void BarrierGate::Tick()
{
    switch (state)
    {
        case State::BOOT:
            Begin();
            state = State::STARTUP;
            break;

        case State::STARTUP:
            if (STARTUP_MS <= (uint32_t)(millis() - stateStartMs))
            {
                StartMove(State::RAISING);
            }
            break;

        case State::RAISING:
        case State::LOWERING:
            PollMove();
            break;

        case State::HOLD_UP:
            if (HOLD_UP_MS <= (uint32_t)(millis() - stateStartMs))
            {
                StartMove(State::LOWERING);
            }
            break;

        case State::HOLD_DOWN:
            if (HOLD_DOWN_MS <= (uint32_t)(millis() - stateStartMs))
            {
                StartMove(State::RAISING);
            }
            break;

        default:
            break;
    }
}

/**
 * \brief  Настроить оборудование: журнал и обмотки мотора.
 */
void BarrierGate::Begin()
{
    if (LOG_TO_SERIAL)
    {
        Serial.begin(LOG_BAUD);
    }
    motor.Begin();
    LogState("power on, arm is down");
}

/**
 * \brief  Начать ход стрелы.
 *
 * \param  moveState  State::RAISING или State::LOWERING.
 */
void BarrierGate::StartMove(State moveState)
{
    motor.Enable();
    state = moveState;
    moveStartUs = micros();
    LogState(State::RAISING == moveState ? "raising" : "lowering");
}

/**
 * \brief  Двигать стрелу по профилю, пока не выйдет время хода, затем уйти в паузу.
 */
void BarrierGate::PollMove()
{
    const bool isRaising = (State::RAISING == state);
    const int16_t armDir = isRaising ? 1 : -1;
    const int8_t motorDir = isRaising ? ARM_UP_DIR : (int8_t)(-ARM_UP_DIR);

    uint32_t elapsedUs = (uint32_t)(micros() - moveStartUs);
    if (MOVE_TIME_US < elapsedUs)
    {
        elapsedUs = MOVE_TIME_US;
    }

    // Догнать положение, предписанное профилем на текущий момент. Профиль отсчитывает путь
    // от начала хода, стрела — от опущенного положения: при опускании эти отсчёты встречные.
    const uint16_t passed = StepsAt(elapsedUs);
    const uint16_t target = isRaising ? passed : (uint16_t)(HALF_STEPS_PER_MOVE - passed);
    while (target != armPos)
    {
        armPos = (uint16_t)(armPos + armDir);
        motor.Step(motorDir);
    }

    if (MOVE_TIME_US <= elapsedUs)
    {
        if (isRaising)
        {
            state = State::HOLD_UP;
            LogState("up");
        }
        else
        {
            state = State::HOLD_DOWN;
            LogState("down");
        }
        if (!(isRaising ? HOLD_UP_WITH_COILS : HOLD_DOWN_WITH_COILS))
        {
            motor.Release();
        }
        stateStartMs = millis();
    }
}

// ================================ Скетч ================================

/**
 * \brief  Ничего не делает: оборудование настраивает сам автомат при первом входе в loop().
 */
void setup()
{
}

/**
 * \brief  Крутить автомат шлакбаума.
 */
void loop()
{
    static BarrierGate gate;   // Единственный экземпляр: хранит состояние между вызовами
    gate.Tick();
}
