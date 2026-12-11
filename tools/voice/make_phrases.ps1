# Синтез голосовых фраз для прошивки шлагбаума голосом Windows (по умолчанию Ирина).
#
#   .\tools\voice\make_phrases.ps1 [-Voice "Microsoft Irina Desktop"] [-Rate 0]
#
# Читает phrases.txt рядом со сценарием (строки «ключ = текст», UTF-8) и пишет
# WAV 16 кГц, 16 бит, моно в папку wav\. Сам сценарий должен быть в UTF-8 с BOM:
# иначе PowerShell 5.1 читает русский текст в другой кодировке.
# Rate — темп речи от −10 до 10; фразы в репозитории записаны с темпом 0.
param(
    [string]$Voice = "Microsoft Irina Desktop",
    [int]$Rate = 0
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Speech

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$lines = Get-Content -Encoding UTF8 -Path (Join-Path $here "phrases.txt")
$outDir = Join-Path $here "wav"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
Get-ChildItem -Path $outDir -Filter *.wav | Remove-Item

$synth = New-Object System.Speech.Synthesis.SpeechSynthesizer
try
{
    $synth.SelectVoice($Voice)
    $synth.Rate = $Rate
    $bits = [System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen
    $channel = [System.Speech.AudioFormat.AudioChannel]::Mono
    $format = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(16000, $bits, $channel)
    foreach ($line in $lines)
    {
        if ($line -notmatch "^\s*([A-Za-z_]+)\s*=\s*(.+?)\s*$")
        {
            continue
        }
        $key = $Matches[1]
        $text = $Matches[2]
        $path = Join-Path $outDir "$key.wav"
        $synth.SetOutputToWaveFile($path, $format)
        $synth.Speak($text)
        $synth.SetOutputToNull()
        $seconds = ((Get-Item $path).Length - 44) / 32000.0
        "{0,-13} {1,5:N2} с" -f $key, $seconds
    }
}
finally
{
    $synth.Dispose()
}
