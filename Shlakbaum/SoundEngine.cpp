/**
 * \brief  Реализация звукового движка: отсчёты считаются в прерывании Timer1.
 */
#include "SoundEngine.h"

#include <Arduino.h>

#include "Adpcm.h"
#include "SineTable.h"

namespace
{

constexpr uint32_t SAMPLE_RATE_HZ = 8000;      ///< Отсчётов в секунду
constexpr uint16_t SAMPLES_PER_MS = (uint16_t)(SAMPLE_RATE_HZ / 1000U);
constexpr uint16_t FADE_SAMPLES = 32;          ///< Плавный вход и выход тона, отсчётов: 4 мс, сдвиг на 5
constexpr uint8_t FADE_STEP = 32;              ///< Шаг затухания при останове
constexpr uint8_t PWM_CENTER = 128;            ///< Скважность при тишине
constexpr uint16_t TIMER_TICKS = (uint16_t)(F_CPU / 8U / SAMPLE_RATE_HZ);   ///< Тактов Timer1 на отсчёт
constexpr uint16_t ISR_TICKS_PER_US = (uint16_t)(F_CPU / 8U / 1000000U);   ///< Тактов Timer1 в микросекунде
constexpr uint32_t INC_PER_HZ = 2097;          ///< Добавка фазы на 1 Гц в формате 8.24
constexpr uint16_t VOICE_STEP = (uint16_t)((32768UL * VOICE_RATE_HZ) / SAMPLE_RATE_HZ);
constexpr uint8_t NOISE_MUL = 73;           ///< Множитель генератора шума: период 256, все значения
constexpr uint8_t NOISE_ADD = 41;

static_assert((8U * SAMPLE_RATE_HZ * TIMER_TICKS) == F_CPU, "sample rate must divide F_CPU / 8");
static_assert((0U < VOICE_RATE_HZ) && (SAMPLE_RATE_HZ >= VOICE_RATE_HZ), "voice rate is out of range");
static_assert(0xFFFFU >= (32768UL * VOICE_RATE_HZ / SAMPLE_RATE_HZ), "voice step overflows");

constexpr uint8_t AMP_SOFT = 150;    ///< Сирена, гудки паузы
constexpr uint8_t AMP_MEDIUM = 165;  ///< Гудки, глиссандо
constexpr uint8_t AMP_LOUD = 190;    ///< «Динь»

constexpr uint8_t NO_LOOP = 0xFF;     ///< В эффекте нет повтора: за последним тоном он кончается

/// «Клац»: два щелчка шумом.
const SoundTone CLACK[] PROGMEM = {
    {1, 1, 14, 60, 0, 220, 1},
    {1, 1, 14, 0, 0, 255, 1}};

/// «Динь»: стрела поднята.
const SoundTone DING[] PROGMEM = {
    {1319, 1319, 140, 30, 0, AMP_LOUD, 0},
    {1047, 1047, 260, 0, 0, AMP_LOUD, 0}};

/// Сирена «виу-виу»: «клац» один раз, затем подъём тона по кругу до остановки.
const SoundTone SIREN[] PROGMEM = {
    {1, 1, 14, 60, 0, 220, 1},
    {1, 1, 14, 0, 0, 255, 1},
    {0, 0, 0, 0, 0, 0, 0},
    {520, 1100, 380, 120, 0, AMP_SOFT, 0}};

/// Три гудка перед опусканием.
const SoundTone WARN[] PROGMEM = {
    {1500, 1500, 120, 180, 2, AMP_MEDIUM, 0}};

/// Пауза: два низких гудка.
const SoundTone PAUSE_ON[] PROGMEM = {
    {660, 660, 110, 90, 1, AMP_SOFT, 0}};

/// Продолжаем: высокий гудок.
const SoundTone PAUSE_OFF[] PROGMEM = {
    {1320, 1320, 160, 0, 0, AMP_SOFT, 0}};

/// Обмотки сняты: низкий тон.
const SoundTone FREE_ARM_ON[] PROGMEM = {
    {220, 220, 300, 0, 0, AMP_MEDIUM, 0}};

/// Положение стрелы записано: восходящий тон.
const SoundTone FREE_ARM_OK[] PROGMEM = {
    {440, 880, 160, 0, 0, AMP_MEDIUM, 0}};

/// Число тонов в таблице.
template <size_t N>
constexpr uint8_t CountOf(const SoundTone (&)[N])
{
    return (uint8_t)N;
}

}   // namespace

