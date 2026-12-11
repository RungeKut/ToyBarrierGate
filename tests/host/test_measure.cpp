// Симуляция тестовой прошивки замера токов: виртуальное время, проверка состояний.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "Arduino.h"
#include SKETCH_PATH

namespace
{

constexpr uint32_t LOOP_US = 60;            // Время одного прохода loop()
constexpr uint32_t MS = 1000U;
constexpr uint32_t COILS = 0x1E;            // Те же биты, что COILS_MASK в скетче
constexpr uint32_t END_US = 95U * MS * 1000U;   // Два полных круга и начало третьего
constexpr uint32_t LINES_PER_PERIOD = 6U;

struct Event { uint32_t timeUs; uint8_t coils; };
struct Line { uint32_t timeUs; std::string text; };

std::vector<Event> g_events;
std::vector<Line> g_lines;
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
            std::printf("  (%s:%d)\n", __FILE__, __LINE__); \
        }                                      \
    } while (0)

/// Момент первого шага хода: профиль даёт 0,5 полушага.
double FirstStepUs()
{
    return 1.0e6 * (double)RAMP_TIME_S * std::cbrt(0.5 / (4.0 / 3.0 * (double)RAMP_STEPS));
}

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

/// События обмоток в интервале [fromUs, toUs).
std::vector<size_t> EventsIn(uint32_t fromUs, uint32_t toUs)
{
    std::vector<size_t> found;
    for (size_t i = 0; i < g_events.size(); ++i)
    {
        if ((fromUs <= g_events[i].timeUs) && (g_events[i].timeUs < toUs))
        {
            found.push_back(i);
        }
    }
    return found;
}

/// Проверить ход: ровно HALF_STEPS_PER_MOVE соседних фаз в одну сторону.
void CheckMove(const char* name, const std::vector<size_t>& ev, int expectedDir, uint8_t lastCoils)
{
    CHECK(HALF_STEPS_PER_MOVE == ev.size(), "%s: событий %zu, должно %u", name, ev.size(),
        (unsigned)HALF_STEPS_PER_MOVE);
    if (ev.empty())
    {
        return;
    }
    int dir = 0;
    bool ok = true;
    for (size_t k = 0; k < ev.size(); ++k)
    {
        const size_t ia = (0 == k) ? (ev[k] - 1) : ev[k - 1];
        const int a = PhaseIndex(g_events[ia].coils);
        const int b = PhaseIndex(g_events[ev[k]].coils);
        const int d = (b - a + 8) % 8;
        ok = ok && ((1 == d) || (7 == d));
        if (0 == dir)
        {
            dir = d;
        }
        ok = ok && (dir == d);
    }
    CHECK(ok, "%s: фазы идут не соседним шагом в одну сторону", name);
    CHECK(expectedDir == dir, "%s: направление %d, должно %d", name, dir, expectedDir);
    CHECK(lastCoils == g_events[ev.back()].coils, "%s: в конце хода не та фаза: 0x%02X", name,
        g_events[ev.back()].coils);
}

bool EndsWith(const std::string& line, const char* text)
{
    const size_t n = std::strlen(text);
    return (line.size() >= n) && (0 == std::strcmp(line.c_str() + line.size() - n, text));
}

}   // namespace

uint32_t SimMicros() { return g_nowUs; }

PortBProxy PORTB;
volatile uint8_t DDRB = 0;
SerialProxy Serial;

