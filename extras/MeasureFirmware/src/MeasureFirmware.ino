/**
 * \brief  Диагностическая прошивка для замера токов: состояния по кругу.
 *
 * «Всё выключено» 10 с → «одна обмотка» 10 с → «две обмотки» 10 с → ход стрелы на 90° за 4 с,
 * пауза 2 с и ход обратно за 4 с. Стрела возвращается на место, поэтому цикл её не уводит.
 * Смена состояния печатается в последовательный порт. Драйвер мотора, профиль хода и
 * настройки — из основного скетча.
 */

#define setup SketchSetup
#define loop SketchLoop
#include "../../../Shlakbaum/Shlakbaum.ino"
#undef setup
#undef loop

// ============================== Замер токов ==============================

/// Время состояния «всё выключено», «одна обмотка», «две обмотки», мс.
constexpr uint32_t TEST_STATE_MS = 10000;

/// Пауза между ходами туда и обратно, мс: ход, пауза и обратный ход длятся как одно состояние.
constexpr uint32_t TEST_HOLD_MS = TEST_STATE_MS - 2U * MOVE_TIME_MS;

static_assert(TEST_STATE_MS > 2U * MOVE_TIME_MS, "TEST_STATE_MS must be longer than two moves");

/// Состояния замера.
enum class TestState : uint8_t
{
    OFF,        ///< Всё выключено
    ONE,        ///< Одна обмотка
    TWO,        ///< Две обмотки
    MOVE_OUT,   ///< Ход на 90°
    MOVE_HOLD,  ///< Пауза между ходами, две обмотки держат
    MOVE_BACK   ///< Ход обратно
};

/**
 * \brief  Один ход стрелы по профилю основного скетча.
 */
class TestMove
{
public:
    void Start(Stepper28Byj48* motor, int8_t motorDir);
    bool Poll(Stepper28Byj48* motor);

private:
    int8_t dir = 1;         ///< Направление
    uint32_t startUs = 0;   ///< micros() начала хода
    uint16_t passed = 0;    ///< Пройдено полушагов от начала хода
};

/**
 * \brief  Начать ход: включить обмотки и запомнить время.
 *
 * \param  motor     Мотор.
 * \param  motorDir  Направление: 1 или -1.
 */
void TestMove::Start(Stepper28Byj48* motor, int8_t motorDir)
{
    dir = motorDir;
    passed = 0;
    motor->Enable();
    startUs = micros();
}

/**
 * \brief  Двигать стрелу по профилю, пока не выйдет время хода.
 *
 * \param  motor  Мотор.
 * \return  true — ход окончен.
 */
bool TestMove::Poll(Stepper28Byj48* motor)
{
    uint32_t elapsedUs = (uint32_t)(micros() - startUs);
    if (MOVE_TIME_US < elapsedUs)
    {
        elapsedUs = MOVE_TIME_US;
    }

    const uint16_t target = Motion::StepsAt(Motion::Default(), elapsedUs);
    while (target != passed)
    {
        ++passed;
        motor->Step(dir);
    }
    return (MOVE_TIME_US <= elapsedUs);
}

// ================================ Скетч ================================

/**
 * \brief  Ничего не делает: оборудование настраивается при первом входе в loop().
 */
void setup()
{
}

/**
 * \brief  Крутить цикл замера.
 */
void loop()
{
    static Stepper28Byj48 motor;           // Мотор
    static TestMove testMove;              // Текущий ход
    static TestState state = TestState::OFF;
    static uint32_t stateStartMs = 0;      // millis() входа в состояние
    static bool begun = false;             // Оборудование настроено

    if (!begun)
    {
        begun = true;
        if (LOG_TO_SERIAL)
        {
            Serial.begin(LOG_BAUD);
        }
        motor.Begin();
        motor.Release();
        state = TestState::OFF;
        stateStartMs = millis();
        LogState("OFF: all coils off");
    }

    switch (state)
    {
        case TestState::OFF:
            if (TEST_STATE_MS <= (uint32_t)(millis() - stateStartMs))
            {
                motor.Step(1);             // A+B -> B: остаётся одна обмотка
                state = TestState::ONE;
                stateStartMs = millis();
                LogState("ONE coil");
            }
            break;

        case TestState::ONE:
            if (TEST_STATE_MS <= (uint32_t)(millis() - stateStartMs))
            {
                motor.Step(-1);            // B -> A+B: две обмотки
                state = TestState::TWO;
                stateStartMs = millis();
                LogState("TWO coils");
            }
            break;

        case TestState::TWO:
            if (TEST_STATE_MS <= (uint32_t)(millis() - stateStartMs))
            {
                state = TestState::MOVE_OUT;
                testMove.Start(&motor, ARM_UP_DIR);
                LogState("MOVE 90 deg, 4 s");
            }
            break;

        case TestState::MOVE_OUT:
            if (testMove.Poll(&motor))
            {
                state = TestState::MOVE_HOLD;
                stateStartMs = millis();
                LogState("HOLD 2 s, two coils");
            }
            break;

        case TestState::MOVE_HOLD:
            if (TEST_HOLD_MS <= (uint32_t)(millis() - stateStartMs))
            {
                state = TestState::MOVE_BACK;
                testMove.Start(&motor, (int8_t)(-ARM_UP_DIR));
                LogState("MOVE back, 4 s");
            }
            break;

        case TestState::MOVE_BACK:
            if (testMove.Poll(&motor))
            {
                motor.Release();
                state = TestState::OFF;
                stateStartMs = millis();
                LogState("OFF: all coils off");
            }
            break;

        default:
            break;
    }
}