/**
 * \brief  Обработчик прерывания Timer1 по совпадению: выдать очередной отсчёт и замерить, сколько
 *         он занял.
 */
ISR(TIMER1_COMPA_vect)
{
    const uint16_t start = TCNT1;   // Счётчик сброшен совпадением: на входе он близок к нулю
    SoundEngine::OnSample();
    SoundEngine::NoteSampleIsr(start);
}

/// Сколько процессора заняли прерывания отсчёта с прошлого сброса: сумма и максимум в тактах
/// Timer1 (по 0,5 мкс) и число отсчётов.
struct IsrMeter
{
    uint32_t sumTicks;    ///< Сумма длительностей, тактов
    uint16_t maxTicks;    ///< Наибольшая длительность, тактов
    uint16_t count;       ///< Число отсчётов
};

static IsrMeter& TheIsrMeter()
{
    static IsrMeter meter = {0U, 0U, 0U};
    return meter;
}

/**
 * \brief  Запомнить длительность прерывания отсчёта.
 *
 * Timer1 считает до TIMER_TICKS − 1 за период отсчёта; если прерывание длиннее остатка периода,
 * счётчик успевает перевернуться один раз.
 *
 * \param  start  TCNT1 на входе в прерывание.
 */
void SoundEngine::NoteSampleIsr(uint16_t start)
{
    const uint16_t now = TCNT1;
    const uint16_t ticks = (start <= now) ? (uint16_t)(now - start) : (uint16_t)(now + TIMER_TICKS - start);
    IsrMeter& meter = TheIsrMeter();
    meter.sumTicks += ticks;
    ++meter.count;
    if (meter.maxTicks < ticks)
    {
        meter.maxTicks = ticks;
    }
}

/**
 * \brief  Статистика длительности прерываний отсчёта с прошлого вызова; после вызова счёт заново.
 */
IsrStats SoundEngine::TakeSampleIsrStats()
{
    IsrMeter& meter = TheIsrMeter();
    IsrStats stats;
    stats.count = meter.count;
    stats.maxUs = (uint16_t)((meter.maxTicks + ISR_TICKS_PER_US - 1U) / ISR_TICKS_PER_US);
    stats.averageUs = (0U == meter.count) ? 0U
        : (uint16_t)(((meter.sumTicks / meter.count) + ISR_TICKS_PER_US - 1U) / ISR_TICKS_PER_US);
    meter.sumTicks = 0U;
    meter.maxTicks = 0U;
    meter.count = 0U;
    return stats;
}

/**
 * \brief  Единственный экземпляр движка.
 */
SoundEngine& SoundEngine::Instance()
{
    static SoundEngine engine;   // К нему обращается прерывание таймера
    return engine;
}

SoundEngine::SoundEngine()
    : synth(), speech(), param(), pwmPin(0), effectVolume(0), voiceVolume(0), running(false)
{
}

/**
 * \brief  Настроить вывод и таймеры; движок молчит, пока его не попросят.
 */
void SoundEngine::Begin(uint8_t pin, uint16_t fxVolume, uint16_t voiceVol)
{
    pwmPin = pin;
    effectVolume = fxVolume;
    voiceVolume = voiceVol;
    pinMode(pwmPin, OUTPUT);
    digitalWrite(pwmPin, LOW);

    // Timer1: сброс по совпадению с OCR1A, делитель 8 — 8000 прерываний в секунду
    TCCR1A = 0;
    TCCR1B = (uint8_t)(_BV(WGM12) | _BV(CS11));
    OCR1A = (uint16_t)(TIMER_TICKS - 1U);
    TCNT1 = 0;
    TIFR1 = _BV(OCF1A);

    // Timer2: быстрый ШИМ до 255, делитель 1 — 62,5 кГц; выход OC2B пока отключён
    TCCR2A = (uint8_t)(_BV(WGM20) | _BV(WGM21));
    TCCR2B = _BV(CS20);
    OCR2B = PWM_CENTER;
    running = true;
}

/**
 * \brief  Запустить эффект.
 *
 * \param  effect  Эффект.
 */
