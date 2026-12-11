/**
 * \brief  Игрушечный шлагбаум на Arduino UNO: модуль ULN2003 и шаговый мотор 28BYJ-48.
 *
 * Цикл: подъём стрелы на 90° за 4 с → пауза 10 с → опускание за 4 с → пауза 20 с → снова.
 * Опущенное положение задаётся вручную: стрела ставится на место проворачиванием вала
 * при снятом питании или при удержании кнопки. Датчиков и поиска нуля нет.
 *
 * Входы IN1..IN4 модуля надеты на выводы D12..D9 — это биты PB4..PB1 порта PORTB, все
 * четыре обмотки переключаются одной записью в порт. PWM шаговому мотору не нужен:
 * скорость задаётся темпом шагов в программе.
 *
 * Кнопка между D13 и GND переключает режимы, а динамик на D3 через транзистор озвучивает
 * события. Как они устроены — Button.h и SoundEngine.h.
 */

#include <Arduino.h>

#include "Button.h"
#include "SoundEngine.h"

static void Say(Phrase phrase);
static void Play(Effect effect);
static void StopEffect();

// ============================== Настройки ==============================

/// Направление вращения вала, которым стрела поднимается: 1 или -1.
/// Если после включения стрела пошла вниз — поменять знак.
constexpr int8_t ARM_UP_DIR = 1;

/// Время подъёма или опускания стрелы при обычной скорости, мс.
constexpr uint32_t MOVE_TIME_MS = 4000;

/// То же при быстрой и медленной скорости (тройной клик кнопки), мс.
constexpr uint32_t MOVE_TIME_FAST_MS = 2000;
constexpr uint32_t MOVE_TIME_SLOW_MS = 8000;

/// Доля времени хода, уходящая на разгон (на торможение — столько же), 0..0.5.
/// Разгон и торможение плавные, без рывка: скорость нарастает и спадает по S-образной кривой.
/// 0.375 — это разгон 1,5 с, равномерный ход 1 с и торможение 1,5 с при пиковой скорости
/// около 408 полушагов/с. Если под тяжёлой стрелой мотор теряет шаги, время хода
/// увеличьте или выберите медленную скорость: пик станет ниже.
constexpr float RAMP_FRACTION = 0.375f;

/// Пауза с поднятой стрелой в автомате, мс.
constexpr uint32_t HOLD_UP_MS = 10000;

/// Пауза с опущенной стрелой в автомате, мс.
constexpr uint32_t HOLD_DOWN_MS = 20000;

/// Пауза после включения питания до первого подъёма, мс.
constexpr uint32_t STARTUP_MS = 2000;

/// Пауза вверху в режимах «По команде» и «Ручной», мс.
constexpr uint32_t OPEN_HOLD_MS = 6000;

/// Гудки перед опусканием в режимах «По команде» и «Игра»: стрела опустится, когда они
/// закончатся, мс.
constexpr uint32_t WARN_MS = 900;

/// Голосовое «Осторожно!» перед гудками: фраза звучит около секунды, начинается за столько
/// мс до опускания.
constexpr uint32_t CAREFUL_MS = 1200;

/// В режиме «Игра»: стрела открыта, мс, а закрыта — случайное время в этих пределах, мс. За время
/// открытия успевают прозвучать «Проезжай!», «Осторожно!» и гудки.
constexpr uint32_t GAME_OPEN_MS = 4000;
constexpr uint32_t GAME_WAIT_MIN_MS = 3000;
constexpr uint32_t GAME_WAIT_MAX_MS = 15000;

/// Пауза перед первым подъёмом после смены режима, мс.
constexpr uint32_t RESTART_MS = 1000;

/// Держать ли стрелу обмотками на паузах. false — на паузе обмотки выключаются и ток через
/// модуль не идёт: от аккумулятора выходит примерно втрое дольше, но стрела держится только
/// трением редуктора, и её можно сдвинуть рукой. В поднятом положении это безопасно,
/// в опущенном — если стрела без тока не проседает (проверить при снятом питании).
constexpr bool HOLD_UP_WITH_COILS = false;
constexpr bool HOLD_DOWN_WITH_COILS = false;

/// Подавать ли сигналы и голос.
constexpr bool SOUND_ENABLED = true;

