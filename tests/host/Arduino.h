// Заглушка Arduino API для симуляции скетча на ПК: виртуальное время, журнал записи PORTB и Serial.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>

/// Виртуальное время, мкс.
uint32_t SimMicros();

inline uint32_t micros() { return SimMicros(); }
inline uint32_t millis() { return SimMicros() / 1000U; }
#define F(x) (x)

/// PORTB: каждое изменение битов обмоток попадает в журнал со временем.
struct PortBProxy
{
    uint8_t value = 0;
    PortBProxy& operator=(uint8_t v);
    operator uint8_t() const { return value; }
};

/// Serial: собранная строка попадает в журнал при println.
struct SerialProxy
{
    std::string line;
    void begin(uint32_t) {}
    void print(uint32_t v);
    void print(const char* text);
    void println(const char* text);
};

extern PortBProxy PORTB;
extern volatile uint8_t DDRB;
extern SerialProxy Serial;