void SoundEngine::Play(Effect effect)
{
    SoundEngine& engine = Instance();
    if (!engine.running)
    {
        return;
    }
    const SoundTone* table;
    uint8_t count;
    switch (effect)
    {
        case Effect::Clack:
            table = CLACK;
            count = CountOf(CLACK);
            break;

        case Effect::Ding:
            table = DING;
            count = CountOf(DING);
            break;

        case Effect::Siren:
            table = SIREN;
            count = CountOf(SIREN);
            break;

        case Effect::Warn:
            table = WARN;
            count = CountOf(WARN);
            break;

        case Effect::PauseOn:
            table = PAUSE_ON;
            count = CountOf(PAUSE_ON);
            break;

        case Effect::PauseOff:
            table = PAUSE_OFF;
            count = CountOf(PAUSE_OFF);
            break;

        case Effect::FreeArmOn:
            table = FREE_ARM_ON;
            count = CountOf(FREE_ARM_ON);
            break;

        case Effect::FreeArmOk:
            table = FREE_ARM_OK;
            count = CountOf(FREE_ARM_OK);
            break;

        default:
            return;
    }
    engine.StartEffect(table, count, true);
}

/**
 * \brief  Короткий тон заданной высоты.
 *
 * \param  freqHz  Частота, Гц.
 */
void SoundEngine::PlayBlip(uint16_t freqHz)
{
    SoundEngine& engine = Instance();
    if (!engine.running || (0 == freqHz))
    {
        return;
    }
    engine.param.fromHz = freqHz;
    engine.param.toHz = freqHz;
    engine.param.durationMs = 90;
    engine.param.gapMs = 0;
    engine.param.repeats = 0;
    engine.param.amplitude = AMP_MEDIUM;
    engine.param.noise = 0;
    engine.StartEffect(&engine.param, 1, false);
}

/**
 * \brief  Глиссандо: частота скользит от начала к концу.
 *
 * \param  fromHz      Частота в начале, Гц.
 * \param  toHz        Частота в конце, Гц.
 * \param  durationMs  Длительность, мс, не больше 8000.
 */
void SoundEngine::PlayGlide(uint16_t fromHz, uint16_t toHz, uint16_t durationMs)
{
    SoundEngine& engine = Instance();
    if (!engine.running || (0 == fromHz) || (0 == durationMs))
    {
        return;
    }
    engine.param.fromHz = fromHz;
    engine.param.toHz = (0 == toHz) ? fromHz : toHz;
    engine.param.durationMs = durationMs;
    engine.param.gapMs = 0;
    engine.param.repeats = 0;
    engine.param.amplitude = AMP_MEDIUM;
    engine.param.noise = 0;
    engine.StartEffect(&engine.param, 1, false);
}

/**
 * \brief  Произнести фразу из флеша.
 *
 * \param  phrase  Фраза.
 */
void SoundEngine::Say(Phrase phrase)
{
    SoundEngine& engine = Instance();
    if (!engine.running || (Phrase::Count <= phrase))
    {
        return;
    }
    const VoicePhrase* info = &VOICE_PHRASES[(uint8_t)phrase];
    uint8_t* data;
    memcpy_P(&data, &info->data, sizeof(data));   // Указатель во флеше: читать по байтам
    const uint16_t lengthLow = (uint16_t)pgm_read_byte(&data[0]);
    const uint16_t lengthHigh = (uint16_t)pgm_read_byte(&data[1]);
    const uint16_t samples = (uint16_t)(lengthLow | (uint16_t)(lengthHigh << 8));
    noInterrupts();
    engine.speech.data = data;
    engine.speech.samples = samples;
    engine.speech.count = 0;
    engine.speech.acc = 0;
    engine.speech.predictor = 0;
    engine.speech.prev = 0;
    engine.speech.cur = 0;
    engine.speech.index = 0;
    engine.speech.active = (0 < samples);
    if (engine.speech.active)
    {
        engine.OutputOn();
    }
    interrupts();
}

/**
 * \brief  Плавно остановить эффект.
 */
void SoundEngine::StopEffect()
{
    SoundEngine& engine = Instance();
    noInterrupts();
    engine.synth.fading = engine.synth.active;
    interrupts();
}

/**
 * \brief  Запустить эффект.
 *
 * \param  tones    Таблица тонов.
 * \param  count    Число тонов в таблице.
 * \param  inFlash  Таблица лежит во флеше.
 */
void SoundEngine::StartEffect(const SoundTone* tones, uint8_t count, bool inFlash)
{
    noInterrupts();
    synth.tones = tones;
    synth.count = count;
    synth.index = 0;
    synth.loopStart = NO_LOOP;
    synth.repeatsLeft = 0;
    synth.fade = 255;
    synth.fading = false;
    synth.active = true;
    synth.inFlash = inFlash;
    LoadTone();
    OutputOn();
    interrupts();
}