/// Громкость эффектов (сирена, гудки) и голоса, 0..256.
constexpr uint16_t EFFECT_VOLUME = 200;
constexpr uint16_t VOICE_VOLUME = 256;

/// Кнопка между этим выводом и GND; резистор не нужен.
constexpr uint8_t BUTTON_PIN = 13;

/// Динамик через транзистор: база транзистора на этом выводе через 1 кОм, коллектор на
/// конденсатор 220–470 мкФ, конденсатор на динамик, динамик на 5V. Нужен вывод OC2B Timer2.
constexpr uint8_t SPEAKER_PIN = 3;

/// Писать смену состояний в последовательный порт — для контроля по Serial Monitor.
constexpr bool LOG_TO_SERIAL = true;

/// Дописывать после каждой строки журнала нагрузку на процессор: самый долгий проход loop(), а со
/// звуком ещё среднее и наибольшее время прерывания отсчёта.
constexpr bool LOG_LOOP_TIME = true;

/// Скорость последовательного порта для журнала, бод.
constexpr uint32_t LOG_BAUD = 9600;

static_assert((0.0f < RAMP_FRACTION) && (RAMP_FRACTION <= 0.5f), "RAMP_FRACTION must be in 0..0.5");
static_assert(3 == SPEAKER_PIN, "speaker must be on D3 (OC2B of Timer2)");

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
    void Home();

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

/**
 * \brief  Вернуть счётчик фаз к фазе A+B и включить её: после установки стрелы вручную
 *         это новое опущенное положение.
 */
