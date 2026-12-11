// Заглушка Arduino API для симуляции скетча на ПК: виртуальное время, журнал записи PORTB и Serial,
// регистры таймеров звука.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

constexpr uint8_t LOW = 0;             ///< Уровень «ноль»
constexpr uint8_t HIGH = 1;            ///< Уровень «единица»
constexpr uint8_t INPUT = 0;           ///< Вывод на вход
constexpr uint8_t OUTPUT = 1;          ///< Вывод на выход
constexpr uint8_t INPUT_PULLUP = 2;    ///< Вывод на вход с подтяжкой

/// Виртуальное время, мкс.
uint32_t SimMicros();

inline uint32_t micros() { return SimMicros(); }
inline uint32_t millis() { return SimMicros() / 1000U; }
#define F(x) (x)

#define F_CPU 16000000UL
#define PROGMEM
#define pgm_read_byte(p) (*(const uint8_t*)(p))
#define pgm_read_word(p) (*(const uint16_t*)(p))
void memcpy_P(void* dst, const void* src, size_t n);
#define _BV(b) (1U << (b))

// Биты регистров ATmega328P, как в avr/io.h
#define COM2B1 5
#define WGM20 0
#define WGM21 1
#define CS20 0
#define WGM12 3
#define CS11 1
#define OCIE1A 1
#define OCF1A 1

extern volatile uint8_t TCCR1A;    ///< Контроль Timer1
extern volatile uint8_t TCCR1B;    ///< Контроль Timer1
extern volatile uint8_t TIFR1;     ///< Флаги Timer1
extern volatile uint8_t TIMSK1;    ///< Маска прерываний Timer1
extern volatile uint8_t TCCR2A;    ///< Контроль Timer2
extern volatile uint8_t TCCR2B;    ///< Контроль Timer2
extern volatile uint16_t OCR1A;    ///< Верхний счёт Timer1
extern volatile uint16_t TCNT1;    ///< Счётчик Timer1

/// OCR2B: скважность ШИМ звука.
struct Ocr2BProxy
{
    uint8_t value = 128;
    Ocr2BProxy& operator=(uint8_t v);
    operator uint8_t() const { return value; }
};

extern Ocr2BProxy OCR2B;

#define ISR(vec) void Isr_##vec(void)
inline void noInterrupts() {}
inline void interrupts() {}
inline void pinMode(uint8_t, uint8_t) {}
inline void digitalWrite(uint8_t, uint8_t) {}

void SimSetButton(bool pressed);
uint8_t SimDigitalRead(uint8_t pin);
inline uint8_t digitalRead(uint8_t pin) { return SimDigitalRead(pin); }
inline int analogRead(uint8_t) { return 0; }
long random(long min, long max);
void randomSeed(unsigned long seed);

/// Один отсчёт звука: время и скважность (-1 — выход выключен).
struct AudioSample
{
    uint32_t timeUs;   ///< Время отсчёта, мкс
    int16_t duty;      ///< OCR2B или -1, когда ШИМ выключен
};

/// Вызвать прерывание Timer1, если оно включено, и записать отсчёт в журнал: скважность ШИМ
/// или -1, когда выход выключен.
void SimAudioTick(uint32_t nowUs);
/// Журнал отсчётов звука с прошлого вызова SimAudioTake().
std::vector<AudioSample> SimAudioTake();
/// Очистить журнал отсчётов.
void SimAudioReset();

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
    void println() { println(""); }
};

extern PortBProxy PORTB;
extern volatile uint8_t DDRB;
extern SerialProxy Serial;
