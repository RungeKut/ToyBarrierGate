/**
 * \brief  Кнопка между выводом и GND: дребезг, клики и удержание.
 */
#ifndef BUTTON_H
#define BUTTON_H

#include <stdint.h>

/// Обработчик одной кнопки.
class Button
{
public:
    /// События кнопки; за одно нажатие бывает несколько: нажатие, отпускание и жест. После
/// HoldStart приходит HoldEnd, а за ним и Release: кнопку всё равно отпускают.
    enum class Event : uint8_t
    {
        None,          ///< Ничего не произошло
        Press,         ///< Нажата (после дребезга)
        Release,       ///< Отпущена (после дребезга)
        Click,         ///< Одинарный клик
        DoubleClick,   ///< Двойной клик
        TripleClick,   ///< Тройной клик и больше
        HoldStart,     ///< Удерживается дольше порога
        HoldEnd        ///< Отпущена после удержания
    };

    /// Настроить вывод на вход и включить подтяжку: кнопка соединяет вывод с GND.
    void Begin(uint8_t pin);

    /// Опросить кнопку и вернуть одно событие; вызывать из loop() без задержек.
    Event Poll();

    /// Нажата ли кнопка (после дребезга).
    bool IsPressed() const;

private:
    uint8_t pin = 0;               ///< Номер вывода
    bool rawPressed = false;       ///< Последнее считанное состояние
    bool stablePressed = false;    ///< Состояние после дребезга
    bool holdReported = false;     ///< Удержание уже сообщено
    Event queued = Event::None;    ///< Событие, не помещавшееся в прошлый опрос
    uint8_t clicks = 0;            ///< Кликов в текущей серии
    uint32_t changeMs = 0;         ///< millis() смены сырого состояния
    uint32_t pressMs = 0;          ///< millis() нажатия
    uint32_t releaseMs = 0;        ///< millis() отпускания
};

#endif
