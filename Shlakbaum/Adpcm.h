/**
 * \brief  Декодер IMA ADPCM: четыре бита на отсчёт. Таблицы и правило декодирования —
 *         те же, что в кодировщике на компьютере (tools/voice/encode_voice.py).
 *
 * Заголовок включается после Arduino.h: нужны PROGMEM и pgm_read_*.
 */
#ifndef ADPCM_H
#define ADPCM_H

#include <Arduino.h>

#include <stdint.h>

namespace Adpcm
{

/// Шаг квантования по индексу, 0..88.
static const int16_t STEP_TABLE[89] PROGMEM = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60,
    66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371,
    408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878,
    2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845,
    8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086,
    29794, 32767};

/// Прибавка индекса по коду отсчёта.
static const int8_t INDEX_TABLE[16] PROGMEM = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

/**
 * \brief  Декодировать один отсчёт.
 *
 * Inline: функция вызывается из прерывания на каждом отсчёте и прямо включается в тесты на ПК.
 *
 * \param  nibble      Код отсчёта: бит 3 — знак, биты 2..0 — величина.
 * \param  predictor   Прогноз прошлого отсчёта; обновляется.
 * \param  index       Индекс шага; обновляется.
 * \return Отсчёт, -32768..32767.
 */
inline int16_t Decode(uint8_t nibble, int16_t& predictor, uint8_t& index)
{
    const uint16_t step = (uint16_t)pgm_read_word(&STEP_TABLE[index]);

    // Разность может дойти почти до двух шагов, а шаг — до 32767: в 16 битах она не помещается
    int32_t diff = (int32_t)(step >> 3);
    if (0U != (nibble & 0x04U))
    {
        diff += (int32_t)step;
    }
    if (0U != (nibble & 0x02U))
    {
        diff += (int32_t)(step >> 1);
    }
    if (0U != (nibble & 0x01U))
    {
        diff += (int32_t)(step >> 2);
    }

    // Сумма считается в 32 битах: на AVR int 16-битный, и проверка переполнения после него бесполезна
    const int32_t sum = (0U != (nibble & 0x08U)) ? ((int32_t)predictor - diff) : ((int32_t)predictor + diff);
    if (32767 < sum)
    {
        predictor = 32767;
    }
    else if (-32768 > sum)
    {
        predictor = -32768;
    }
    else
    {
        predictor = (int16_t)sum;
    }

    int16_t next = (int16_t)(index + (int8_t)pgm_read_byte(&INDEX_TABLE[nibble]));
    if (0 > next)
    {
        next = 0;
    }
    else if (88 < next)
    {
        next = 88;
    }
    index = (uint8_t)next;
    return predictor;
}

}   // namespace Adpcm

#endif
