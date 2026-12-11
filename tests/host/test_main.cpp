// Симуляция скетча на ПК: виртуальное время, проверка расписания, числа шагов и плавности хода.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "Arduino.h"
#include SKETCH_PATH

namespace
{

#ifdef SIM_LOOP_US
constexpr uint32_t LOOP_US = SIM_LOOP_US;   // Время одного прохода loop()
#else
constexpr uint32_t LOOP_US = 60;            // Время одного прохода loop() на ATmega328P (оценка сверху)
#endif
constexpr uint32_t MS = 1000U;
constexpr uint32_t COILS = 0x1E;            // Те же биты, что COILS_MASK в скетче
constexpr uint32_t CYCLE_MS = 2U * MOVE_TIME_MS + HOLD_UP_MS + HOLD_DOWN_MS;
constexpr uint32_t EXPECTED_MOVES = 5U;
constexpr uint32_t END_US = (STARTUP_MS + 2U * CYCLE_MS + 2U * MOVE_TIME_MS) * MS;   // Пять ходов и пауза

struct Event { uint32_t timeUs; uint8_t coils; };
struct Line { uint32_t timeUs; std::string text; };

/// Одно движение стрелки от старта до паузы.
struct Move
{
    size_t first = 0;       ///< Индекс первого шага в g_events
    size_t prev = 0;        ///< Индекс события перед первым шагом — фаза, с которой начат ход
    long enable = -1;       ///< Индекс события «обмотки снова под током» или -1
    long release = -1;      ///< Индекс события «обмотки сняты» или -1
    size_t count = 0;       ///< Число шагов
    bool isRaising = false;
};

std::vector<Event> g_events;
std::vector<Line> g_lines;
int g_failed = 0;
int g_passed = 0;
uint32_t g_nowUs = 0;
uint32_t g_writes = 0;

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
            std::printf("  (%s:%d)\n", __FILE__, __LINE__); \
        }                                      \
    } while (0)

/// Момент первого шага хода: профиль даёт 0,5 полушага.
double FirstStepUs()
{
    return 1.0e6 * (double)RAMP_TIME_S * std::cbrt(0.5 / (4.0 / 3.0 * (double)RAMP_STEPS));
}

}   // namespace

uint32_t SimMicros() { return g_nowUs; }

PortBProxy PORTB;
volatile uint8_t DDRB = 0;
SerialProxy Serial;

