// Реализация заглушки Arduino API: регистры таймеров, кнопка, случайные числа и журнал звука.
#include "Arduino.h"

#include <cstdio>
#include <cstring>

namespace
{

std::vector<AudioSample> g_audio;   ///< Отсчёты звука с прошлого SimAudioTake()
bool g_button = false;              ///< Кнопка нажата
uint32_t g_random = 1;              ///< Состояние генератора случайных чисел

}   // namespace

volatile uint8_t TCCR1A = 0;
volatile uint8_t TCCR1B = 0;
volatile uint8_t TIFR1 = 0;
volatile uint8_t TIMSK1 = 0;
volatile uint8_t TCCR2A = 0;
volatile uint8_t TCCR2B = 0;
volatile uint16_t OCR1A = 0;
volatile uint16_t TCNT1 = 0;
Ocr2BProxy OCR2B;

Ocr2BProxy& Ocr2BProxy::operator=(uint8_t v)
{
    value = v;
    return *this;
}

void memcpy_P(void* dst, const void* src, size_t n)
{
    std::memcpy(dst, src, n);
}

void SimSetButton(bool pressed)
{
    g_button = pressed;
}

uint8_t SimDigitalRead(uint8_t)
{
    return g_button ? LOW : HIGH;
}

long random(long min, long max)
{
    g_random = g_random * 1664525U + 1013904223U;
    return (long)((uint64_t)(g_random >> 8) % (uint64_t)(max - min)) + min;
}

void randomSeed(unsigned long seed)
{
    g_random = (0 == seed) ? 1 : (uint32_t)seed;
}

void Isr_TIMER1_COMPA_vect();

void SimAudioTick(uint32_t nowUs)
{
    const bool clocked = 0 != (TIMSK1 & _BV(OCIE1A));
    if (clocked)
    {
        Isr_TIMER1_COMPA_vect();
    }
    // Пока движок молчит, прерывание отсчётов выключено: в динамик ничего не идёт
    const int16_t duty = (clocked && (0 != (TCCR2A & _BV(COM2B1)))) ? (int16_t)OCR2B.value : -1;
    g_audio.push_back(AudioSample{nowUs, duty});
}

std::vector<AudioSample> SimAudioTake()
{
    std::vector<AudioSample> taken;
    taken.swap(g_audio);
    return taken;
}

void SimAudioReset()
{
    g_audio.clear();
}
