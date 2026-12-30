#!/bin/zsh
# Run after reboot to collect everything needed for the ACP6x DMIC bring-up.
set -u
cd "$(dirname "$0")/.."

echo "=== loaded ==="
kmutil showloaded 2>/dev/null | grep -i -E 'AMDACP6x|IOAudioFamily|AppleHDA' || true

echo
echo "=== ioreg personality ==="
ioreg -r -c AMDACP6xAudioDevice -l -w0 2>/dev/null | grep -E 'AMDACP6x|ACP|IOClass|IOProviderClass|"name"|IOProbeScore' || echo "(no AMDACP6xAudioDevice node)"

echo
echo "=== kernel log (AMDACP6xMic) ==="
log show --last boot --style compact --predicate 'eventMessage CONTAINS "AMDACP6xMic"' 2>/dev/null | tail -60 || true

echo
echo "=== audio devices ==="
./build/capture_test 2>&1 || true

echo
echo "=== recording 5 s from AMD ACP6x Digital Microphone ==="
./build/capture_test "AMD ACP6x" 5 mic_capture.wav 2>&1 || echo "(capture failed)"
ls -l mic_capture.wav 2>/dev/null || true
