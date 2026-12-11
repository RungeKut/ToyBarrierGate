#!/bin/bash
# Симуляция скетчей на ПК: вместо платы — заглушка Arduino API с виртуальным временем.
#
# Основной скетч прогоняется в разных настройках: проверяются число шагов за ход, профиль
# разгона и торможения, расписание пауз, снятие обмоток и журнал Serial. Отдельно гоняется
# измерительная прошивка. Нужен g++ (в Windows подойдёт MinGW, например из Strawberry Perl).
#
# Запуск из любой папки:        tests/host/run.sh
# Другой компилятор:            CXX=/path/to/g++ tests/host/run.sh

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
CXX=${CXX:-g++}
CXXFLAGS=${CXXFLAGS:--std=c++11 -Wall -Wextra -Wformat=2 -D__USE_MINGW_ANSI_STDIO=1 -O1}

# В Windows исполняемый файл берёт libstdc++ из PATH. Пусть первой будет папка компилятора:
# иначе подтянется библиотека от другой версии GCC (в Git Bash она своя) и программа падает.
CXX_DIR=$(dirname "$(command -v "$CXX" 2> /dev/null)" 2> /dev/null)
if [ -n "$CXX_DIR" ] && [ -d "$CXX_DIR" ]
then
    PATH="$CXX_DIR:$PATH"
fi

BUILD=$(mktemp -d 2> /dev/null || mktemp -d -t shlakbaum)
trap 'rm -rf "$BUILD"' EXIT

# Путь для компилятора: нативному g++ в Windows нужна запись C:/..., а не /c/...
native()
{
    if command -v cygpath > /dev/null 2>&1
    then
        cygpath -m "$1"
    else
        printf '%s' "$1"
    fi
}

# build <тест> <скетч> <исполняемый файл> [флаги...] — собрать; предупреждения и ошибки в лог
build()
{
    local test=$1 sketch=$2 exe=$3
    shift 3
    local sources=()
    local src
    for src in $(extra_sources)
    do
        sources+=("$(native "$src")")
    done
    "$CXX" $CXXFLAGS -I "$(native "$HERE")" -I "$(native "$SKETCH_DIR")" \
        -DSKETCH_PATH="\"$(native "$sketch")\"" "${VOICE_DEFINE[@]}" \
        "$(native "$test")" "${sources[@]}" -o "$(native "$exe")" "$@" 2> "$exe.log"
}

