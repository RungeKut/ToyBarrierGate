// Симуляция кнопки, режимов и звука: виртуальное время, сценарий нажатий, разбор журнала
// обмоток и отсчётов ШИМ. Запуск: test_modes <auto|manual|game|sound>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "Arduino.h"
#include "Adpcm.h"
#include SKETCH_PATH

#ifndef VOICE_BUILD_DIR
#define VOICE_BUILD_DIR ""
#endif

namespace
{

constexpr uint32_t LOOP_US = 60;          // Время одного прохода loop()
constexpr uint32_t AUDIO_US = 125;        // Период отсчётов звука, мкс
constexpr uint32_t COILS = 0x1E;          // Те же биты, что COILS_MASK в скетче
constexpr double CLICK_DELAY_S = 0.46;    // От нажатия до события «клик»: дребезг, отпускание, пауза серии
constexpr double DOUBLE_DELAY_S = 0.66;   // То же для двойного клика
constexpr double HOLD_DELAY_S = 2.03;     // От нажатия до события «удержание»
constexpr double TOL_S = 0.06;            // Допуск на время событий
constexpr double PRESS_DELAY_S = 0.03;    // От нажатия до события после дребезга
constexpr double STEPS = HALF_STEPS_PER_MOVE;   // Полушагов в одном ходе

struct Event { uint32_t timeUs; uint8_t coils; };
struct Line { uint32_t timeUs; std::string text; };
struct ButtonChange { uint32_t timeUs; bool down; };

std::vector<Event> g_events;
std::vector<Line> g_lines;
std::vector<ButtonChange> g_script;
std::vector<AudioSample> g_samples;
size_t g_nextPress = 0;
int g_failed = 0;
int g_passed = 0;
uint32_t g_nowUs = 0;

#define CHECK(cond, ...)                       \
    do                                         \
    {                                          \
        if (cond)                              \
        {                                      \
            ++g_passed;                        \
        }                                      \
        else                                   \
        {                                      \
            ++g_failed;                        \
            std::printf("FAIL: " __VA_ARGS__); \
            std::printf("\n");                 \
        }                                      \
    } while (0)

/// Секунды от микросекунд.
double Sec(uint32_t us)
{
    return (double)us / 1.0e6;
}

/// Строки журнала о состояниях: без строк со временем loop().
std::vector<Line> StateLines()
{
    std::vector<Line> lines;
    for (size_t i = 0; i < g_lines.size(); ++i)
    {
        // Длина сравнения — длина образца: иначе compare учтёт и разницу длин строк
        if (0 != g_lines[i].text.compare(0, 11, "   loop max"))
        {
            lines.push_back(g_lines[i]);
        }
    }
    return lines;
}

bool EndsWith(const std::string& line, const char* text)
{
    const size_t n = std::strlen(text);
    return (line.size() >= n) && (0 == std::strcmp(line.c_str() + line.size() - n, text));
}

/// Строка журнала — сообщение о состоянии с таким текстом: «10000 ms: down».
bool IsStateLine(const std::string& line, const char* text)
{
    return EndsWith(line, (std::string(" ms: ") + text).c_str());
}

/// Время первого сообщения журнала об этом состоянии не раньше afterS; -1, если нет.
double LogTime(const char* text, double afterS = -1.0)
{
    const std::vector<Line> lines = StateLines();
    for (size_t i = 0; i < lines.size(); ++i)
    {
        if ((afterS <= Sec(lines[i].timeUs)) && IsStateLine(lines[i].text, text))
        {
            return Sec(lines[i].timeUs);
        }
    }
    return -1.0;
}

/// Время первого сообщения журнала об этом состоянии раньше beforeS; -1, если нет.
double LogTimeBefore(const char* text, double beforeS)
{
    const std::vector<Line> lines = StateLines();
    for (size_t i = 0; i < lines.size(); ++i)
    {
        if ((beforeS > Sec(lines[i].timeUs)) && IsStateLine(lines[i].text, text))
        {
            return Sec(lines[i].timeUs);
        }
    }
    return -1.0;
}

bool HasLog(const char* text)
{
    return 0.0 <= LogTime(text);
}

/// Событие — шаг мотора, а не подача или снятие обмоток.
bool IsStep(size_t i)
{
    return (0 < i) && (0 != g_events[i].coils) && (0 != g_events[i - 1].coils);
}

size_t CountSteps(double fromS, double toS)
{
    size_t count = 0;
    for (size_t i = 1; i < g_events.size(); ++i)
    {
        const double t = Sec(g_events[i].timeUs);
        if ((fromS < t) && (toS >= t) && IsStep(i))
        {
            ++count;
        }
    }
    return count;
}

/// Время последнего события обмоток; -1, если событий нет.
double LastEventTime()
{
    return g_events.empty() ? -1.0 : Sec(g_events.back().timeUs);
}

/// Состояние обмоток в последнем событии.
uint8_t LastCoils()
{
    return g_events.empty() ? 0xFF : g_events.back().coils;
}

/// Проверить, что событие наступило в ожидаемое время.
void At(const char* scenario, const char* what, double actual, double expected)
{
    if (std::fabs(actual - expected) <= TOL_S)
    {
        ++g_passed;
    }
    else
    {
        ++g_failed;
        std::printf("FAIL: %s: %s — %.3f с, ждём %.3f с\n", scenario, what, actual, expected);
    }
}

/// Проверить число шагов между двумя моментами.
void StepsAt(const char* scenario, const char* what, double fromS, double toS, double expected)
{
    const double count = (double)CountSteps(fromS, toS);
    if (std::fabs(count - expected) < 0.5)
    {
        ++g_passed;
    }
    else
    {
        ++g_failed;
        std::printf("FAIL: %s: %s — %.0f шагов, ждём %.0f\n", scenario, what, count, expected);
    }
}

void Press(double atS, double durationS)
{
    g_script.push_back(ButtonChange{(uint32_t)(atS * 1.0e6), true});
    g_script.push_back(ButtonChange{(uint32_t)((atS + durationS) * 1.0e6), false});
}

void Click(double atS)
{
    Press(atS, 0.08);
}

void Clicks(size_t count, double atS)
{
    for (size_t i = 0; i < count; ++i)
    {
        Press(atS + 0.2 * (double)i, 0.08);
    }
}

/// Прогнать скетч: каждый проход loop() и каждый отсчёт звука по сценарию нажатий.
void Run(double endS)
{
    setup();
    uint32_t nextAudioUs = 0;
    for (g_nowUs = 0; g_nowUs < (uint32_t)(endS * 1.0e6); g_nowUs += LOOP_US)
    {
        while ((g_nextPress < g_script.size()) && (g_script[g_nextPress].timeUs <= g_nowUs))
        {
            SimSetButton(g_script[g_nextPress].down);
            ++g_nextPress;
        }
        if (nextAudioUs <= g_nowUs)
        {
            SimAudioTick(g_nowUs);
            nextAudioUs += AUDIO_US;
            const std::vector<AudioSample> taken = SimAudioTake();
            g_samples.insert(g_samples.end(), taken.begin(), taken.end());
        }
        loop();
    }
}

void PrintLog()
{
    const std::vector<Line> lines = StateLines();
    for (size_t i = 0; i < lines.size(); ++i)
    {
        std::printf("    %8.3f с  %s\n", Sec(lines[i].timeUs), lines[i].text.c_str());
    }
}

// --- Звук ---

std::vector<AudioSample> SamplesIn(double fromS, double toS)
{
    std::vector<AudioSample> found;
    for (size_t i = 0; i < g_samples.size(); ++i)
    {
        const double t = Sec(g_samples[i].timeUs);
        if ((fromS <= t) && (t <= toS))
        {
            found.push_back(g_samples[i]);
        }
    }
    return found;
}

/// Выход включён весь интервал.
bool AudioActiveBetween(double fromS, double toS)
{
    const std::vector<AudioSample> found = SamplesIn(fromS, toS);
    if (found.size() < 10)
    {
        return false;
    }
    for (size_t i = 0; i < found.size(); ++i)
    {
        if (0 > found[i].duty)
        {
            return false;
        }
    }
    return true;
}

/// Выход выключен весь интервал: в динамик не идёт ничего.
bool AudioOffBetween(double fromS, double toS)
{
    const std::vector<AudioSample> found = SamplesIn(fromS, toS);
    if (found.empty())
    {
        return false;
    }
    for (size_t i = 0; i < found.size(); ++i)
    {
        if (0 <= found[i].duty)
        {
            return false;
        }
    }
    return true;
}

/// Тихо весь интервал: выход либо выключен, либо стоит на середине шкалы. Так звучат паузы
/// внутри эффекта — между щелчками «клац», между витками сирены.
bool AudioSilentBetween(double fromS, double toS)
{
    const std::vector<AudioSample> found = SamplesIn(fromS, toS);
    if (found.size() < 10)
    {
        return false;
    }
    for (size_t i = 0; i < found.size(); ++i)
    {
        if ((0 <= found[i].duty) && (1 < std::abs((int)found[i].duty - 128)))
        {
            return false;
        }
    }
    return true;
}

/// Напечатать интервалы включённого выхода звука, слив разрывы короче 2 мс: что и когда звучало.
void PrintAudio()
{
    std::printf("    звук:");
    double startS = -1.0;
    double lastOnS = -1.0;
    for (size_t i = 0; i < g_samples.size(); ++i)
    {
        if (0 <= g_samples[i].duty)
        {
            const double t = Sec(g_samples[i].timeUs);
            if (0.002 < (t - lastOnS))
            {
                if (0.0 <= startS)
                {
                    std::printf(" %.2f-%.2f", startS, lastOnS);
                }
                startS = t;
            }
            lastOnS = t;
        }
    }
    if (0.0 <= startS)
    {
        std::printf(" %.2f-%.2f", startS, lastOnS);
    }
    std::printf("\n");
}

/// Наибольшее отклонение скважности от тишины.
int PeakAmp(double fromS, double toS)
{
    int peak = 0;
    const std::vector<AudioSample> found = SamplesIn(fromS, toS);
    for (size_t i = 0; i < found.size(); ++i)
    {
        if (0 <= found[i].duty)
        {
            const int dev = (int)found[i].duty - 128;
            if (std::abs(dev) > peak)
            {
                peak = std::abs(dev);
            }
        }
    }
    return peak;
}

/// Частота по переходам через тишину, Гц; 0 — сигнала нет.
double EstimateFreqHz(double fromS, double toS)
{
    int crossings = 0;
    int prevSign = 0;
    double first = -1.0;
    double last = -1.0;
    const std::vector<AudioSample> found = SamplesIn(fromS, toS);
    for (size_t i = 0; i < found.size(); ++i)
    {
        const int sign = (129 < found[i].duty) ? 1 : ((127 > found[i].duty) ? -1 : 0);
        if (0 == sign)
        {
            continue;
        }
        if ((0 != prevSign) && (sign != prevSign))
        {
            ++crossings;
            if (0.0 > first)
            {
                first = Sec(found[i].timeUs);
            }
            last = Sec(found[i].timeUs);
        }
        prevSign = sign;
    }
    return (2 < crossings) ? ((double)(crossings - 1) / (2.0 * (last - first))) : 0.0;
}

/// Проверить частоту сигнала в интервале.
void FreqAt(const char* scenario, const char* what, double fromS, double toS, double lowHz,
            double highHz)
{
    const double hz = EstimateFreqHz(fromS, toS);
    if ((lowHz < hz) && (highHz > hz))
    {
        ++g_passed;
    }
    else
    {
        ++g_failed;
        std::printf("FAIL: %s: %s — %.0f Гц, ждём от %.0f до %.0f\n", scenario, what, hz, lowHz, highHz);
    }
}

/// Индекс первого отсчёта с временем не меньше заданного.
size_t SampleIndexAt(double atS)
{
    const uint32_t atUs = (uint32_t)(atS * 1.0e6 + 0.5);
    size_t low = 0;
    size_t high = g_samples.size();
    while (low < high)
    {
        const size_t mid = low + ((high - low) / 2U);
        if (atUs <= g_samples[mid].timeUs)
        {
            high = mid;
        }
        else
        {
            low = mid + 1U;
        }
    }
    return low;
}

std::vector<uint8_t> ReadBytes(const std::string& path)
{
    std::vector<uint8_t> bytes;
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (NULL == file)
    {
        return bytes;
    }
    uint8_t buffer[4096];
    size_t got = 0;
    while (0 < (got = std::fread(buffer, 1, sizeof(buffer), file)))
    {
        bytes.insert(bytes.end(), buffer, buffer + got);
    }
    std::fclose(file);
    return bytes;
}

/// Ключи фраз из keys.txt — в том же порядке, что VOICE_PHRASES во флеше.
std::vector<std::string> PhraseKeys()
{
    std::vector<std::string> keys;
    const std::vector<uint8_t> list = ReadBytes(std::string(VOICE_BUILD_DIR) + "/keys.txt");
    std::string key;
    for (size_t i = 0; i < list.size(); ++i)
    {
        if ('\n' == (char)list[i])
        {
            if (!key.empty())
            {
                keys.push_back(key);
            }
            key.clear();
        }
        else if ('\r' != (char)list[i])
        {
            key += (char)list[i];
        }
    }
    if (!key.empty())
    {
        keys.push_back(key);
    }
    return keys;
}

std::string SamplePath(Phrase phrase)
{
    const std::vector<std::string> keys = PhraseKeys();
    const std::string key = (keys.size() > (size_t)phrase) ? keys[(size_t)phrase] : "";
    return std::string(VOICE_BUILD_DIR) + "/" + key + ".pcm";
}

/// Число отсчётов фразы.
uint16_t PhraseSamples(Phrase phrase)
{
    const VoicePhrase& info = VOICE_PHRASES[(size_t)phrase];
    return (uint16_t)(info.data[0] | ((uint16_t)info.data[1] << 8));
}

/// Длительность фразы, с.
double PhraseSeconds(Phrase phrase)
{
    return (double)PhraseSamples(phrase) / (double)VOICE_RATE_HZ;
}

/// Декодер прошивки должен читать фразы байт в байт как кодировщик на компьютере.
void CheckDecoder()
{
    const std::vector<std::string> keys = PhraseKeys();
    if (keys.empty())
    {
        std::printf("  декодер: нет образцов в %s — проверка пропущена\n", VOICE_BUILD_DIR);
        return;
    }
    for (size_t k = 0; k < keys.size(); ++k)
    {
        if ((size_t)Phrase::Count <= k)
        {
            CHECK(false, "декодер: фраза %s есть в образцах, но не во флеше", keys[k].c_str());
            break;
        }
        const VoicePhrase& info = VOICE_PHRASES[k];
        const uint8_t* data = info.data;
        const uint16_t samples = (uint16_t)(data[0] | ((uint16_t)data[1] << 8));
        const std::string base = std::string(VOICE_BUILD_DIR) + "/" + keys[k];
        const std::vector<uint8_t> adpcm = ReadBytes(base + ".adpcm");
        const std::vector<uint8_t> pcm = ReadBytes(base + ".pcm");
        const bool sameData = (info.size == adpcm.size() + 2)
            && (0 == std::memcmp(data + 2, adpcm.data(), adpcm.size()))
            && (pcm.size() == ((size_t)samples * 2U));
        CHECK(sameData, "декодер: фраза %s — флеш %u байт, образцы %zu и %zu, отсчётов %u", keys[k].c_str(),
              (unsigned)info.size, adpcm.size(), pcm.size(), (unsigned)samples);
        if (!sameData)
        {
            continue;
        }

        // Расшифровка прошивкой — против того, что выдал кодировщик
        int16_t predictor = 0;
        uint8_t index = 0;
        size_t bad = 0;
        for (size_t n = 0; samples > n; ++n)
        {
            const uint8_t byte = data[2 + (n >> 1)];
            const uint8_t nibble = (0 != (n & 1U)) ? (uint8_t)(byte >> 4) : (uint8_t)(byte & 0x0FU);
            const int16_t got = Adpcm::Decode(nibble, predictor, index);
            const int16_t want = (int16_t)((uint16_t)pcm[2 * n] | ((uint16_t)pcm[2 * n + 1] << 8));
            if (got != want)
            {
                ++bad;
            }
        }
        CHECK(0 == bad, "декодер: фраза %s — расхождений %zu из %u", keys[k].c_str(), bad, (unsigned)samples);
        std::printf("  декодер: %-13s %5u отсчётов — совпало\n", keys[k].c_str(), (unsigned)samples);
    }
    CHECK((size_t)Phrase::Count == keys.size(), "декодер: фраз во флеше %u, в образцах %zu",
          (unsigned)Phrase::Count, keys.size());
}

/**
 * \brief  Доля отсчётов фразы, выданных в ШИМ в точности как в образце.
 *
 * \param  phrase   Фраза.
 * \param  startS   Момент, когда прошивка её произнесла, с.
 * \param  checked  Число сравнённых отсчётов.
 * \return Доля точных совпадений, 0..1; -1, если образца нет.
 */
double VoiceMatch(Phrase phrase, double startS, size_t* checked)
{
    *checked = 0;
    const std::vector<uint8_t> pcm = ReadBytes(SamplePath(phrase));
    const uint16_t samples = PhraseSamples(phrase);
    if ((pcm.size() != ((size_t)samples * 2U)) || (10U > samples) || (0.0 > startS))
    {
        return -1.0;
    }

    // Выход включается в тот же проход loop(), что произнёс фразу: первый включённый отсчёт — её начало
    const double fromS = (0.02 > startS) ? 0.0 : (startS - 0.02);
    size_t first = SampleIndexAt(fromS);
    while ((g_samples.size() > first) && (0 > g_samples[first].duty))
    {
        ++first;
    }

    // Отсчёт k на выходе — позиция 0,75k − 1,25 отсчёта фразы. В целый отсчёт m фразы движок попадает
    // без интерполяции при k = (4m + 5) / 3, то есть при m = 1, 4, 7, ... Сравнение идёт с десятого:
    // на первых может лежать остаток ещё не замолкшего эффекта.
    size_t same = 0;
    for (size_t m = 10; samples > m; m += 3)
    {
        const size_t k = (4U * m + 5U) / 3U;
        if (g_samples.size() <= (first + k))
        {
            break;
        }
        const int16_t want16 = (int16_t)((uint16_t)pcm[2 * m] | ((uint16_t)pcm[2 * m + 1] << 8));
        const int want = 128 + (want16 >> 8);   // Так же считает SpeechSample(): старший байт
        ++*checked;
        if (want == (int)g_samples[first + k].duty)
        {
            ++same;
        }
    }
    return (0 == *checked) ? -1.0 : ((double)same / (double)*checked);
}

/// Проверить, что фраза на выходе совпадает с образцом.
void VoiceAt(const char* scenario, const char* what, Phrase phrase, double startS)
{
    size_t checked = 0;
    const double match = VoiceMatch(phrase, startS, &checked);
    if (0.99 <= match)
    {
        ++g_passed;
        std::printf("  фраза «%s»: совпало %.1f%% из %zu отсчётов\n", what, match * 100.0, checked);
    }
    else
    {
        ++g_failed;
        std::printf("FAIL: %s: фраза «%s» на выходе совпадает с образцом на %.1f%% из %zu отсчётов\n",
                    scenario, what, (0.0 <= match) ? match * 100.0 : 0.0, checked);
    }
}

/// Записать всё, что прошивка выдала в ШИМ, в WAV 8 кГц 8 бит — послушать, как это звучит.
void WritePreview()
{
    const std::string dir = VOICE_BUILD_DIR;
    if (dir.empty() || g_samples.empty())
    {
        return;
    }
    const uint32_t rate = 1000000U / AUDIO_US;
    const uint32_t dataBytes = (uint32_t)g_samples.size();
    const uint8_t header[] = {0x52, 0x49, 0x46, 0x46, 0, 0, 0, 0, 0x57, 0x41,
                              0x56, 0x45, 0x66, 0x6D, 0x74, 0x20, 16, 0, 0, 0,
                              1, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                              0, 0, 1, 0, 8, 0, 0x64, 0x61, 0x74, 0x61,
                              0, 0, 0, 0};
    std::vector<uint8_t> wav(header, header + sizeof(header));
    const uint32_t riffSize = 36U + dataBytes;
    for (int b = 0; b < 4; ++b)
    {
        wav[4 + b] = (uint8_t)(riffSize >> (8 * b));
        wav[24 + b] = (uint8_t)(rate >> (8 * b));
        wav[28 + b] = (uint8_t)(rate >> (8 * b));
        wav[40 + b] = (uint8_t)(dataBytes >> (8 * b));
    }
    for (size_t i = 0; i < g_samples.size(); ++i)
    {
        wav.push_back((0 > g_samples[i].duty) ? 128 : (uint8_t)g_samples[i].duty);
    }
    const std::string path = dir + "/preview.wav";
    std::FILE* out = std::fopen(path.c_str(), "wb");
    if (NULL == out)
    {
        std::printf("  звук: не открылся %s\n", path.c_str());
        return;
    }
    const size_t written = std::fwrite(wav.data(), 1, wav.size(), out);
    std::fclose(out);
    std::printf("  звук: записан %s — %.1f с того, что пойдёт в динамик\n", path.c_str(),
                (double)dataBytes / (double)rate);
    CHECK(written == wav.size(), "звук: превью записано %zu из %zu байт", written, wav.size());
}

}   // namespace