PortBProxy& PortBProxy::operator=(uint8_t v)
{
    ++g_writes;
    CHECK(0x21U == (uint32_t)(v & 0xE1U), "PORTB: чужие биты тронуты: 0x%02X", v);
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

/// Индекс комбинации в таблице PHASES либо -1.
int PhaseIndex(uint8_t coils)
{
    for (int i = 0; i < 8; ++i)
    {
        if (PHASES[i] == coils)
        {
            return i;
        }
    }
    return -1;
}

int PopCount(uint8_t v)
{
    int n = 0;
    for (; v != 0; v = (uint8_t)(v & (uint8_t)(v - 1U)))
    {
        ++n;
    }
    return n;
}

void PrintIntervalProfile(const Move& move)
{
    std::printf("    интервалы между шагами, мс:");
    for (size_t k = 0; (k <= 6) && (k + 1 < move.count); ++k)
    {
        std::printf(" %.2f", (g_events[move.first + k + 1].timeUs - g_events[move.first + k].timeUs) / 1000.0);
    }
    std::printf(" ... %.2f (середина) ...\n",
        (g_events[move.first + move.count / 2 + 1].timeUs - g_events[move.first + move.count / 2].timeUs) / 1000.0);
}

/// Строки журнала о состояниях: без строк со временем loop().
std::vector<Line> StateLines()
{
    static std::vector<Line> lines;
    static bool built = false;
    if (!built)
    {
        for (size_t i = 0; i < g_lines.size(); ++i)
        {
            // Длина сравнения — длина образца: compare учёл бы и разницу длин строк
            if (0 != g_lines[i].text.compare(0, 11, "   loop max"))
            {
                lines.push_back(g_lines[i]);
            }
        }
        built = true;
    }
    return lines;
}

/// Время начала хода: по строке журнала — той же итерации loop(), что записала moveStartUs;
/// без журнала — по событию «обмотки под током» перед ходом, если оно было.
double StartUsOf(size_t moveIndex, double* tolUs)
{
    if (LOG_TO_SERIAL)
    {
        *tolUs = 0.0;
        return (double)StateLines()[1U + 2U * moveIndex].timeUs;
    }
    // Без журнала начало хода известно по расписанию с точностью до опроса пауз (1 мс)
    *tolUs = (double)MS;
    return (double)(STARTUP_MS + (uint32_t)(moveIndex / 2) * CYCLE_MS
        + ((0 != (moveIndex % 2)) ? (MOVE_TIME_MS + HOLD_UP_MS) : 0U)) * MS;
}

void CheckMove(const Move& move, size_t moveIndex)
{
    double startTolUs = 0.0;
    const double startUs = StartUsOf(moveIndex, &startTolUs);
    const double endUs = startUs + (double)MOVE_TIME_US;
    const uint32_t t0 = g_events[move.first].timeUs;
    const uint32_t t1 = g_events[move.first + move.count - 1].timeUs;

    std::printf("  ход %zu (%s): шагов %zu, первый через %.1f мс, последний за %.1f мс до конца хода%s\n",
        moveIndex, move.isRaising ? "вверх" : "вниз", move.count, (t0 - startUs) / 1000.0, (endUs - t1) / 1000.0,
        (move.release >= 0) ? ", обмотки сняты" : ", обмотки держат");
    PrintIntervalProfile(move);

    CHECK(HALF_STEPS_PER_MOVE == move.count, "ход %zu: шагов %zu, должно быть %u", moveIndex, move.count,
        (unsigned)HALF_STEPS_PER_MOVE);
    CHECK(std::fabs((double)t0 - startUs - FirstStepUs()) <= 2.0 * LOOP_US + 4.0 + startTolUs,
        "ход %zu: первый шаг через %.3f мс, расчёт %.3f мс", moveIndex, (t0 - startUs) / 1000.0,
        FirstStepUs() / 1000.0);
    CHECK(std::fabs((double)t1 - endUs + FirstStepUs()) <= 2.0 * LOOP_US + 4.0 + startTolUs,
        "ход %zu: последний шаг за %.3f мс до конца, расчёт %.3f мс", moveIndex, (endUs - t1) / 1000.0,
        FirstStepUs() / 1000.0);

    // Каждый шаг — соседняя фаза в таблице, все в одну сторону, соответствующую направлению стрелы
    int dir = 0;
    bool allNeighbours = true;
    bool allOneWay = true;
    for (size_t k = 0; k < move.count; ++k)
    {
        const size_t ia = (0 == k) ? move.prev : (move.first + k - 1);
        const int a = PhaseIndex(g_events[ia].coils);
        const int b = PhaseIndex(g_events[move.first + k].coils);
        const int d = (b - a + 8) % 8;
        if ((1 != d) && (7 != d))
        {
            allNeighbours = false;
        }
        if (0 == dir)
        {
            dir = d;
        }
        else if (dir != d)
        {
            allOneWay = false;
        }
    }
    CHECK(allNeighbours, "ход %zu: есть шаг не в соседнюю фазу", moveIndex);
    CHECK(allOneWay, "ход %zu: направление меняется внутри хода", moveIndex);
    const int expectedDir = ((0 == (moveIndex % 2)) == (0 < ARM_UP_DIR)) ? 1 : 7;
    CHECK(expectedDir == dir, "ход %zu: фазы идут не в ту сторону (dir=%d, должно %d)", moveIndex, dir, expectedDir);

    // В концах хода держат две обмотки, после опускания фаза та же, что была при включении
    CHECK(2 == PopCount(g_events[move.first + move.count - 1].coils), "ход %zu: в конце хода не две обмотки",
        moveIndex);
    if (!move.isRaising)
    {
        CHECK(PHASES[PHASE_AB] == g_events[move.first + move.count - 1].coils, "ход %zu: после опускания не фаза A+B",
            moveIndex);
    }

    // Плавность: интервал между шагами меняется от шага к шагу меньше чем вдвое
    double worst = 0.0;
    double minInterval = 1e12;
    for (size_t k = 0; (k + 2) < move.count; ++k)
    {
        const double a = g_events[move.first + k + 1].timeUs - g_events[move.first + k].timeUs;
        const double b = g_events[move.first + k + 2].timeUs - g_events[move.first + k + 1].timeUs;
        if (a < minInterval)
        {
            minInterval = a;
        }
        const double ratio = (a > b) ? (a / b) : (b / a);
        if (ratio > worst)
        {
            worst = ratio;
        }
    }
    CHECK(worst < 2.0, "ход %zu: скачок интервала между соседними шагами x%.2f", moveIndex, worst);

    // Пиковая скорость равна расчётной PEAK_RATE
    const double expectedPeakUs = 1.0e6 / (double)PEAK_RATE;
    CHECK(std::fabs(minInterval - expectedPeakUs) <= (double)(4U * LOOP_US + 4U),
        "ход %zu: минимальный интервал %.0f мкс, расчёт %.0f мкс", moveIndex, minInterval, expectedPeakUs);

    // Разгон по кубу: момент шага k — t = TA * ((k + 0,5) / (4/3 * RAMP_STEPS))^(1/3)
    const double rampUs = 1.0e6 * (double)RAMP_TIME_S;
    const double scale = 4.0 / 3.0 * (double)RAMP_STEPS;
    const uint32_t cubicSteps = std::min(40.0, std::floor(0.1 * scale - 0.5));
    double maxDevUs = 0.0;
    for (uint32_t k = 0; k < cubicSteps; ++k)
    {
        const double t = rampUs * std::cbrt((k + 0.5) / scale);
        const double dev = std::fabs((double)g_events[move.first + k].timeUs - startUs - t);
        if (dev > maxDevUs)
        {
            maxDevUs = dev;
        }
    }
    CHECK((cubicSteps >= 3U) && (maxDevUs <= 1500.0 + startTolUs),
        "ход %zu: разгон не по кубу, отклонение %.0f мкс на %u шагах", moveIndex, maxDevUs, (unsigned)cubicSteps);

    // Торможение зеркально разгону: интервал между шагами k и k+1 от начала хода равен
    // интервалу между такими же шагами от конца хода
    double maxAsymUs = 0.0;
    for (uint32_t k = 0; k < 100U; ++k)
    {
        const double fromStart = (double)g_events[move.first + k + 1].timeUs - (double)g_events[move.first + k].timeUs;
        const double fromEnd = (double)g_events[move.first + move.count - 1 - k].timeUs
            - (double)g_events[move.first + move.count - 2 - k].timeUs;
        const double dev = std::fabs(fromStart - fromEnd);
        if (dev > maxAsymUs)
        {
            maxAsymUs = dev;
        }
    }
    CHECK(maxAsymUs <= 2.0 * LOOP_US + 4.0, "ход %zu: торможение не зеркально, отклонение %.0f мкс", moveIndex,
        maxAsymUs);

    // Обмотки в конце хода: сняты или держат — как задано настройками; снятие — в конце времени хода
    const bool expectRelease = !(move.isRaising ? HOLD_UP_WITH_COILS : HOLD_DOWN_WITH_COILS);
    CHECK(expectRelease == (move.release >= 0), "ход %zu: обмотки в конце хода %s, а по настройкам %s", moveIndex,
        (move.release >= 0) ? "сняты" : "под током", expectRelease ? "должны быть сняты" : "должны держать");
    if (move.release >= 0)
    {
        CHECK((long)(move.first + move.count) == move.release, "ход %zu: обмотки сняты не после последнего шага",
            moveIndex);
        const double tRel = (double)g_events[(size_t)move.release].timeUs;
        CHECK(std::fabs(tRel - endUs) <= 2.0 * LOOP_US + 4.0 + startTolUs,
            "ход %zu: обмотки сняты через %.3f мс после конца хода, должно 0", moveIndex, (tRel - endUs) / 1000.0);
    }
}

void CheckPause(const Move& prev, const Move& next, size_t nextIndex)
{
    const uint32_t holdMs = prev.isRaising ? HOLD_UP_MS : HOLD_DOWN_MS;
    const double tolUs = 2.0 * LOOP_US + 2.0 * MS + 4.0;
    CHECK((prev.release >= 0) == (next.enable >= 0), "перед ходом %zu: обмотки %s, а в конце прошлого хода их %s",
        nextIndex, (next.enable >= 0) ? "включили" : "не включали", (prev.release >= 0) ? "снимали" : "не снимали");
    if (prev.release >= 0)
    {
        // Между снятием и повторной подачей обмотки не трогают; фаза та же, что была перед снятием
        CHECK(prev.release + 1 == next.enable, "перед ходом %zu: между снятием и подачей обмоток есть события",
            nextIndex);
        CHECK(g_events[(size_t)prev.release - 1].coils == g_events[(size_t)next.enable].coils,
            "перед ходом %zu: после снятия обмотки включились не на ту фазу: 0x%02X -> 0x%02X", nextIndex,
            g_events[(size_t)prev.release - 1].coils, g_events[(size_t)next.enable].coils);
        const double gap = (double)g_events[(size_t)next.enable].timeUs - (double)g_events[(size_t)prev.release].timeUs;
        CHECK(std::fabs(gap - (double)holdMs * MS) <= tolUs,
            "перед ходом %zu: обмотки выключены %.3f с, должно %lu с", nextIndex, gap / 1.0e6, (unsigned long)holdMs);
    }
    else
    {
        const double gap = (double)g_events[next.first].timeUs
            - (double)g_events[prev.first + prev.count - 1].timeUs;
        const double tol = 2.0 * LOOP_US + 4.0 + 2.0 * MS;
        CHECK((gap >= (double)holdMs * MS) && (gap <= (double)holdMs * MS + 2.0 * FirstStepUs() + tol),
            "перед ходом %zu: пауза %.3f с, должно %lu с (+не более %.3f с на медленный старт и финиш)", nextIndex,
            gap / 1.0e6, (unsigned long)holdMs, (2.0 * FirstStepUs() + tol) / 1.0e6);
    }
}

bool EndsWith(const std::string& line, const char* text)
{
    const size_t n = std::strlen(text);
    return (line.size() >= n) && (0 == std::strcmp(line.c_str() + line.size() - n, text));
}

void CheckLog()
{
    std::printf("  журнал Serial:\n");
    for (size_t i = 0; i < g_lines.size(); ++i)
    {
        std::printf("    %8.3f с  %s\n", g_lines[i].timeUs / 1.0e6, g_lines[i].text.c_str());
    }
    if (!LOG_TO_SERIAL)
    {
        CHECK(g_lines.empty(), "при LOG_TO_SERIAL = false журнал должен быть пуст");
        return;
    }

    // Строки о состояниях: время в начале, затем «ms:»; строки времени loop() идут без времени
    const std::vector<Line> states = StateLines();
    static const char* const TEXT[] = {"power on, arm is down", "raising", "up", "lowering", "down"};
    CHECK(states.size() == 1U + 2U * EXPECTED_MOVES, "журнал: строк %zu, должно %u", states.size(),
        1U + 2U * EXPECTED_MOVES);
    if (states.empty())
    {
        return;
    }
    CHECK(0U == states[0].timeUs, "журнал: первая строка не в момент включения");
    CHECK(EndsWith(states[0].text, TEXT[0]), "журнал: первая строка не та: %s", states[0].text.c_str());
    CHECK(LOG_LOOP_TIME == (states.size() != g_lines.size()), "журнал: строки времени loop() %s",
        LOG_LOOP_TIME ? "не напечатаны" : "напечатаны, хотя LOG_LOOP_TIME = false");
    for (size_t i = 1; i < states.size(); ++i)
    {
        const size_t k = i - 1;
        const uint32_t cycleMs = (uint32_t)(k / 4) * CYCLE_MS;
        const uint32_t offsets[] = {0U, MOVE_TIME_MS, MOVE_TIME_MS + HOLD_UP_MS, 2U * MOVE_TIME_MS + HOLD_UP_MS};
        const uint32_t expectedUs = (STARTUP_MS + cycleMs + offsets[k % 4]) * MS;
        const uint32_t dev = (states[i].timeUs > expectedUs) ? (states[i].timeUs - expectedUs)
                                                             : (expectedUs - states[i].timeUs);
        CHECK(EndsWith(states[i].text, TEXT[1 + (k % 4)]), "журнал: строка %zu не та: %s", i,
            states[i].text.c_str());
        CHECK(dev <= 2U * MS, "журнал: строка %zu «%s» сошла с расписания на %u мкс", i, states[i].text.c_str(),
            (unsigned)dev);
    }
}

}   // namespace