SKETCH_DIR="$BUILD/tree/Shlakbaum"
SKETCH="$SKETCH_DIR/Shlakbaum.ino"
# Файлы скетча рядом с .ino и общая часть заглушки Arduino API; список берётся после копирования
extra_sources()
{
    ls "$SKETCH_DIR"/*.cpp "$HERE/Arduino.cpp"
}
# Образцы фраз для проверки декодера, если они построены; превью звука потом копируется назад
VOICE_DEFINE=()
if [ -f "$ROOT/tools/voice/build/keys.txt" ]
then
    cp -r "$ROOT/tools/voice/build" "$BUILD/voice"
    VOICE_DEFINE=("-DVOICE_BUILD_DIR=\"$(native "$BUILD/voice")\"")
fi
MEASURE="$BUILD/tree/extras/MeasureFirmware/src/MeasureFirmware.ino"
FAILED=0

# variant <имя> <sed-выражение или -> [флаги...]: собрать скетч с правкой и прогнать симуляцию
variant()
{
    local name=$1 expr=$2 warnings
    shift 2
    local src="$BUILD/variants/$name.ino"
    if [ "-" = "$expr" ]
    then
        cp "$SKETCH" "$src"
    else
        sed "$expr" "$SKETCH" > "$src"
        if cmp -s "$src" "$SKETCH"
        then
            echo "=== $name: ОШИБКА: выражение sed ничего не изменило в скетче"
            FAILED=$((FAILED + 1))
            return
        fi
    fi
    if ! build "$HERE/test_main.cpp" "$src" "$BUILD/$name.exe" "$@"
    then
        echo "=== $name: ОШИБКА КОМПИЛЯЦИИ"
        command grep -E "error|undefined" "$BUILD/$name.exe.log" | head -3
        FAILED=$((FAILED + 1))
        return
    fi
    warnings=$(command grep -c -E "warning" "$BUILD/$name.exe.log")
    echo "=== $name (предупреждений компилятора: $warnings)"
    if ! "$BUILD/$name.exe" > "$BUILD/$name.out"
    then
        FAILED=$((FAILED + 1))
    fi
    if [ "base" = "$name" ]
    then
        cat "$BUILD/$name.out"           # базовый вариант — с журналом и профилем шагов
    else
        command grep -E "FAIL|проверок" "$BUILD/$name.out"
    fi
}

# must_not_compile <имя> <sed-выражение>: скетч обязан не собраться
must_not_compile()
{
    local name=$1 expr=$2
    local src="$BUILD/variants/$name.ino"
    sed "$expr" "$SKETCH" > "$src"
    if build "$HERE/test_main.cpp" "$src" "$BUILD/$name.exe"
    then
        echo "=== $name: ОШИБКА: скетч собрался, а не должен"
        FAILED=$((FAILED + 1))
    else
        echo "=== $name: не собрался, как и должно ($(command grep -m1 -o -E "static assertion failed" \
            "$BUILD/$name.exe.log"))"
    fi
}

mkdir -p "$BUILD/tree/Shlakbaum" "$BUILD/tree/extras/MeasureFirmware/src" "$BUILD/variants"
# Скетчи копируются во временную папку: компилятору достаётся путь без кириллицы
cp "$ROOT/Shlakbaum/"* "$SKETCH_DIR/"
cp "$ROOT/extras/MeasureFirmware/src/MeasureFirmware.ino" "$MEASURE"
echo "компилятор: $CXX"

echo
echo "########## основной скетч, базовый вариант"
variant base - | tee "$BUILD/base.out"
HOLD_BOTH='s/HOLD_UP_WITH_COILS = false/HOLD_UP_WITH_COILS = true/; s/HOLD_DOWN_WITH_COILS = false/HOLD_DOWN_WITH_COILS = true/'
HOLD_UP='s/HOLD_UP_WITH_COILS = false/HOLD_UP_WITH_COILS = true/'
HOLD_DOWN='s/HOLD_DOWN_WITH_COILS = false/HOLD_DOWN_WITH_COILS = true/'
DIR_MINUS='s/ARM_UP_DIR = 1;/ARM_UP_DIR = -1;/'
NO_LOG='s/LOG_TO_SERIAL = true/LOG_TO_SERIAL = false/'

echo
echo "########## обмотки на паузах"
variant hold_both "$HOLD_BOTH"
variant hold_up_only "$HOLD_UP"
variant hold_down_only "$HOLD_DOWN"
variant hold_both_slow_loop "$HOLD_BOTH" -DSIM_LOOP_US=1000
variant release_both_slow_loop - -DSIM_LOOP_US=1000

echo
echo "########## направление, профиль хода, журнал, темп loop()"
variant dir_minus1 "$DIR_MINUS"
variant ramp_050 's/RAMP_FRACTION = 0.375f/RAMP_FRACTION = 0.5f/'
variant ramp_025 's/RAMP_FRACTION = 0.375f/RAMP_FRACTION = 0.25f/'
variant ramp_005 's/RAMP_FRACTION = 0.375f/RAMP_FRACTION = 0.05f/'
variant no_log "$NO_LOG"
variant slow_loop_300us - -DSIM_LOOP_US=300
variant slow_loop_1ms - -DSIM_LOOP_US=1000

echo
echo "########## сочетания"
variant hold_both_no_log "$HOLD_BOTH; $NO_LOG"
variant hold_both_dir_minus1 "$HOLD_BOTH; $DIR_MINUS"
must_not_compile ramp_060_must_not_compile 's/RAMP_FRACTION = 0.375f/RAMP_FRACTION = 0.6f/'

echo
echo "########## кнопка, режимы и звук"
if build "$HERE/test_modes.cpp" "$SKETCH" "$BUILD/modes.exe"
then
    echo "=== modes (предупреждений компилятора: $(command grep -c -E "warning" "$BUILD/modes.exe.log"))"
    for scenario in auto manual game sound
    do
        if "$BUILD/modes.exe" "$scenario" > "$BUILD/modes_$scenario.out"
        then
            command grep -E "проверок" "$BUILD/modes_$scenario.out"
        else
            echo "--- сценарий $scenario"
            command grep -E "FAIL|проверок" "$BUILD/modes_$scenario.out"
            FAILED=$((FAILED + 1))
        fi
    done
    if [ -f "$BUILD/voice/preview.wav" ]
    then
        cp "$BUILD/voice/preview.wav" "$ROOT/tools/voice/build/preview.wav"
    fi
else
    echo "=== modes: ОШИБКА КОМПИЛЯЦИИ"
    command grep -E "error|undefined" "$BUILD/modes.exe.log" | head -5
    FAILED=$((FAILED + 1))
fi

echo
echo "########## измерительная прошивка"
if build "$HERE/test_measure.cpp" "$MEASURE" "$BUILD/measure.exe"
then
    echo "=== measure (предупреждений компилятора: $(command grep -c -E "warning" "$BUILD/measure.exe.log"))"
    if "$BUILD/measure.exe" > "$BUILD/measure.out"
    then
        command grep -E "проверок|событий обмоток" "$BUILD/measure.out"
    else
        command grep -E "FAIL|проверок" "$BUILD/measure.out"
        FAILED=$((FAILED + 1))
    fi
else
    echo "=== measure: ОШИБКА КОМПИЛЯЦИИ"
    command grep -E "error|undefined" "$BUILD/measure.exe.log" | head -3
    FAILED=$((FAILED + 1))
fi

echo
if [ 0 -eq "$FAILED" ]
then
    echo "ИТОГ: все варианты пройдены"
else
    echo "ИТОГ: провалов — $FAILED"
fi
exit $((FAILED > 0))
