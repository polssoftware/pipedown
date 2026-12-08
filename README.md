# PIPEDOWN 1.0.0

Adaptive resonance suppressor by polS Software for Windows 10/11 x64.

## Install

Extract the Windows VST3 ZIP and copy the entire `PIPEDOWN.vst3` folder into
`C:\Program Files\Common Files\VST3`. Rescan VST3 plugins in your DAW.

## Controls

- **Tame** controls detection sensitivity and available cut. At 0% the signal
  passes through with only the selected quality mode's latency.
- **Focus** weights low mids, the full spectrum, or the upper mids and highs
  as you turn it from left to right. Choose **Frequency** in the menu under
  the knob to target a center frequency between 20 Hz and 20 kHz. Both modes
  keep their own knob setting.
- **Sharpness** changes the width of the applied attenuation. Low values
  spread cuts around nearby bins, while high values keep cuts close to each
  detected peak.
- **Speed** adjusts attack and release together.
- **Mix** blends the latency-aligned dry and wet signals. **Out** sets output gain.
- **Delta** monitors the signal removed by Tame before Auto Gain, Mix, and Out.
- **Auto Gain** applies slow level compensation of up to 4 dB to the wet signal.
- **Live** uses a shorter FFT window. **Studio** uses a window four times longer.
  The host receives the new reported latency when quality changes. PIPEDOWN
  briefly crossfades the two paths during the switch.
- **Power** bypasses processing while retaining the current latency and settings.
- The sun button changes the appearance and saves that preference for future editors.

Double-click a knob to reset it. Hold Shift while dragging for fine adjustments.
The gray trace is the input spectrum. The amber trace is applied gain reduction,
read against the right-hand scale.

At 48 kHz the latency is 1,024 samples (21.3 ms) in Live and 4,096 samples
(85.3 ms) in Studio. At 44.1 kHz the same windows give 23.2 ms and 92.9 ms.
Window sizes double above 48 kHz and double again above 96 kHz.

## Build from source

Install Visual Studio 2022 with Desktop development with C++, a Windows SDK,
and CMake 3.22 or newer. Run these commands from the directory containing
`CMakeLists.txt`:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target PIPEDOWN_VST3
```

CMake fetches JUCE 8.0.12 by default. For an offline build with an existing
JUCE checkout, add `-DJUCE_DIR="C:/path/to/JUCE"` to the configure command.
JUCE is an external dependency and is distributed under its own license.
See the build output in `build/PIPEDOWN_artefacts/Release/VST3`.

To build and run the processor and hosted VST3 checks:

```powershell
cmake --build build --config Release --target PIPEDOWN_VST3 SpectralTests
ctest --test-dir build -C Release --output-on-failure
```

To include your own WAV recordings in the test, run
`build/Release/SpectralTests.exe` with the absolute VST3 bundle path followed by
one or more absolute WAV paths.