int main()
{
    PORTB.value = 0x21;   // PB0 и PB5 заняты чужими сигналами — скетч не должен их трогать
    setup();
    for (g_nowUs = 0; g_nowUs < END_US; g_nowUs += LOOP_US)
    {
        loop();
    }

    std::printf("Скетч: %s\n", SKETCH_PATH);
    std::printf("  ARM_UP_DIR=%d RAMP_FRACTION=%.3f LOG=%d HOLD_UP=%d HOLD_DOWN=%d, loop() раз в %u мкс: "
        "PEAK_RATE=%.1f полшаг/с, первый шаг через %.1f мс\n", (int)ARM_UP_DIR, (double)RAMP_FRACTION,
        (int)LOG_TO_SERIAL, (int)HOLD_UP_WITH_COILS, (int)HOLD_DOWN_WITH_COILS, (unsigned)LOOP_US, (double)PEAK_RATE,
        FirstStepUs() / 1000.0);

    // Включение: обмотки запитаны фазой A+B
    CHECK(!g_events.empty(), "обмотки не запитаны при включении");
    if (g_events.empty())
    {
        return 1;
    }
    CHECK(PHASES[PHASE_AB] == g_events[0].coils, "при включении не фаза A+B: 0x%02X", g_events[0].coils);
    CHECK(g_events[0].timeUs < 10U * MS, "обмотки запитаны не сразу: %u мкс", (unsigned)g_events[0].timeUs);
    CHECK(COILS == (uint32_t)(DDRB & COILS), "DDRB: биты обмоток не выходы: 0x%02X", DDRB);
    CHECK(0x21U == (uint32_t)(PORTB.value & 0xE1U), "чужие биты PORTB испорчены: 0x%02X", PORTB.value);

    // События: шаг, снятие обмоток (пауза), повторная подача
    std::vector<int> kinds(g_events.size(), 0);   // 0 — шаг, 1 — снятие, 2 — подача
    for (size_t i = 1; i < g_events.size(); ++i)
    {
        if (0 == g_events[i].coils)
        {
            kinds[i] = 1;
        }
        else if (0 == g_events[i - 1].coils)
        {
            kinds[i] = 2;
        }
    }

    std::vector<Move> moves;
    long pendingEnable = -1;
    size_t releases = 0;
    size_t enables = 0;
    for (size_t i = 1; i < g_events.size(); ++i)
    {
        if (1 == kinds[i])
        {
            ++releases;
            CHECK(!moves.empty(), "снятие обмоток до первого хода");
            if (!moves.empty())
            {
                moves.back().release = (long)i;
            }
        }
        else if (2 == kinds[i])
        {
            ++enables;
            pendingEnable = (long)i;
        }
        else
        {
            const bool isNew = (pendingEnable >= 0) || moves.empty()
                || (g_events[i].timeUs - g_events[i - 1].timeUs > 500U * MS);
            if (isNew)
            {
                Move move;
                move.first = i;
                move.prev = (pendingEnable >= 0) ? (size_t)pendingEnable : (i - 1);
                move.enable = pendingEnable;
                move.isRaising = (0 == (moves.size() % 2));
                moves.push_back(move);
                pendingEnable = -1;
            }
            ++moves.back().count;
        }
    }
    CHECK(pendingEnable < 0, "обмотки подали, а хода нет");

    std::printf("  записей в PORTB %lu, событий обмоток %zu (снятий %zu, подач %zu), ходов %zu, время %.1f с\n",
        (unsigned long)g_writes, g_events.size(), releases, enables, moves.size(), g_nowUs / 1.0e6);
    // Включение питания, по шагу на ход, снятие и подача обмоток вокруг паузы
    const size_t expectedEvents = 1U + EXPECTED_MOVES * HALF_STEPS_PER_MOVE + releases + enables;
    CHECK(expectedEvents == g_events.size(), "событий обмоток %zu (снятий %zu, подач %zu), должно %zu",
        g_events.size(), releases, enables, expectedEvents);
    CHECK(EXPECTED_MOVES == moves.size(), "ходов %zu, должно %u", moves.size(), (unsigned)EXPECTED_MOVES);
    for (size_t i = 0; i < moves.size(); ++i)
    {
        if (i > 0)
        {
            CheckPause(moves[i - 1], moves[i], i);
        }
        CheckMove(moves[i], i);
    }

    CheckLog();

    std::printf("  проверок пройдено %d, провалено %d\n", g_passed, g_failed);
    return (0 == g_failed) ? 0 : 1;
}