void Stepper28Byj48::Home()
{
    phase = PHASE_AB;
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
 * \brief  Профиль движения: как положение стрелы зависит от времени хода.
 */
struct Motion
{
    /// Параметры профиля для одного времени хода.
    struct Profile
    {
        uint32_t timeUs;    ///< Время хода, мкс
        float timeS;        ///< Время хода, с
        float rampS;        ///< Время разгона, с
        float invRampS;     ///< Обратное время разгона, 1/с
        float peakRate;     ///< Скорость равномерного хода, полушагов/с
        float rampSteps;    ///< Полушагов за разгон
    };

    /// Профиль обычной скорости: считается при компиляции.
    static constexpr Profile Default()
    {
        // Inline: от функции нужна константа при компиляции — членом класса Profile быть не может
        return Profile{MOVE_TIME_US, MOVE_TIME_S, RAMP_TIME_S, INV_RAMP_TIME_S, PEAK_RATE, RAMP_STEPS};
    }

    /// Собрать профиль для другого времени хода.
    static Profile Make(uint32_t moveTimeMs);

    /**
     * \brief  Положение стрелы в заданный момент хода — куда ей положено подъехать к этому времени.
     *
     * Профиль S-образный. На разгоне ускорение сначала растёт, потом линейно падает до нуля,
     * поэтому скорость входит в равномерный ход без ступеньки; торможение зеркально. Каждая
     * итерация loop() спрашивает профиль, где стреле положено быть сейчас, и делает столько
     * шагов, сколько нужно, чтобы догнать это положение.
     *
     * \param  profile    Профиль хода.
     * \param  elapsedUs  Время от начала хода, мкс, не больше profile.timeUs.
     * \return  Положение стрелы в полушагах от начала хода, 0..HALF_STEPS_PER_MOVE.
     */
    static uint16_t StepsAt(const Profile& profile, uint32_t elapsedUs);
};

/**
 * \brief  Собрать профиль хода для заданного времени движения.
 *
 * \param  moveTimeMs  Время подъёма или опускания, мс.
 * \return  Профиль.
 */
Motion::Profile Motion::Make(uint32_t moveTimeMs)
{
    Profile profile;
    profile.timeUs = moveTimeMs * 1000U;
    profile.timeS = (float)moveTimeMs * 1.0e-3f;
    profile.rampS = profile.timeS * RAMP_FRACTION;
    profile.invRampS = 1.0f / profile.rampS;
    profile.peakRate = (float)HALF_STEPS_PER_MOVE / (profile.timeS - profile.rampS);
    profile.rampSteps = 0.5f * profile.peakRate * profile.rampS;
    return profile;
}

/**
 * \brief  См. объявление в Motion.
 */
uint16_t Motion::StepsAt(const Profile& profile, uint32_t elapsedUs)
{
    float t = (float)elapsedUs * 1.0e-6f;
    const bool isSecondHalf = (0.5f * profile.timeS) < t;
    if (isSecondHalf)
    {
        t = profile.timeS - t;     // вторая половина зеркальна — считать от конца хода
    }

    float steps;
    if ((0.5f * profile.rampS) > t)
    {
        // Разгон, ускорение растёт: пройденный путь пропорционален кубу времени
        const float y = t * profile.invRampS;
        steps = (4.0f / 3.0f) * profile.rampSteps * y * y * y;
    }
    else if (profile.rampS > t)
    {
        // Разгон, ускорение падает до нуля
        const float y = t * profile.invRampS;
        const float z = 1.0f - y;
        steps = 2.0f * profile.rampSteps * (y - 0.5f + (2.0f / 3.0f) * z * z * z);
    }
    else
    {
        // Равномерный ход
        steps = profile.rampSteps + profile.peakRate * (t - profile.rampS);
    }

    if (isSecondHalf)
    {
        steps = HALF_STEPS_PER_MOVE - steps;
    }
    return (uint16_t)(steps + 0.5f);
}

using Profile = Motion::Profile;   ///< Профиль текущей скорости хода

// ============================== Режимы и звук ==============================

/// Режимы шлагбаума: перелистываются двойным кликом кнопки по кругу.
enum class Mode : uint8_t
{
    AUTO,        ///< Автомат: цикл без остановки, клик — пауза
    ON_COMMAND,  ///< По команде: клик открывает, через паузу закрывается сам
    MANUAL,      ///< Ручной: клик открывает, клик закрывает
    HOLD_OPEN,   ///< Держи: открыто, пока кнопка нажата
    GAME,        ///< Игра: открыто 3 с в случайные моменты
    COUNT
};

/// Скорость хода: перелистывается тройным кликом кнопки по кругу.
enum class Speed : uint8_t
{
    NORMAL,  ///< Обычная
    FAST,    ///< Быстрая
    SLOW,    ///< Медленная
    COUNT
};

/// Состояния стрелы.
enum class State : uint8_t
{
    BOOT,        ///< Включение питания: настроить оборудование
    STARTUP,     ///< Пауза после включения, стрела опущена
    RAISING,     ///< Подъём на 90°
    HOLD_UP,     ///< Поднята, пауза с отсчётом времени
    LOWERING,    ///< Опускание
    HOLD_DOWN,   ///< Опущена, пауза с отсчётом времени
    REST_DOWN,   ///< Опущена, ждёт команды
    REST_UP,     ///< Поднята, ждёт команды
    FREE_ARM     ///< Обмотки сняты: стрелу ставят вручную
};

constexpr uint16_t GLIDE_LOW_HZ = 300;     ///< Начало глиссандо в режиме «Держи», Гц
constexpr uint16_t GLIDE_HIGH_HZ = 1500;   ///< Конец глиссандо в режиме «Держи», Гц
constexpr uint16_t BLIP_SLOW_HZ = 698;     ///< Отклик скорости: медленная
constexpr uint16_t BLIP_NORMAL_HZ = 1047;  ///< Отклик скорости: обычная
constexpr uint16_t BLIP_FAST_HZ = 1568;    ///< Отклик скорости: быстрая

/// Сколько ждать до открытия в игре, мс.
static uint32_t GameWaitMs()
{
    return (uint32_t)random((long)GAME_WAIT_MIN_MS, (long)GAME_WAIT_MAX_MS);
}

/// Самый долгий проход loop() с прошлого сброса, мкс.
static uint32_t& LoopMaxUs()
{
    static uint32_t maxUs = 0;   // Единственная переменная журнала времени loop()
    return maxUs;
}

/// Печатал ли прошлый проход loop() строку журнала: печать долога сама по себе, в оценку не идёт.
static bool& LogPass()
{
    static bool printed = false;
    return printed;
}

/**
 * \brief  Журнал: нагрузка на процессор с прошлого вызова, затем счёт заново — самый долгий проход
 *         loop(), а со звуком ещё среднее и наибольшее время прерывания отсчёта.
 */
static void LogLoad()
{
    if (LOG_TO_SERIAL)
    {
        Serial.print(F("   loop max "));
        Serial.print(LoopMaxUs());
        Serial.print(F(" us"));
        if (SOUND_ENABLED)
        {
            const IsrStats isr = SoundEngine::TakeSampleIsrStats();
            Serial.print(F(", isr "));
            Serial.print(isr.averageUs);
            Serial.print(F("/"));
            Serial.print(isr.maxUs);
            Serial.print(F(" us"));
        }
        Serial.println();
        LoopMaxUs() = 0;
    }
}

/**
 * \brief  Журнал: время и метка состояния.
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
        LogPass() = true;
    }
}

/**
 * \brief  Журнал: время и метка состояния, вслед за ними — нагрузка на процессор.
 *
 * \param  text  Метка состояния.
 */
static void LogEvent(const char* text)
{
    LogState(text);
    if (LOG_LOOP_TIME)
    {
        LogLoad();
    }
}

/**
 * \brief  Произнести фразу, если звук включён.
 *
 * \param  phrase  Фраза.
 */
static void Say(Phrase phrase)
{
    if (SOUND_ENABLED)
    {
        SoundEngine::Say(phrase);
    }
}

/**
 * \brief  Запустить эффект, если звук включён.
 *
 * \param  effect  Эффект.
 */
static void Play(Effect effect)
{
    if (SOUND_ENABLED)
    {
        SoundEngine::Play(effect);
    }
}

/**
 * \brief  Плавно остановить текущий эффект, если звук включён.
 */
static void StopEffect()
{
    if (SOUND_ENABLED)
    {
        SoundEngine::StopEffect();
    }
}

/// Стрела открыта: фраза «Открыто», а если её нет в наборе — «динь».
static void SayOpen()
{
#ifdef VOICE_HAS_OPEN
    Say(Phrase::Open);
#else
    Play(Effect::Ding);
#endif
}

/// Стрела закрыта: фраза «Закрыто», а если её нет в наборе — низкий тон.
static void SayClosed()
{
#ifdef VOICE_HAS_CLOSED
    Say(Phrase::Closed);
#else
    SoundEngine::PlayBlip(BLIP_SLOW_HZ);
#endif
}

/// Предупреждение перед опусканием: фраза «Осторожно!», а если её нет в наборе — одни гудки.
static void SayCareful()
{
#ifdef VOICE_HAS_CAREFUL
    Say(Phrase::Careful);
#endif
}

/// Пауза автомата: фраза, а если её нет в наборе — гудки.
static void SayPause(bool isOn)
{
#ifdef VOICE_HAS_PAUSE_ON
    Say(isOn ? Phrase::PauseOn : Phrase::PauseOff);
#else
    Play(isOn ? Effect::PauseOn : Effect::PauseOff);
#endif
}

// ============================ Автомат шлагбаума ============================

/**
 * \brief  Автомат шлагбаума: пять режимов, скорость и установка стрелы по кнопке.
 *
 * Общее для всех режимов: двойной клик листает режимы, тройной — скорость, удержание 2 с
 * снимает обмотки — стрелу можно поставить вручную, и отпущенная кнопка запоминает новое
 * опущенное положение. Смена режима никогда не разворачивает стрелу на ходу: она доходит
 * до конца хода, опускается, если была вверху, и новый режим начинается с опущенной.
 */
class BarrierGate
{
public:
    void Tick();

private:
    static Profile ProfileForSpeed(Speed speed);
    static Phrase ModePhrase(Mode value);
    static const char* ModeName(Mode value);
    static const char* SpeedName(Speed value);
    static uint16_t SpeedBlipHz(Speed value);
    static bool IsMoving(State value);

    void Begin();
    void StartMove(State moveState, bool withSound = true);
    void PollMove();
    void FinishMove(bool isRaising);
    void PollHoldUp();
    void PollHoldDown();
    void PollRest();
    void HandleButton(Button::Event event);
    void OnClick();
    void TogglePause();
    void SwitchMode();
    void SwitchSpeed();
    void EnterFreeArm();
    void LeaveFreeArm();
    void SettleIntoMode();
    void ApplyHoldCoils(bool isUp);

    Stepper28Byj48 motor;             ///< Мотор со стрелой
    Button button;                    ///< Кнопка режимов
    Profile profile = Motion::Default();   ///< Профиль текущей скорости
    State state = State::BOOT;        ///< Текущее состояние
    Mode mode = Mode::AUTO;           ///< Текущий режим
    Speed speed = Speed::NORMAL;      ///< Текущая скорость
    Speed pendingSpeed = Speed::NORMAL;   ///< Скорость после текущего хода
    uint32_t stateStartMs = 0;        ///< millis() входа в состояние (0 — момент включения)
    uint32_t moveStartUs = 0;         ///< micros() начала хода
    uint32_t waitMs = 0;              ///< Ожидание до открытия в игре, мс
    uint16_t armPos = 0;              ///< Положение стрелы, полушагов от опущенного
    bool paused = false;              ///< Автомат на паузе
    bool settling = false;            ///< Режим сменился: после хода встать в его состояние
    bool closeAfterRaise = false;     ///< «Держи»: кнопку отпустили во время подъёма
    uint8_t warnStage = 0;            ///< Предупреждение перед опусканием: 0 — нет, 1 — голос, 2 — гудки
};

/**
 * \brief  Профиль хода для скорости.
 */
Profile BarrierGate::ProfileForSpeed(Speed value)
{
    switch (value)
    {
        case Speed::FAST:
            return Motion::Make(MOVE_TIME_FAST_MS);

        case Speed::SLOW:
            return Motion::Make(MOVE_TIME_SLOW_MS);

        default:
            return Motion::Default();
    }
}

/**
 * \brief  Название режима голосом.
 */
Phrase BarrierGate::ModePhrase(Mode value)
{
    switch (value)
    {
        case Mode::ON_COMMAND:
            return Phrase::ModeCommand;

        case Mode::MANUAL:
            return Phrase::ModeManual;

        case Mode::HOLD_OPEN:
            return Phrase::ModeHold;

        case Mode::GAME:
            return Phrase::ModeGame;

        default:
            return Phrase::ModeAuto;
    }
}

/**
 * \brief  Название режима для журнала.
 */
const char* BarrierGate::ModeName(Mode value)
{
    switch (value)
    {
        case Mode::ON_COMMAND:
            return "mode on command";

        case Mode::MANUAL:
            return "mode manual";

        case Mode::HOLD_OPEN:
            return "mode hold";

        case Mode::GAME:
            return "mode game";

        default:
            return "mode auto";
    }
}

/**
 * \brief  Название скорости для журнала.
 */
const char* BarrierGate::SpeedName(Speed value)
{
    switch (value)
    {
        case Speed::FAST:
            return "speed fast";

        case Speed::SLOW:
            return "speed slow";

        default:
            return "speed normal";
    }
}

/**
 * \brief  Высота отклика на смену скорости: чем быстрее, тем выше.
 */
uint16_t BarrierGate::SpeedBlipHz(Speed value)
{
    switch (value)
    {
        case Speed::FAST:
            return BLIP_FAST_HZ;

        case Speed::SLOW:
            return BLIP_SLOW_HZ;

        default:
            return BLIP_NORMAL_HZ;
    }
}

bool BarrierGate::IsMoving(State value)
{
    return (State::RAISING == value) || (State::LOWERING == value);
}

/**
 * \brief  Продвинуть автомат; вызывать из loop() так часто, как возможно, без delay().
 */
void BarrierGate::Tick()
{
    switch (state)
    {
        case State::BOOT:
            Begin();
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
            PollHoldUp();
            break;

        case State::HOLD_DOWN:
            PollHoldDown();
            break;

        case State::REST_DOWN:
            PollRest();
            break;

        default:
            break;
    }

    for (Button::Event event = button.Poll(); Button::Event::None != event; event = button.Poll())
    {
        HandleButton(event);
    }
}

/**
 * \brief  Настроить оборудование: журнал, мотор, звук и кнопку.
 */
void BarrierGate::Begin()
{
    if (LOG_TO_SERIAL)
    {
        Serial.begin(LOG_BAUD);
    }
    motor.Begin();
    button.Begin(BUTTON_PIN);
    if (SOUND_ENABLED)
    {
        SoundEngine::Instance().Begin(SPEAKER_PIN, EFFECT_VOLUME, VOICE_VOLUME);
    }
    randomSeed(((uint32_t)analogRead(0) << 16) ^ micros());
    LoopMaxUs() = 0;
    LogEvent("power on, arm is down");
    Say(Phrase::Hello);
    state = State::STARTUP;
    stateStartMs = millis();
}

/**
 * \brief  Начать ход стрелы.
 *
 * \param  moveState  State::RAISING или State::LOWERING.
 * \param  withSound  Озвучить ход; без звука — когда он сам служит ответом на кнопку.
 */
void BarrierGate::StartMove(State moveState, bool withSound)
{
    const bool isRaising = (State::RAISING == moveState);
    motor.Enable();
    state = moveState;
    moveStartUs = micros();

    // Журнал раньше звука: строка нагрузки тогда относится к прошлой паузе, а не к первым отсчётам хода
    LogEvent(isRaising ? "raising" : "lowering");
    if (withSound)
    {
        if (settling)
        {
            Play(Effect::Clack);         // Стрела возвращается вниз для нового режима — без сирены
        }
        else
        {
            switch (mode)
            {
                case Mode::AUTO:
                    Play(Effect::Clack);     // Автомат ходит сам: сирена каждые полминуты утомила бы
                    break;

                case Mode::HOLD_OPEN:
                    SoundEngine::PlayGlide(isRaising ? GLIDE_LOW_HZ : GLIDE_HIGH_HZ,
                                           isRaising ? GLIDE_HIGH_HZ : GLIDE_LOW_HZ,
                                           (uint16_t)(profile.timeUs / 1000U));
                    break;

                default:
                    Play(Effect::Siren);     // Начинается с «клац» и идёт до конца хода
                    break;
            }
        }
    }
}

/**
 * \brief  Двигать стрелу по профилю, пока не выйдет время хода.
 */
void BarrierGate::PollMove()
{
    const bool isRaising = (State::RAISING == state);
    const int16_t armDir = isRaising ? 1 : -1;
    const int8_t motorDir = isRaising ? ARM_UP_DIR : (int8_t)(-ARM_UP_DIR);

    uint32_t elapsedUs = (uint32_t)(micros() - moveStartUs);
    if (profile.timeUs < elapsedUs)
    {
        elapsedUs = profile.timeUs;
    }

    // Догнать положение, предписанное профилем на текущий момент. Профиль отсчитывает путь
    // от начала хода, стрела — от опущенного положения: при опускании эти отсчёты встречные.
    const uint16_t passed = Motion::StepsAt(profile, elapsedUs);
    const uint16_t target = isRaising ? passed : (uint16_t)(HALF_STEPS_PER_MOVE - passed);
    while (target != armPos)
    {
        armPos = (uint16_t)(armPos + armDir);
        motor.Step(motorDir);
    }

    if (profile.timeUs <= elapsedUs)
    {
        FinishMove(isRaising);
    }
}

/**
 * \brief  Ход окончен: остановить сигнал хода и перейти в состояние режима.
 *
 * \param  isRaising  Закончился подъём (иначе опускание).
 */
void BarrierGate::FinishMove(bool isRaising)
{
    StopEffect();

    // Скорость, выбранная на ходу, вступает в силу: следующий ход пойдёт уже с ней
    if (pendingSpeed != speed)
    {
        speed = pendingSpeed;
        profile = ProfileForSpeed(speed);
    }

    if (settling)
    {
        if (isRaising)
        {
            StartMove(State::LOWERING);   // Режим сменился во время подъёма: сначала опустить
            return;
        }
        settling = false;
        LogEvent("down");
        SettleIntoMode();
        return;
    }

    if (isRaising)
    {
        // «Держи»: кнопку отпустили ещё во время подъёма — сразу закрывать
        if ((Mode::HOLD_OPEN == mode) && (closeAfterRaise || !button.IsPressed()))
        {
            closeAfterRaise = false;
            StartMove(State::LOWERING);
            return;
        }
        switch (mode)
        {
            case Mode::AUTO:
                state = State::HOLD_UP;
                Play(Effect::Ding);
                break;

            case Mode::MANUAL:
                state = State::REST_UP;
                SayOpen();
                break;

            case Mode::HOLD_OPEN:
                state = State::REST_UP;
                break;

            default:
                state = State::HOLD_UP;
                warnStage = 0;
                Say(Phrase::Go);
                break;
        }
        ApplyHoldCoils(true);
        LogEvent("up");
    }
    else
    {
        switch (mode)
        {
            case Mode::AUTO:
                state = State::HOLD_DOWN;
                break;

            default:
                state = State::REST_DOWN;
                SayClosed();
                if (Mode::GAME == mode)
                {
                    waitMs = GameWaitMs();
                }
                break;
        }
        ApplyHoldCoils(false);
        LogEvent("down");
    }
    stateStartMs = millis();
}

/**
 * \brief  Стрела поднята: отсчитать паузу; перед опусканием в режимах «По команде» и «Игра» —
 *         «Осторожно!» и гудки.
 */
void BarrierGate::PollHoldUp()
{
    const uint32_t heldMs = (uint32_t)(millis() - stateStartMs);
    uint32_t holdMs = OPEN_HOLD_MS;
    if (Mode::AUTO == mode)
    {
        holdMs = HOLD_UP_MS;
    }
    else if (Mode::GAME == mode)
    {
        holdMs = GAME_OPEN_MS;
    }

    const bool warns = (Mode::ON_COMMAND == mode) || (Mode::GAME == mode);
    if (warns && (1U > warnStage) && ((holdMs - WARN_MS - CAREFUL_MS) <= heldMs))
    {
        warnStage = 1;
        SayCareful();
    }
    if (warns && (2U > warnStage) && ((holdMs - WARN_MS) <= heldMs))
    {
        warnStage = 2;
        Play(Effect::Warn);
    }
    if ((Mode::AUTO == mode) && paused)
    {
        return;
    }
    if (holdMs <= heldMs)
    {
        StartMove(State::LOWERING);
    }
}

/**
 * \brief  Стрела опущена в автомате: отсчитать паузу, если нет паузы пользователя.
 */
void BarrierGate::PollHoldDown()
{
    const uint32_t heldMs = (uint32_t)(millis() - stateStartMs);
    if (!paused && (HOLD_DOWN_MS <= heldMs))
    {
        StartMove(State::RAISING);
    }
}

/**
 * \brief  Стрела опущена и ждёт команды; в игре — случайное время до открытия.
 */
void BarrierGate::PollRest()
{
    if ((Mode::GAME == mode) && (waitMs <= (uint32_t)(millis() - stateStartMs)))
    {
        StartMove(State::RAISING);
    }
}

/**
 * \brief  Разобрать событие кнопки.
 *
 * \param  event  Событие.
 */
void BarrierGate::HandleButton(Button::Event event)
{
    switch (event)
    {
        case Button::Event::Press:
            if ((Mode::HOLD_OPEN == mode) && (State::REST_DOWN == state))
            {
                StartMove(State::RAISING);
            }
            break;

        case Button::Event::Release:
            if (Mode::HOLD_OPEN == mode)
            {
                if (State::REST_UP == state)
                {
                    StartMove(State::LOWERING);
                }
                else if (State::RAISING == state)
                {
                    closeAfterRaise = true;
                }
            }
            break;

        case Button::Event::Click:
            OnClick();
            break;

        case Button::Event::DoubleClick:
            SwitchMode();
            break;

        case Button::Event::TripleClick:
            SwitchSpeed();
            break;

        case Button::Event::HoldStart:
            if (Mode::HOLD_OPEN != mode)
            {
                EnterFreeArm();
            }
            break;

        case Button::Event::HoldEnd:
            if (State::FREE_ARM == state)
            {
                LeaveFreeArm();
            }
            break;

        default:
            break;
    }
}

/**
 * \brief  Клик: главное действие режима.
 */
void BarrierGate::OnClick()
{
    switch (mode)
    {
        case Mode::AUTO:
            TogglePause();
            break;

        case Mode::ON_COMMAND:
            if (State::REST_DOWN == state)
            {
                StartMove(State::RAISING);
            }
            else if (State::HOLD_UP == state)
            {
                StartMove(State::LOWERING);   // Не ждать гудков: закрыть сейчас
            }
            break;

        case Mode::MANUAL:
            if (State::REST_DOWN == state)
            {
                StartMove(State::RAISING);
            }
            else if (State::REST_UP == state)
            {
                StartMove(State::LOWERING);
            }
            break;

        case Mode::GAME:
            if (State::REST_DOWN == state)
            {
                StartMove(State::RAISING);   // Не ждать случайного времени
            }
            break;

        default:
            break;
    }
}

/**
 * \brief  Автомат: пауза — стрела доходит до конца хода и замирает; ещё клик — продолжить.
 */
void BarrierGate::TogglePause()
{
    paused = !paused;
    SayPause(paused);
    LogEvent(paused ? "pause" : "resume");
    if (!paused)
    {
        // Гудок «продолжаем» и есть сигнал к старту: «клац» его не перебивает
        if (State::HOLD_UP == state)
        {
            StartMove(State::LOWERING, false);
        }
        else if (State::HOLD_DOWN == state)
        {
            StartMove(State::RAISING, false);
        }
    }
}

/**
 * \brief  Двойной клик: следующий режим. На ходу стрелу не разворачиваем.
 */
void BarrierGate::SwitchMode()
{
    mode = (Mode)(((uint8_t)mode + 1U) % (uint8_t)Mode::COUNT);
    paused = false;
    closeAfterRaise = false;
    Say(ModePhrase(mode));
    LogEvent(ModeName(mode));

    if (IsMoving(state))
    {
        settling = true;
    }
    else if (0 < armPos)
    {
        settling = true;
        StartMove(State::LOWERING);
    }
    else
    {
        settling = false;
        SettleIntoMode();
    }
}

/**
 * \brief  Тройной клик: следующая скорость; на ходу она вступает после его конца.
 */
void BarrierGate::SwitchSpeed()
{
    pendingSpeed = (Speed)(((uint8_t)pendingSpeed + 1U) % (uint8_t)Speed::COUNT);
    if (!IsMoving(state))
    {
        speed = pendingSpeed;
        profile = ProfileForSpeed(speed);
    }
    SoundEngine::PlayBlip(SpeedBlipHz(pendingSpeed));
    LogEvent(SpeedName(pendingSpeed));
}

/**
 * \brief  Удержание: снять обмотки — стрелу можно поставить вручную.
 */
void BarrierGate::EnterFreeArm()
{
    StopEffect();
    motor.Release();
    state = State::FREE_ARM;

    // Прежние планы отменяются: после установки стрелы автомат начинается с опущенной
    settling = false;
    closeAfterRaise = false;
    Play(Effect::FreeArmOn);
    LogEvent("free arm");
}

/**
 * \brief  Кнопку отпустили после удержания: текущее положение стрелы — новое опущенное.
 */
void BarrierGate::LeaveFreeArm()
{
    armPos = 0;
    motor.Home();
    Play(Effect::FreeArmOk);
    SettleIntoMode();
    LogEvent("arm is down");
}

/**
 * \brief  Стрела опущена: встать в начальное состояние текущего режима.
 */
void BarrierGate::SettleIntoMode()
{
    switch (mode)
    {
        case Mode::AUTO:
            // Подъём через RESTART_MS: отсчёт нижней паузы начинается «в прошлом»
            state = State::HOLD_DOWN;
            stateStartMs = (uint32_t)(millis() - (HOLD_DOWN_MS - RESTART_MS));
            break;

        case Mode::GAME:
            state = State::REST_DOWN;
            stateStartMs = millis();
            waitMs = GameWaitMs();
            break;

        default:
            state = State::REST_DOWN;
            stateStartMs = millis();
            break;
    }
    ApplyHoldCoils(false);
}

/**
 * \brief  Обмотки на паузе: держат стрелу или сняты — как задано настройками.
 *
 * \param  isUp  Пауза вверху (иначе внизу).
 */
void BarrierGate::ApplyHoldCoils(bool isUp)
{
    if (!(isUp ? HOLD_UP_WITH_COILS : HOLD_DOWN_WITH_COILS))
    {
        motor.Release();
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
 * \brief  Крутить автомат шлагбаума и мерить время обычного прохода loop(): проход, который печатал
 *         строку журнала, в оценку не идёт.
 */
void loop()
{
    static BarrierGate gate;        // Единственный экземпляр: хранит состояние между вызовами
    static uint32_t lastUs = 0;     // micros() прошлого прохода

    const uint32_t nowUs = micros();
    if (LogPass())
    {
        LogPass() = false;
    }
    else if (LoopMaxUs() < (uint32_t)(nowUs - lastUs))
    {
        LoopMaxUs() = (uint32_t)(nowUs - lastUs);
    }
    lastUs = nowUs;
    gate.Tick();
}
