# Soundstage

Soundstage is a standalone desktop listening experiment. Open a stereo WAV or AIFF, play it, and click a bar to inspect the sound that produced it. The bundled 12-second reference mix starts paused. It uses the same audio and analysis paths as an opened file.

Horizontal boundaries show estimated stereo extent. The vertical axis shows frequency on a logarithmic scale, and bar height shows the selected interval of spectral energy. Opacity follows relative level. Perspective shows an experimental estimate of perceptual depth. Each bar casts a shadow at its estimated position on the floor. Select a bar to trace its height down to the matching footprint.

## Run on an Apple Silicon Mac

The **Apple Silicon standalone** workflow builds an arm64 application for macOS 13 and newer. When a run succeeds, download its **Soundstage-macOS-arm64** artifact, extract the application archive, and open **Soundstage.app**. The development bundle uses an ad hoc signature. [GitHub Actions builds](https://github.com/tristandl/soundstage/actions/workflows/macos.yml)

To build locally, install Apple's command-line developer tools and CMake 3.22 or later. The first configure downloads the pinned JUCE 8.0.6 source archive and verifies its checksum.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build build --config Release --parallel 3
ctest --test-dir build -C Release --output-on-failure
open build/Soundstage_artefacts/Release/Soundstage.app
```

For an existing JUCE 8.0.6 checkout, pass `-DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE` at configure time. JUCE is a separately licensed dependency. [JUCE licence](https://github.com/juce-framework/JUCE/blob/8.0.6/LICENSE.md)

## Listen and experiment

- Choose **Open file...** or drop a two-channel WAV or AIFF onto the window. Press **Play** or Space, drag the timeline to seek, and use **Restart** or Home to return to the beginning.
- Click a bar or choose its ID in **Inspector**. Read the stereo boundaries, spectral interval, level, tracking confidence and individual depth cues.
- Drag **Sensitivity** above the stage to decide how much to show. At 50% the display admits sustained parts within 26 dB of the mix reference and shows up to six bars. The range runs from two prominent bars to ten including quieter sounds. The count shows visible bars and the current limit.
- In **Controls**, **Hold time** sets how long a missing part can keep its place as it fades (default one second). **Motion smoothing** sets the response time for placement, bandwidth, level and depth. At 0.32 seconds, a sustained change settles about 95% of the way in a second. **Camera elevation** starts at 35 degrees and **Floor shadow strength** can be dialled down to zero. All four controls and sensitivity are saved in presets and work on a paused passage.
- Open **Controls** to adjust cue weights independently, change perspective or viewing angle, tune opacity, switch between weighted frequency centre and dominant bin, or adjust the spectral energy interval. **Save**, **Load** and **Reset** let you compare settings between sessions.
- For a repeatable listening comparison, pause at a passage, set every depth weight to zero, and bring up one cue at a time. Compare the same section at instant, 100, 200, 500 and 1,000 ms lookahead. Listen for stable identity and depth before, during and after an onset.

## How the baseline works

| Stage | Implementation |
| --- | --- |
| Stereo analysis | Overlapping Hann-window STFTs, a nominal 15 ms hop, per-bin level balance, smoothed cross-spectra, magnitude-squared coherence and mid/side energy. |
| Grouping | Seed peaks on a log-frequency/pan grid. Soft local masks assign the original stereo-bin power to nearby groups. Stereo percentiles and coherence-informed spread produce separate left and right bounds. The default frequency interval contains the middle 80% of weighted energy. |
| Tracking | Associate groups with existing IDs using pan and log-frequency proximity. Smooth geometry and level, create tracks as needed, and fade unmatched tracks over 140 ms. |
| Display | Confirm brief detections over several hops, rank sustained relative level and protect visible parts against small ranking changes. A returning sound with similar pan and register can reclaim its fading bar. The stage and inspector use time-smoothed display measurements. The CSV exporter retains the detailed analysis. |
| Depth | Examine envelope decay and stereo diffuseness together, look for delayed rises after a trough, track changes in LF/HF energy fractions, and measure level against a decaying mix reference. Weighted cues and a display curve control depth. The reflection and delay values are hypotheses. Intrinsic register by itself contributes no spectral distance cue on a steady new track. |
| Lookahead | Keep a bounded queue of timestamped frames and refine the current object's reflection and delay hypotheses with evidence from the same tracked ID. Only whole future hops within the selected budget contribute. Instant mode uses the trailing analysis window and prior state. |

A stereo master admits multiple spatial interpretations. Coincident sources may merge, a harmonic source may split, and an amplitude envelope can resemble a reverb decay. A stereo delay can be attributed to a second object. The displayed direct and reflected powers are estimates rather than measurements of isolated signals. This baseline needs perceptual evaluation on real mixes and room recordings.

## Streaming, playback and timing

The core accepts one stereo hop at a time. Offline export and the desktop worker call the same implementation. File playback has separate audio and analysis readers. The audio producer fills a fixed stereo FIFO and converts sample rate only when the output device requires it. At matching rates it copies decoded stereo samples directly. The device callback consumes ready samples and clears any missing output. Analysis, disk I/O and object rendering run outside that callback.

The analysis reader stays close to the playback clock, with up to 3.5 seconds of history after seeking to initialise analysis and display state. A three-second rolling display history allows live sensitivity and motion edits while paused. A small scheduling reserve supplies timestamped frames to the renderer. Lookahead changes the evidence available for a frame. Frame selection follows the output clock with the device's reported latency subtracted during playback. The bottom status line shows FFT size, lookahead, average analysis time, displayed frame age, output block size, device latency and FIFO underruns. Device latency is a driver report. Frame age and FIFO underruns do not measure physical speaker/display delay or every possible hardware xrun.

The application targets 60 Hz rendering. Host delay compensation, AU, VST3 and live DAW input are future milestones.

## Repeatable validation

The CTest executable checks mono and panned placement, mono and diffuse extent, spectral centre and interval, separate simultaneous sources, relative opacity, track identity, release into silence, all five lookahead budgets, preservation of timestamps and independent depth weights.

Generate all 20 stereo fixtures and their manifest with Python 3 and NumPy. They cover wet/dry RMS matching, shared reflections, echoes, modulation, partial widths, register versus depth, transients and dense mixes. The room-microphone example uses a synthetic reflection sequence. The manifest records stimulus parameters, PCM gain, channel RMS and duration.

```sh
python3 tools/fixtures.py --suite fixtures
build/soundstage_analyse fixtures/04-rms-matched.wav 0 > instant.csv
build/soundstage_analyse fixtures/04-rms-matched.wav 200 > standard.csv
```

The optional final argument is lookahead in milliseconds. CSV rows contain the frame sample, time, track ID, geometry-independent measurements, default cue combination and tracking state. Timing statistics go to standard error. The final partial hop is zero-padded. For multi-configuration generators the CLI binary may be under `build/Release`.

Application code is in `src/app`. The reusable analysis API in `src/core/Analysis.h` has no GUI, playback or DAW dependencies.
