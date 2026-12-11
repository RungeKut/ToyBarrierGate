/**
 * \brief  Обработчик кнопки: дребезг, серии кликов и удержание.
 *
 * Жесты: клик — нажатие короче порога удержания; после отпускания серия кликов ждёт
 * паузы, и если нового нажатия нет, выдаётся одним событием. Нажатие длиннее порога —
 * удержание: событие приходит, пока кнопка ещё нажата, чтобы можно было реагировать сразу.
 */
#include "Button.h"

#include <Arduino.h>

namespace
{

constexpr uint32_t DEBOUNCE_MS = 30;    ///< Состояние считается устойчивым через это время
constexpr uint32_t GAP_MS = 350;        ///< Пауза между кликами одной серии
constexpr uint32_t HOLD_MS = 2000;      ///< Порог удержания: нажатие — это удержание, а не клик

}   // namespace

void Button::Begin(uint8_t number)
{
    pin = number;
    pinMode(pin, INPUT_PULLUP);
    stablePressed = (LOW == digitalRead(pin));
    rawPressed = stablePressed;
}

Button::Event Button::Poll()
{
    const uint32_t now = millis();
    if (Event::None != queued)
    {
        const Event event = queued;   // За прошлый опрос случилось два события: выдать второе
        queued = Event::None;
        return event;
    }

    const bool raw = (LOW == digitalRead(pin));
    if (raw != rawPressed)
    {
        rawPressed = raw;
        changeMs = now;
    }

    if ((DEBOUNCE_MS <= (uint32_t)(now - changeMs)) && (raw != stablePressed))
    {
        stablePressed = raw;
        if (stablePressed)
        {
            pressMs = now;
            holdReported = false;
            return Event::Press;
        }
        if (holdReported)
        {
            queued = Event::Release;   // После удержания кнопку всё равно отпускают
            return Event::HoldEnd;
        }
        if (HOLD_MS > (uint32_t)(now - pressMs))
        {
            clicks = (uint8_t)(clicks + 1U);
            releaseMs = now;
        }
        return Event::Release;
    }

    if (stablePressed && !holdReported && (HOLD_MS <= (uint32_t)(now - pressMs)))
    {
        holdReported = true;
        clicks = 0;
        return Event::HoldStart;
    }

    if (!stablePressed && (0 < clicks) && (GAP_MS <= (uint32_t)(now - releaseMs)))
    {
        const uint8_t count = clicks;
        clicks = 0;
        if (1 == count)
        {
            return Event::Click;
        }
        return (2 == count) ? Event::DoubleClick : Event::TripleClick;
    }

    return Event::None;
}

bool Button::IsPressed() const
{
    return stablePressed;
}