uint32_t SimMicros() { return g_nowUs; }

PortBProxy PORTB;
volatile uint8_t DDRB = 0;
SerialProxy Serial;

PortBProxy& PortBProxy::operator=(uint8_t v)
{
    if ((v & COILS) != (value & COILS))
    {
        const Event ev = {g_nowUs, (uint8_t)(v & COILS)};
        g_events.push_back(ev);
    }
    value = v;
    return *this;
}

void SerialProxy::print(uint32_t v)
{
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%lu", (unsigned long)v);
    line += buf;
}

void SerialProxy::print(const char* text) { line += text; }

void SerialProxy::println(const char* text)
{
    line += text;
    const Line l = {g_nowUs, line};
    g_lines.push_back(l);
    line.clear();
}

namespace
{

// --- Сценарии ---

/// Автомат: пауза и продолжение, установка стрелы удержанием, скорость, смена режима по клику.
void ScenarioAuto()
{
    const char* name = "автомат";
    Click(7.0);
    Click(20.0);
    Press(45.0, 2.5);
    Clicks(3, 60.0);
    Clicks(2, 80.0);
    Click(90.0);
    Run(101.5);
    PrintLog();
    PrintAudio();

    // Пауза и продолжение: стрела стоит, пока автомат на паузе
    At(name, "пауза", LogTime("pause"), 7.0 + CLICK_DELAY_S);
    CHECK(AudioActiveBetween(7.5, 7.6), "автомат: пауза не озвучена");
    FreqAt(name, "гудки паузы", 7.48, 7.55, 600.0, 720.0);
    StepsAt(name, "шаги на паузе", 7.5, 20.3, 0.0);
    At(name, "продолжение", LogTime("resume"), 20.0 + CLICK_DELAY_S);
    FreqAt(name, "гудок продолжения", 20.48, 20.58, 1250.0, 1400.0);
    At(name, "опускание после продолжения", LogTime("lowering", 20.3), 20.0 + CLICK_DELAY_S);
    StepsAt(name, "шаги опускания", 20.3, 24.7, STEPS);
    At(name, "опущена", LogTime("down", 20.3), 24.0 + CLICK_DELAY_S);
    At(name, "подъём по циклу", LogTime("raising", 40.0), 44.0 + CLICK_DELAY_S);

    // Установка стрелы: удержание снимает обмотки, отпускание запоминает положение
    const double freeS = 45.0 + HOLD_DELAY_S;
    const double setS = 47.5 + PRESS_DELAY_S;
    At(name, "свободный ход", LogTime("free arm"), freeS);
    FreqAt(name, "тон свободного хода", freeS + 0.03, freeS + 0.25, 190.0, 250.0);
    StepsAt(name, "шаги после снятия обмоток", freeS + 0.02, setS + 0.9, 0.0);
    At(name, "стрела установлена", LogTime("arm is down", freeS), setS);
    CHECK(AudioOffBetween(setS + 0.3, setS + 0.9), "автомат: после записи положения должно быть тихо");
    At(name, "подъём после установки", LogTime("raising", freeS), setS + 1.0);
    At(name, "поднята", LogTime("up", freeS), setS + 5.0);

    // Перед записью положения обмотки сняты и больше не тронуты
    double lastBefore = -1.0;
    uint8_t coilsBefore = 0xFF;
    const double setLogS = LogTime("arm is down", freeS);
    for (size_t i = 0; i < g_events.size(); ++i)
    {
        if (Sec(g_events[i].timeUs) < setLogS)
        {
            lastBefore = Sec(g_events[i].timeUs);
            coilsBefore = g_events[i].coils;
        }
    }
    At(name, "обмотки сняты удержанием", lastBefore, freeS);
    CHECK(0 == coilsBefore, "автомат: перед «стрела установлена» обмотки 0x%02X, должно 0", coilsBefore);

    // Скорость: отклик и ход вдвое быстрее
    At(name, "быстрая скорость", LogTime("speed fast"), 60.4 + CLICK_DELAY_S);
    FreqAt(name, "отклик быстрой скорости", 60.89, 60.95, 1450.0, 1700.0);
    At(name, "быстрое опускание", LogTime("lowering", 60.9), 62.5 + PRESS_DELAY_S);
    StepsAt(name, "шаги быстрого опускания", 62.4, 64.6, STEPS);
    At(name, "опущена", LogTime("down", 60.9), 64.5 + PRESS_DELAY_S);

    // Смена режима на опущенной стреле: ждёт команды
    At(name, "режим «по команде»", LogTime("mode on command"), 80.0 + DOUBLE_DELAY_S);
    StepsAt(name, "ждёт команды", 64.6, 90.3, 0.0);
    const double commandS = 90.0 + CLICK_DELAY_S;
    At(name, "подъём по команде", LogTime("raising", 90.3), commandS);
    StepsAt(name, "шаги подъёма по команде", commandS + 0.05, commandS + 1.95, STEPS);
    At(name, "поднята по команде", LogTime("up", 90.3), commandS + 2.0);

    // Звук хода по команде: «клац», сирена до конца хода, «Проезжай!», тишина, «Осторожно!», гудки
    CHECK(AudioActiveBetween(commandS + 0.004, commandS + 0.012), "автомат: нет «клац» перед ходом");
    CHECK(AudioSilentBetween(commandS + 0.03, commandS + 0.06), "автомат: нет паузы между щелчками");
    CHECK(AudioActiveBetween(commandS + 0.2, commandS + 1.8), "автомат: нет сирены на подъёме по команде");
    FreqAt(name, "сирена в начале", commandS + 0.12, commandS + 0.20, 500.0, 760.0);
    FreqAt(name, "сирена в конце", commandS + 0.37, commandS + 0.45, 880.0, 1140.0);
    CHECK(AudioOffBetween(commandS + 3.3, commandS + 5.8), "автомат: после «проезжай» должно быть тихо");
    const double lowerS = 98.0 + CLICK_DELAY_S;
    VoiceAt(name, "Осторожно!", Phrase::Careful, lowerS - (double)(WARN_MS + CAREFUL_MS) / 1000.0);
    FreqAt(name, "гудки перед опусканием", commandS + 7.15, commandS + 7.21, 1350.0, 1650.0);
    At(name, "опускание после гудков", LogTime("lowering", 95.0), lowerS);
    StepsAt(name, "шаги опускания по команде", 98.5, 100.42, STEPS);
    At(name, "опущена по команде", LogTime("down", 95.0), 100.0 + CLICK_DELAY_S);
    CHECK(AudioActiveBetween(98.6, 100.3), "автомат: нет сирены на опускании");
    FreqAt(name, "тон закрытия", 100.48, 100.54, 620.0, 780.0);
    CHECK(AudioOffBetween(100.7, 101.4), "автомат: после опускания должно быть тихо");

    At(name, "последнее событие — снятие на паузе", LastEventTime(), 100.0 + CLICK_DELAY_S);
    CHECK(0 == LastCoils(), "автомат: на паузе обмотки 0x%02X, должно 0", LastCoils());
    CHECK(0 == (PORTB.value & 0x21U), "автомат: чужие биты PORTB испорчены: 0x%02X", PORTB.value);
}

/// Смена режима на ходу, ручной режим и режим «держи».
void ScenarioManual()
{
    const char* name = "ручной";
    Clicks(2, 3.0);
    Clicks(2, 12.0);
    Click(14.0);
    Click(20.0);
    Clicks(2, 26.0);
    Press(28.0, 1.0);
    Press(38.0, 5.0);
    Run(48.0);
    PrintLog();
    PrintAudio();

    // Режим сменился на ходу: подъём доводится до конца, стрела опускается и ждёт
    const double modeS = 3.0 + DOUBLE_DELAY_S;
    At(name, "режим «по команде»", LogTime("mode on command"), modeS);
    VoiceAt(name, "Команда.", Phrase::ModeCommand, modeS);
    At(name, "подъём не развёрнут", LogTimeBefore("lowering", 5.9), -1.0);
    CHECK(AudioOffBetween(6.1, 9.9), "ручной: при возврате вниз для нового режима должно быть тихо");
    At(name, "опущена перед новым режимом", LogTime("lowering", 5.9), 6.0);
    StepsAt(name, "шаги возврата", 6.1, 9.9, STEPS);
    At(name, "готова", LogTime("down"), 10.0);
    At(name, "режим «ручной»", LogTime("mode manual"), 12.0 + DOUBLE_DELAY_S);

    // Ручной режим: клик открывает, клик закрывает
    At(name, "подъём", LogTime("raising", 13.0), 14.0 + CLICK_DELAY_S);
    At(name, "поднята", LogTime("up"), 18.0 + CLICK_DELAY_S);
    FreqAt(name, "«динь» открытия", 18.48, 18.58, 1250.0, 1400.0);
    At(name, "опускание", LogTime("lowering", 19.0), 20.0 + CLICK_DELAY_S);
    At(name, "опущена", LogTime("down", 23.0), 24.0 + CLICK_DELAY_S);
    FreqAt(name, "тон закрытия", 24.48, 24.54, 620.0, 780.0);
    CHECK(AudioOffBetween(24.7, 26.6), "ручной: после закрытия должно быть тихо");

    // «Держи»: открыто, пока кнопка нажата; удержание обмотки не снимает
    At(name, "режим «держи»", LogTime("mode hold"), 26.0 + DOUBLE_DELAY_S);
    const double firstS = 28.0 + PRESS_DELAY_S;
    At(name, "подъём по нажатию", LogTime("raising", 27.0), firstS);
    CHECK(AudioActiveBetween(firstS + 0.1, firstS + 3.9), "ручной: нет глиссандо на подъёме");
    FreqAt(name, "глиссандо в начале", firstS + 0.20, firstS + 0.26, 300.0, 400.0);
    FreqAt(name, "глиссандо в конце", firstS + 3.67, firstS + 3.73, 1300.0, 1500.0);
    At(name, "опускание после короткого нажатия", LogTime("lowering", 31.0), 29.0 + PRESS_DELAY_S + 3.0);
    At(name, "опущена", LogTime("down", 35.0), 29.0 + PRESS_DELAY_S + 7.0);
    CHECK(AudioOffBetween(firstS + 9.0, firstS + 9.9), "ручной: после опускания должно быть тихо");
    At(name, "подъём, пока держат", LogTime("raising", 37.0), 38.0 + PRESS_DELAY_S);
    At(name, "держится нажатой", LogTime("up", 40.0), 42.0 + PRESS_DELAY_S);
    CHECK(AudioActiveBetween(40.1, 41.9), "ручной: удержание оборвало глиссандо");
    CHECK(AudioOffBetween(42.1, 43.0), "ручной: поднятая стрела должна молчать");
    At(name, "опускание после отпускания", LogTime("lowering", 42.5), 43.0 + PRESS_DELAY_S);
    At(name, "опущена после «держи»", LogTime("down", 46.0), 47.0 + PRESS_DELAY_S);
    FreqAt(name, "тон закрытия после «держи»", 47.05, 47.11, 620.0, 780.0);
    CHECK(!HasLog("free arm"), "режим «держи»: удержание не должно снимать обмотки");
    StepsAt(name, "ход по короткому нажатию", 28.1, 32.0, STEPS);
    StepsAt(name, "ход вниз после короткого нажатия", 32.1, 36.0, STEPS);
    StepsAt(name, "ход, пока держат", 38.1, 42.0, STEPS);
    StepsAt(name, "ход вниз после отпускания", 43.1, 47.0, STEPS);
    CHECK(0 == (PORTB.value & 0x21U), "ручной: чужие биты PORTB испорчены: 0x%02X", PORTB.value);
}

/// Игра: открытие по клику, предупреждение и случайные открытия.
void ScenarioGame()
{
    const char* name = "игра";
    Clicks(2, 3.0);
    Clicks(2, 3.7);
    Clicks(2, 4.4);
    Clicks(2, 5.1);
    Click(11.0);
    Run(53.0);
    PrintLog();
    PrintAudio();

    // Четыре смены режима подряд на ходу: действует последняя
    At(name, "режим «игра»", LogTime("mode game"), 5.1 + DOUBLE_DELAY_S);
    At(name, "опущена перед игрой", LogTime("down"), 10.0);
    StepsAt(name, "шаги до игры", 10.1, 11.3, 0.0);
    const double openS = 11.0 + CLICK_DELAY_S;
    At(name, "открыть по клику", LogTime("raising", 10.5), openS);
    StepsAt(name, "подъём", 11.5, 15.4, STEPS);
    const double upS = 15.0 + CLICK_DELAY_S;
    At(name, "открыта", LogTime("up"), upS);
    const double closeS = upS + (double)GAME_OPEN_MS / 1000.0;
    At(name, "опускание через 4 с", LogTime("lowering", 16.0), closeS);
    StepsAt(name, "опускание", closeS + 0.05, closeS + 3.95, STEPS);
    At(name, "закрыта", LogTime("down", 16.0), closeS + 4.0);

    // Звук: сирена до конца хода, «Проезжай!», пауза, «Осторожно!», пауза, гудки
    CHECK(AudioActiveBetween(openS + 0.2, upS - 0.1), "игра: нет сирены на подъёме");
    CHECK(AudioActiveBetween(upS + 0.01, upS + 1.0), "игра: при открытии нет фразы «проезжай»");
    const double carefulS = closeS - (double)(WARN_MS + CAREFUL_MS) / 1000.0;
    const double warnS = closeS - (double)WARN_MS / 1000.0;
    CHECK(AudioOffBetween(upS + 1.3, carefulS - 0.05), "игра: перед «осторожно» должно быть тихо");
    VoiceAt(name, "Осторожно!", Phrase::Careful, carefulS);
    CHECK(AudioOffBetween(carefulS + PhraseSeconds(Phrase::Careful) + 0.1, warnS - 0.05),
          "игра: перед гудками должно быть тихо");
    CHECK(AudioActiveBetween(warnS + 0.05, warnS + 0.15), "игра: нет гудков перед опусканием");
    FreqAt(name, "гудки", warnS + 0.05, warnS + 0.11, 1350.0, 1650.0);

    // Дальше стрела открывается сама в случайный момент
    const double next = LogTime("raising", 24.0);
    CHECK((26.46 <= next) && (38.46 >= next), "игра: случайный подъём на %.3f с, ждём от 26,46 до 38,46",
          next);
    StepsAt(name, "закрыта не случайное время", 23.5, 26.4, 0.0);
    At(name, "закрыта после случайного открытия", LogTime("down", next + 1.0), next + 12.0);
    CHECK(0 == LastCoils(), "игра: на паузе обмотки 0x%02X, должно 0", LastCoils());
}

/// Звук: декодер фраз, голос на выходе ШИМ против образца, эффекты и их частоты.
void ScenarioSound()
{
    const char* name = "звук";
    CheckDecoder();
    Clicks(2, 8.0);
    Click(20.0);
    Run(30.0);
    PrintLog();
    PrintAudio();

    // «Привет!» при включении: выход повторяет образец отсчёт в отсчёт
    const double hello = PhraseSeconds(Phrase::Hello);
    CHECK(AudioActiveBetween(0.01, hello - 0.05), "звук: «привет» не звучит при включении");
    VoiceAt(name, "Привет!", Phrase::Hello, 0.0);
    CHECK(60 <= PeakAmp(0.05, hello - 0.05), "звук: «привет» тихий, размах %d", PeakAmp(0.05, hello - 0.05));
    CHECK(AudioOffBetween(hello + 0.05, 1.9), "звук: после «привет» должно быть тихо");
    std::printf("  «привет»: %.2f с, %u отсчётов, размах %d\n", hello, (unsigned)PhraseSamples(Phrase::Hello),
                PeakAmp(0.05, hello - 0.05));

    // Автомат: только «клац» в начале хода и «динь» наверху
    CHECK(AudioActiveBetween(2.004, 2.012), "звук: нет первого щелчка «клац»");
    CHECK(75 <= PeakAmp(2.0, 2.014), "звук: «клац» тихий, размах %d", PeakAmp(2.0, 2.014));
    CHECK(90 <= PeakAmp(2.08, 2.086), "звук: второй щелчок «клац» тише первого, размах %d",
          PeakAmp(2.08, 2.086));
    CHECK(AudioSilentBetween(2.03, 2.06), "звук: щелчки «клац» слились");
    CHECK(AudioActiveBetween(2.08, 2.086), "звук: нет второго щелчка «клац»");
    CHECK(AudioOffBetween(2.1, 5.9), "звук: в автомате между «клац» и «динь» должно быть тихо");
    FreqAt(name, "«динь»", 6.02, 6.12, 1250.0, 1400.0);
    CHECK(55 <= PeakAmp(6.02, 6.12), "звук: «динь» тихий, размах %d", PeakAmp(6.02, 6.12));
    FreqAt(name, "второй тон «динь»", 6.2, 6.38, 980.0, 1120.0);
    CHECK(AudioOffBetween(6.5, 8.6), "звук: после «динь» должно быть тихо");
    std::printf("  «динь»: %.0f и %.0f Гц, размах %d\n", EstimateFreqHz(6.02, 6.12),
                EstimateFreqHz(6.2, 6.38), PeakAmp(6.02, 6.12));

    // Смена режима голосом
    const double modeS = 8.0 + DOUBLE_DELAY_S;
    const double command = PhraseSeconds(Phrase::ModeCommand);
    At(name, "режим «по команде»", LogTime("mode on command"), modeS);
    CHECK(AudioActiveBetween(modeS + 0.01, modeS + command - 0.05), "звук: не звучит название режима");
    const int voiceAmp = PeakAmp(modeS + 0.1, modeS + command - 0.05);
    CHECK(60 <= voiceAmp, "звук: название режима тихое, размах %d", voiceAmp);
    std::printf("  название режима: %.2f с, размах %d\n", command, voiceAmp);

    // Сирена: «клац», затем подъём тона по кругу до конца хода
    const double moveS = 20.0 + CLICK_DELAY_S;
    At(name, "подъём по команде", LogTime("raising", 19.5), moveS);
    CHECK(AudioActiveBetween(moveS + 0.004, moveS + 0.012), "звук: нет «клац» перед сиреной");
    CHECK(AudioSilentBetween(moveS + 0.03, moveS + 0.06), "звук: нет паузы между щелчками");
    FreqAt(name, "сирена в начале", moveS + 0.12, moveS + 0.20, 500.0, 760.0);
    FreqAt(name, "сирена в конце", moveS + 0.37, moveS + 0.45, 880.0, 1140.0);
    CHECK(AudioActiveBetween(moveS + 0.2, moveS + 3.9), "звук: сирена не звучит весь ход");
    CHECK(25 <= PeakAmp(moveS + 1.3, moveS + 1.4), "звук: сирена тихая, размах %d",
          PeakAmp(moveS + 1.3, moveS + 1.4));
    std::printf("  сирена: %.0f → %.0f Гц, размах %d\n", EstimateFreqHz(moveS + 0.12, moveS + 0.20),
                EstimateFreqHz(moveS + 0.37, moveS + 0.45), PeakAmp(moveS + 1.3, moveS + 1.4));

    // Сирена умолкает вместе с ходом: «Проезжай!», тишина, «Осторожно!»
    const double upS = moveS + 4.0;
    At(name, "поднята", LogTime("up", 23.0), upS);
    CHECK(AudioActiveBetween(upS + 0.01, upS + 1.0), "звук: при открытии нет фразы «проезжай»");
    CHECK(AudioOffBetween(upS + 1.3, upS + 3.7), "звук: после «проезжай» должно быть тихо");
    VoiceAt(name, "Осторожно!", Phrase::Careful, upS + 6.0 - (double)(WARN_MS + CAREFUL_MS) / 1000.0);
    WritePreview();
}

}   // namespace

int main(int argc, char* argv[])
{
    PORTB.value = 0;   // Подтяжка кнопки в заглушке не включается
    const std::string scenario = (1 < argc) ? argv[1] : "";
    if ("auto" == scenario)
    {
        ScenarioAuto();
    }
    else if ("manual" == scenario)
    {
        ScenarioManual();
    }
    else if ("game" == scenario)
    {
        ScenarioGame();
    }
    else if ("sound" == scenario)
    {
        ScenarioSound();
    }
    else
    {
        std::printf("запуск: test_modes <auto|manual|game|sound>\n");
        return 2;
    }
    std::printf("  проверок пройдено %d, провалено %d\n", g_passed, g_failed);
    return (0 == g_failed) ? 0 : 1;
}
