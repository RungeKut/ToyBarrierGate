# -*- coding: utf-8 -*-
"""Кодирование голосовых фраз для прошивки: WAV с компьютера → IMA ADPCM во флеше.

Запуск из корня проекта:  python tools/voice/encode_voice.py [частота, Гц; по умолчанию 6000]
Берёт tools/voice/wav/*.wav (их создаёт make_phrases.ps1), чистит, сжимает
по громкости и пишет:
  Shlakbaum/voice_data.h          фразы ниблами по 4 бита на отсчёт;
  tools/voice/build/*.adpcm       те же ниблы — для проверки декодера на ПК;
  tools/voice/build/*.pcm         что должен выдать декодер прошивки;
  tools/voice/build/*.orig        сигнал до ADPCM — чтобы считать искажения.
"""

import array
import math
import os
import sys
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
WAV_DIR = os.path.join(HERE, "wav")
BUILD_DIR = os.path.join(HERE, "build")
HEADER = os.path.join(ROOT, "Shlakbaum", "voice_data.h")

PEAK = 0.89            # Амплитуда самого громкого отсчёта от полной шкалы
HIGH_PASS_HZ = 180.0   # Срезать нижние частоты: маленький динамик их всё равно не играет
LEAD_S = 0.03          # Тишина до и после фразы, с
TAIL_S = 0.07
DRIVE = 1.6            # Подъём средних по громкости с мягким ограничением пиков

# Таблицы IMA ADPCM — те же, что в SoundEngine.cpp прошивки
STEP_TABLE = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55,
              60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
              337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411,
              1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
              5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500,
              20350, 22385, 24623, 27086, 29794, 32767]
INDEX_TABLE = [-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8]


def read_wav(path):
    """Прочитать WAV: вернуть (частота, отсчёты int16)."""
    src = wave.open(path, "rb")
    try:
        if (src.getnchannels() != 1) or (src.getsampwidth() != 2):
            raise ValueError("%s: нужен моно WAV, 16 бит" % path)
        raw = src.readframes(src.getnframes())
        rate = src.getframerate()
    finally:
        src.close()
    samples = array.array("h")
    samples.frombytes(raw)
    return rate, samples


def trim_silence(samples, rate):
    """Отрезать тишину по краям, оставив небольшие паузы."""
    peak = max(abs(x) for x in samples) or 1
    threshold = peak * (10.0 ** (-45.0 / 20.0))
    first = next(i for i, x in enumerate(samples) if abs(x) > threshold)
    last = max(i for i, x in enumerate(samples) if abs(x) > threshold)
    return samples[max(0, first - int(LEAD_S * rate)): min(len(samples), last + int(TAIL_S * rate))]