/**
 * \brief  Прочитать тон synth->index из таблицы и подготовить его. Тон с нулевой частотой —
 *         граница повтора: за ней эффект начинается с тона, который идёт после границы.
 */
void SoundEngine::LoadTone()
{
    SoundTone raw;
    do
    {
        if (synth.inFlash)
        {
            memcpy_P(&raw, &synth.tones[synth.index], sizeof(raw));
        }
        else
        {
            raw = synth.tones[synth.index];
        }
        if (0 == raw.fromHz)
        {
            if (NO_LOOP == synth.loopStart)
            {
                synth.loopStart = (uint8_t)(synth.index + 1U);
                if (synth.count <= synth.loopStart)
                {
                    synth.loopStart = 0;   // За границей ничего нет: повторять всё
                }
            }
            synth.index = synth.loopStart;
        }
    } while (0 == raw.fromHz);
    synth.tone = raw;
    synth.repeatsLeft = raw.repeats;
    ApplyTone();
}

/**
 * \brief  Пересчитать параметры текущего тона synth->tone: громкость, фазу и длины.
 */
void SoundEngine::ApplyTone()
{
    const SoundTone& tone = synth.tone;
    const uint32_t length = (uint32_t)tone.durationMs * SAMPLES_PER_MS;
    const int32_t incEnd = (int32_t)((uint32_t)tone.toHz * INC_PER_HZ);
    synth.amp = (uint8_t)(((uint16_t)tone.amplitude * effectVolume) >> 8);
    synth.incQ8 = (uint32_t)tone.fromHz * INC_PER_HZ;
    synth.slopeQ8 = (0 < length) ? (int32_t)((incEnd - (int32_t)synth.incQ8) / (int32_t)length) : 0;
    synth.toneSamples = (uint16_t)length;
    synth.gapSamples = (uint16_t)((uint32_t)tone.gapMs * SAMPLES_PER_MS);
    synth.elapsed = 0;
    synth.inGap = false;
}

/**
 * \brief  Тон и пауза закончились: повторить тон, взять следующий или остановиться.
 */
void SoundEngine::NextTone()
{
    if (0 < synth.repeatsLeft)
    {
        synth.repeatsLeft = (uint8_t)(synth.repeatsLeft - 1U);
        ApplyTone();
        return;
    }
    synth.index = (uint8_t)(synth.index + 1U);
    if (synth.count <= synth.index)
    {
        if (NO_LOOP == synth.loopStart)
        {
            synth.active = false;
            return;
        }
        synth.index = synth.loopStart;   // Таблица кончилась, а повтор есть: снова с его начала
    }
    LoadTone();
}

/**
 * \brief  Один отсчёт синтезатора.
 *
 * \return Отсчёт, -127..127.
 */
int8_t SoundEngine::SynthSample()
{
    if (!synth.active)
    {
        return 0;
    }
    int16_t value = 0;
    if (!synth.inGap)
    {
        if (0 != synth.tone.noise)
        {
            // Линейный конгруэнтный генератор: одно умножение 8×8, значения равномерны по всей шкале
            synth.noise = (uint8_t)(synth.noise * NOISE_MUL + NOISE_ADD);
            value = (int16_t)(int8_t)synth.noise;
        }
        else
        {
            synth.phase = (uint16_t)(synth.phase + (uint16_t)(synth.incQ8 >> 8));
            synth.incQ8 = (uint32_t)((int32_t)synth.incQ8 + synth.slopeQ8);
            value = (int16_t)(int8_t)pgm_read_byte(&SINE[synth.phase >> 8]);
        }

        // Плавный вход и выход, чтобы тон не щёлкал на краях
        uint16_t edge = synth.elapsed;
        const uint16_t remaining = (uint16_t)(synth.toneSamples - edge);
        if (remaining < edge)
        {
            edge = remaining;
        }
        uint16_t amp = synth.amp;
        if (FADE_SAMPLES > edge)
        {
            amp = (uint16_t)((amp * edge) / FADE_SAMPLES);
        }
        // Оба множителя влезают в 16 бит, произведение — тоже: умножение короткое
        value = (int16_t)((value * (int16_t)amp) >> 8);
    }

    if (synth.fading)
    {
        if (FADE_STEP >= synth.fade)
        {
            synth.active = false;
            synth.fade = 0;
            return 0;
        }
        synth.fade = (uint8_t)(synth.fade - FADE_STEP);
        value = (int16_t)((value * (int16_t)synth.fade) >> 8);
    }

    synth.elapsed = (uint16_t)(synth.elapsed + 1U);
    if (synth.inGap)
    {
        if (synth.gapSamples <= synth.elapsed)
        {
            NextTone();
        }
    }
    else if (synth.toneSamples <= synth.elapsed)
    {
        if (0 < synth.gapSamples)
        {
            synth.inGap = true;
            synth.elapsed = 0;
        }
        else
        {
            NextTone();
        }
    }
    return (int8_t)value;
}