PortBProxy& PortBProxy::operator=(uint8_t v)
{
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

int main()
{
    PORTB.value = 0x21;   // PB0 и PB5 заняты чужими сигналами — скетч не должен их трогать
    setup();
    for (g_nowUs = 0; g_nowUs < END_US; g_nowUs += LOOP_US)
    {
        loop();
    }

    static const char* const TEXT[LINES_PER_PERIOD] = {"OFF: all coils off", "ONE coil", "TWO coils",
        "MOVE 90 deg, 4 s", "HOLD 2 s, two coils", "MOVE back, 4 s"};
    static const uint32_t OFFSET_MS[LINES_PER_PERIOD] = {0U, TEST_STATE_MS, 2U * TEST_STATE_MS,
        3U * TEST_STATE_MS, 3U * TEST_STATE_MS + MOVE_TIME_MS, 4U * TEST_STATE_MS - MOVE_TIME_MS};

    std::printf("Скетч: %s\n", SKETCH_PATH);
    std::printf("  журнал Serial:\n");
    for (size_t i = 0; i < g_lines.size(); ++i)
    {
        std::printf("    %8.3f с  %s\n", g_lines[i].timeUs / 1.0e6, g_lines[i].text.c_str());
    }

    // Строки, чьё время меньше END_US: два полных круга и ещё «всё выключено» и «одна обмотка»
    uint32_t expectedLines = 0;
    for (uint32_t p = 0; (p * 4U * TEST_STATE_MS) * MS < END_US; ++p)
    {
        for (uint32_t j = 0; j < LINES_PER_PERIOD; ++j)
        {
            if ((p * 4U * TEST_STATE_MS + OFFSET_MS[j]) * MS < END_US)
            {
                ++expectedLines;
            }
        }
    }
    CHECK(expectedLines == g_lines.size(), "журнал: строк %zu, должно %lu", g_lines.size(), (unsigned long)expectedLines);
    if (14U != g_lines.size())
    {
        std::printf("  проверок пройдено %d, провалено %d\n", g_passed, g_failed);
        return 1;
    }

    // Расписание: строка i — круг i / 6, состояние i % 6
    for (size_t i = 0; i < g_lines.size(); ++i)
    {
        const uint32_t expectedUs = ((uint32_t)(i / LINES_PER_PERIOD) * 4U * TEST_STATE_MS + OFFSET_MS[i % LINES_PER_PERIOD])
            * MS;
        const uint32_t got = g_lines[i].timeUs;
        const uint32_t dev = (got > expectedUs) ? (got - expectedUs) : (expectedUs - got);
        CHECK(dev <= 2U * MS, "журнал: строка %zu сошла с расписания на %u мкс", i, (unsigned)dev);
        CHECK(EndsWith(g_lines[i].text, TEXT[i % LINES_PER_PERIOD]), "журнал: строка %zu не та: %s", i,
            g_lines[i].text.c_str());
    }

    for (size_t p = 0; (p + 1) * LINES_PER_PERIOD < g_lines.size() + 1U; ++p)
    {
        const size_t b = p * LINES_PER_PERIOD;   // Первая строка круга: OFF
        const uint32_t tOff = g_lines[b].timeUs;
        const uint32_t tOne = g_lines[b + 1U].timeUs;
        const uint32_t tTwo = g_lines[b + 2U].timeUs;
        const uint32_t tMove = g_lines[b + 3U].timeUs;
        const uint32_t tHold = g_lines[b + 4U].timeUs;
        const uint32_t tBack = g_lines[b + 5U].timeUs;
        const uint32_t tol = 2U * LOOP_US + 4U;

        // Всё выключено: обмотки сняты в момент строки и больше не тронуты до «одной обмотки»
        std::vector<size_t> ev = EventsIn(tOff, tOne);
        if (0 == p)
        {
            // При включении фаза A+B подана и сразу снята
            CHECK(2U == ev.size(), "включение: событий %zu, должно 2 (подача и снятие)", ev.size());
            if (2U == ev.size())
            {
                CHECK(PHASES[PHASE_AB] == g_events[ev[0]].coils, "включение: подана не фаза A+B");
                CHECK((0 == g_events[ev[1]].coils) && (g_events[ev[1]].timeUs < 10U * MS),
                    "включение: обмотки не сняты сразу");
            }
        }
        else
        {
            CHECK((1U == ev.size()) && (0 == g_events[ev[0]].coils) && (g_events[ev[0]].timeUs - tOff <= tol),
                "круг %zu: обмотки не сняты в начале «всё выключено» (событий %zu)", p, ev.size());
        }

        // Одна обмотка: включена в момент строки и держится
        ev = EventsIn(tOne, tTwo);
        CHECK((1U == ev.size()) && (1 == PopCount(g_events[ev[0]].coils)) && (g_events[ev[0]].timeUs - tOne <= tol),
            "круг %zu: состояние «одна обмотка» (событий %zu)", p, ev.size());

        // Две обмотки
        ev = EventsIn(tTwo, tMove);
        CHECK((1U == ev.size()) && (PHASES[PHASE_AB] == g_events[ev[0]].coils) && (g_events[ev[0]].timeUs - tTwo <= tol),
            "круг %zu: состояние «две обмотки» (событий %zu)", p, ev.size());

        // Ход на 90°: в конце — соседняя фаза с двумя обмотками
        int idxOut = (PHASE_AB + (int)HALF_STEPS_PER_MOVE * (int)ARM_UP_DIR) % 8;
        if (0 > idxOut)
        {
            idxOut += 8;
        }
        ev = EventsIn(tMove, tHold);
        CheckMove("ход туда", ev, (0 < ARM_UP_DIR) ? 1 : 7, PHASES[idxOut]);
        if (!ev.empty())
        {
            CHECK(std::fabs((double)g_events[ev.front()].timeUs - (double)tMove - FirstStepUs()) <= 2.0 * LOOP_US + 4.0,
                "ход туда: первый шаг не по профилю");
            CHECK(std::fabs((double)tHold - (double)g_events[ev.back()].timeUs - FirstStepUs()) <= 2.0 * LOOP_US + 4.0,
                "ход туда: последний шаг не по профилю");
        }

        // Пауза: обмотки не трогают
        ev = EventsIn(tHold, tBack);
        CHECK(ev.empty(), "пауза между ходами: %zu событий обмоток", ev.size());

        // Ход обратно — встречному направлению, в конце та же фаза, что до хода
        ev = EventsIn(tBack, g_lines[b + LINES_PER_PERIOD].timeUs);
        CheckMove("ход обратно", ev, (0 < ARM_UP_DIR) ? 7 : 1, (uint8_t)PHASES[PHASE_AB]);
    }

    // Все события учтены: подача и снятие при включении, по переключению на «одну» и «две»
    // обмотки в двух кругах, снятие в начале второго и третьего круга, «одна обмотка» в третьем
    const size_t expectedEvents = 4U * HALF_STEPS_PER_MOVE + 9U;
    CHECK(expectedEvents == g_events.size(), "событий обмоток %zu, должно %zu", g_events.size(), expectedEvents);
    CHECK(COILS == (uint32_t)(DDRB & COILS), "DDRB: биты обмоток не выходы: 0x%02X", DDRB);
    CHECK(0x21U == (uint32_t)(PORTB.value & 0xE1U), "чужие биты PORTB испорчены: 0x%02X", PORTB.value);

    std::printf("  событий обмоток %zu, время %.1f с, проверок пройдено %d, провалено %d\n", g_events.size(),
        g_nowUs / 1.0e6, g_passed, g_failed);
    return (0 == g_failed) ? 0 : 1;
}