def high_pass(samples, rate, cutoff):
    """Фильтр верхних частот первого порядка (биквад)."""
    w0 = 2.0 * math.pi * cutoff / rate
    alpha = math.sin(w0) / (2.0 * 0.7071)
    b0 = (1.0 + math.cos(w0)) / 2.0
    b1 = -(1.0 + math.cos(w0))
    b2 = b0
    a0 = 1.0 + alpha
    a1 = -2.0 * math.cos(w0)
    a2 = 1.0 - alpha
    x1 = x2 = y1 = y2 = 0.0
    out = []
    for x in samples:
        y = (b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0
        x2, x1, y2, y1 = x1, float(x), y1, y
        out.append(y)
    return out


RESAMPLE_HALF = 24    # Половина длины фильтра при смене частоты, отсчётов


def resample(samples, rate_in, rate_out):
    """Сменить частоту отсчётов: каждый выходной отсчёт — свёртка с ядром sinc (окно Блэкмана)."""
    ratio = rate_in / float(rate_out)
    fc = 0.45 / ratio                       # Частота среза в долях частоты входа
    out = []
    for n in range(int(len(samples) / ratio)):
        t = n * ratio
        base = int(t)
        acc = 0.0
        for m in range(base - RESAMPLE_HALF + 1, base + RESAMPLE_HALF + 1):
            if (0 <= m) and (m < len(samples)):
                d = t - m
                if d == 0.0:
                    acc += samples[m]
                else:
                    window = (0.42 + 0.5 * math.cos(math.pi * d / RESAMPLE_HALF)
                              + 0.08 * math.cos(2.0 * math.pi * d / RESAMPLE_HALF))
                    acc += samples[m] * math.sin(2.0 * math.pi * fc * d) / (math.pi * d) * window
        out.append(acc)
    return out


def compress(samples):
    """Выровнять громкость: средний уровень вверх, пики мягко ограничить, нормировать пик."""
    rms = math.sqrt(sum(x * x for x in samples) / len(samples)) or 1.0
    gain = 0.22 / rms
    out = [math.tanh(DRIVE * gain * x) / DRIVE for x in samples]
    peak = max(abs(x) for x in out) or 1.0
    scale = PEAK * 32767.0 / peak
    return array.array("h", (max(-32768, min(32767, int(round(x * scale)))) for x in out))


def adpcm_encode(pcm):
    """IMA ADPCM: по 4 бита на отсчёт. Возвращает (коды, что выдаст декодер прошивки)."""
    pred, index = 0, 0
    codes = array.array("B")
    decoded = array.array("h")
    for sample in pcm:
        step = STEP_TABLE[index]
        diff = sample - pred
        code = 0
        if diff < 0:
            code = 8
            diff = -diff
        delta = step >> 3
        for shift in (0, 1, 2):
            part = step >> shift
            if part <= diff:
                code |= 4 >> shift
                delta += part
                diff -= part
        pred = max(-32768, min(32767, pred - delta if code & 8 else pred + delta))
        index = max(0, min(88, index + INDEX_TABLE[code]))
        codes.append(code)
        decoded.append(pred)
    return codes, decoded


def pack(codes):
    """Ниблы в байты: чётный отсчёт — младшие четыре бита."""
    data = bytearray()
    for n in range(0, len(codes), 2):
        data.append(codes[n] | (codes[n + 1] << 4 if n + 1 < len(codes) else 0))
    return data


def snr_db(a, b):
    """Отношение сигнал/ошибка между двумя сигналами, дБ."""
    noise = sum((x - y) ** 2 for x, y in zip(a, b))
    power = sum(x * x for x in a)
    return 10.0 * math.log10(power / noise) if noise else 99.0


def main():
    rate_out = int(sys.argv[1]) if len(sys.argv) > 1 else 6000
    keys = sorted(f[:-4] for f in os.listdir(WAV_DIR) if f.endswith(".wav"))
    if not keys:
        sys.exit("нет WAV в %s: сначала запустите make_phrases.ps1" % WAV_DIR)
    os.makedirs(BUILD_DIR, exist_ok=True)

    lines = ["// Автогенерируемый файл: tools/voice/encode_voice.py. Не править руками.",
             "// Голосовые фразы, IMA ADPCM, %d Гц: два байта длины (младший первый) и ниблы." % rate_out,
             "// Каждая фраза лежит во флеше и читается через pgm_read_byte().", "",
             "/// Частота отсчётов фраз, Гц: движок досчитывает их до своей частоты.",
             "#define VOICE_RATE_HZ %d" % rate_out, "",
             "#ifndef VOICE_DATA_H", "#define VOICE_DATA_H", ""]
    table = []
    total = 0
    for key in keys:
        rate_in, samples = read_wav(os.path.join(WAV_DIR, key + ".wav"))
        samples = trim_silence(samples, rate_in)
        samples = compress(resample(high_pass(samples, rate_in, HIGH_PASS_HZ), rate_in, rate_out))
        codes, decoded = adpcm_encode(samples)
        data = pack(codes)
        total += len(data) + 2
        for name, payload in (("adpcm", data), ("pcm", decoded), ("orig", samples)):
            with open(os.path.join(BUILD_DIR, "%s.%s" % (key, name)), "wb") as bin:
                bin.write(bytes(payload))
        quality = snr_db(list(samples), list(decoded))
        lines.append("/// Фраза «%s»: %d отсчётов, %.2f с." % (key, len(codes), len(codes) / float(rate_out)))
        lines.append("static const uint8_t VOICE_%s[] PROGMEM = {" % key.upper())
        body = [len(codes) & 0xFF, (len(codes) >> 8) & 0xFF] + list(data)
        for n in range(0, len(body), 16):
            lines.append("    " + ", ".join("0x%02X" % b for b in body[n:n + 16]) + ",")
        lines.append("};")
        lines.append("")
        table.append(key)
        print("%-13s %5.2f с  %5d байт  искажения %4.1f дБ" % (key, len(codes) / float(rate_out),
                                                             len(data) + 2, quality))

    lines.append("#include <Arduino.h>")
    lines.append("")
    for key in table:
        lines.append("/// В наборе есть фраза «%s»." % key)
        lines.append("#define VOICE_HAS_%s 1" % key.upper())
    lines.append("")
    lines.append("/// Номера фраз: в том же порядке, что и в таблице VOICE_PHRASES.")
    lines.append("enum class Phrase : uint8_t")
    lines.append("{")
    names = []
    for key in table:
        name = "".join(part.capitalize() for part in key.split("_"))
        names.append(name)
        lines.append("    %s,   ///< Фраза «%s»" % (name, key))
    lines.append("    Count   ///< Число фраз")
    lines.append("};")
    lines.append("")
    lines.append("/// Фраза во флеше: данные и размер в байтах.")
    lines.append("struct VoicePhrase")
    lines.append("{")
    lines.append("    const uint8_t* data;   ///< Данные: длина и ниблы")
    lines.append("    uint16_t size;         ///< Размер данных, байт")
    lines.append("};")
    lines.append("")
    lines.append("static const VoicePhrase VOICE_PHRASES[] PROGMEM =")
    lines.append("{")
    for key in table:
        lines.append("    {VOICE_%s, sizeof(VOICE_%s)}," % (key.upper(), key.upper()))
    lines.append("};")
    lines.append("")
    lines.append("#endif")
    with open(HEADER, "w", encoding="utf-8", newline="\n") as out:
        out.write("\n".join(lines) + "\n")
    with open(os.path.join(BUILD_DIR, "keys.txt"), "w", newline="\n") as out:
        out.write("\n".join(table) + "\n")
    print("итого во флеше: %d байт (%.1f с), файл %s" % (total, total * 2.0 / rate_out,
                                                         os.path.relpath(HEADER, ROOT)))


if __name__ == "__main__":
    main()