/**
 * \brief  Декодировать очередной отсчёт фразы.
 *
 * \return Отсчёт, -32768..32767.
 */
int16_t SoundEngine::DecodeSample()
{
    const uint8_t byte = pgm_read_byte(&speech.data[2U + (speech.count >> 1)]);
    const uint8_t nibble = (0 != (speech.count & 1U)) ? (uint8_t)(byte >> 4) : (uint8_t)(byte & 0x0FU);
    speech.count = (uint16_t)(speech.count + 1U);
    return Adpcm::Decode(nibble, speech.predictor, speech.index);
}

/**
 * \brief  Один отсчёт фразы, доведённый интерполяцией до частоты движка.
 *
 * \return Отсчёт, -127..127.
 */
int8_t SoundEngine::SpeechSample()
{
    if (!speech.active)
    {
        return 0;
    }
    speech.acc = (uint16_t)(speech.acc + VOICE_STEP);
    while (0x8000U <= speech.acc)
    {
        speech.acc = (uint16_t)(speech.acc - 0x8000U);
        speech.prev = speech.cur;
        if (speech.samples <= speech.count)
        {
            speech.active = false;
            return 0;
        }
        speech.cur = DecodeSample();
    }
    // Разность соседних отсчётов не больше шага декодера, то есть влезает в 16 бит. Умножение на
    // дробь идёт по байтам: два коротких умножения вместо одного 32-битного, результат тот же
    const int16_t diff = (int16_t)(speech.cur - speech.prev);
    const int16_t frac = (int16_t)(speech.acc >> 7);
    const int16_t scaled = (int16_t)((int16_t)(int8_t)(diff >> 8) * frac)
        + (int16_t)((uint16_t)((uint16_t)(uint8_t)diff * (uint16_t)frac) >> 8);
    const int16_t sample = (int16_t)(speech.prev + scaled);

    // Фраза записана 16-битными отсчётами, выход — 8-битный: берётся старший байт
    return (int8_t)(sample >> 8);
}

/**
 * \brief  Включить выход ШИМ и прерывания отсчётов. Вызывать с выключенными прерываниями.
 */
void SoundEngine::OutputOn()
{
    TCCR2A = (uint8_t)(TCCR2A | _BV(COM2B1));
    TIMSK1 = (uint8_t)(TIMSK1 | _BV(OCIE1A));
}

/**
 * \brief  Выключить выход ШИМ и прерывания отсчётов: транзистор закрыт, ток не идёт.
 */
void SoundEngine::OutputOff()
{
    TCCR2A = (uint8_t)(TCCR2A & (uint8_t)~_BV(COM2B1));
    OCR2B = PWM_CENTER;
    TIMSK1 = (uint8_t)(TIMSK1 & (uint8_t)~_BV(OCIE1A));
}

/**
 * \brief  Следующий отсчёт: смешать голос и эффект, выдать в ШИМ. Когда звук кончился —
 *         выключить выход.
 */
void SoundEngine::OnSample()
{
    SoundEngine& engine = Instance();
    if (!engine.running)
    {
        return;
    }
    // Произведение отсчёта на громкость не длиннее 127 × 256: умножение 16-битное
    const int16_t voice = (int16_t)(((int16_t)engine.SpeechSample() * (int16_t)engine.voiceVolume) >> 8);
    const int16_t effect = engine.SynthSample();
    if (!engine.speech.active && !engine.synth.active)
    {
        engine.OutputOff();
        return;
    }
    int16_t sum = (int16_t)(voice + effect);
    if ((0 != voice) && (0 != effect))
    {
        sum = (int16_t)(sum / 2);
    }
    if (127 < sum)
    {
        sum = 127;
    }
    else if (-127 > sum)
    {
        sum = -127;
    }
    OCR2B = (uint8_t)(sum + PWM_CENTER);
}
