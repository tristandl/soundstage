# Soundstage

Soundstage is a standalone desktop listening experiment. Open a stereo WAV, AIFF or MP3, play it, and click a bar to inspect the sound that produced it. The bundled 12-second reference mix starts paused. It uses the same audio and analysis paths as an opened file.

The default **Frequency plane** maps stereo balance left to right and frequency bottom to top on a logarithmic scale. The blue field shows measured stereo energy before grouping. Coloured bars show the parts the tracker can follow. A small mark locates each part’s balance inside its stereo extent. By default the upper and lower edges follow the 90th and 10th energy percentiles with the selected motion smoothing. A narrow tone makes a thin mark and broadband material makes a taller bar.

Estimated distance softens the edges and shifts the colour toward grey. It does not move a sound up the frequency axis in the plane. **Perspective stage** offers the camera and floor shadows. In either view, opacity follows the current level of the part.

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

- Choose **Open file...** or drop a two-channel WAV, AIFF or MP3 onto the window. Press **Play** or Space, drag the timeline to seek, and use **Restart** or Home to return to the beginning.
- Click a bar or choose a part in **Inspector** to pin its label on the map. A “last seen” marker keeps its position when the tracker loses it. Choose **Auto-select** in the inspector to release the pin.
- Choose **Find percussion** to see the last two seconds of treble in three fixed lanes. Left and Right show filtered channel levels. Sides shows their half-difference, which cancels material identical in both channels. Strokes underneath the curves show rises within narrow frequency bands. This can reveal a pulse underneath steadier treble. These traces come from the decoded audio and remain available at every sensitivity setting.
- For a quiet panned shaker, start at **4–12 kHz** and switch between **Hear left**, **Hear sides** and **Full mix** while following the rhythm. The left and right buttons play the corresponding ear. The sides button plays the difference signal in both ears. Try **2–6 kHz** or **8–16 kHz** to check another register. Other instruments can share any band. Hiding the panel or opening another file restores the full mix.
- Drag **Sensitivity** to choose how much to show, from two bars to ten. The default is six. Higher sensitivity gives quieter parts that stand out within their own register more chance to appear. Crowded regions get lower priority when a different part competes for a slot.
- In **Controls → Stage view**, choose the frequency plane or perspective and adjust **Depth haze**. The plane’s **Stereo energy layer** can be shown under the bars, viewed alone or switched off. Sensitivity also sets how much low-level detail the layer reveals. The field represents left/right level balance per frequency bin.
- **Controls → Object stability** puts **Hold time** and **Motion smoothing** first. At the 1.5-second default, a missing bar keeps its shape and representative brightness for one second, then fades over half a second. Hold is adjustable from 0.25 to 4 seconds. Motion smoothing covers the spectral edges, stereo bounds, balance, depth and blue energy field. The default 0.32-second time constant settles a sustained change about 95% in one second. Level attacks remain quick, with a smoother release. The inspector’s RMS reading reports the current measurement.
- **Picture advance (ms)** trims the automatic sync by up to 500 ms in either direction. Use a positive value if the picture looks late, or a negative value if it looks early. The trim also works on a paused passage.
- **Opacity reference** defaults to the loudest active object. Choose **Fixed RMS level** to compare across time, starting at −10 dBFS. Levels at or above the reference reach full opacity. **Dynamic range**, **Opacity floor** and **Opacity curve** control how quieter parts appear. The inspector shows the stereo RMS estimate and the difference from the loudest active part.
- **Energy percentiles** sets the fraction of each group’s energy covered vertically (0.80 by default). **Custom height mapping** enables the pixel scale and limits. **Frequency centre** chooses the centre or dominant-bin marker.
- Scroll over the controls to move through the panel. Click or drag a slider to adjust it. **Save**, **Load** and **Reset** let you compare settings between sessions.

- For a repeatable listening comparison, pause at a passage, set every depth weight to zero, and bring up one cue at a time. Compare the same section at instant, 100, 200, 500 and 1,000 ms lookahead. Listen for stable identity and depth before, during and after an onset.

## How the baseline works

| Stage | Implementation |
| --- | --- |
| Stereo analysis | Overlapping Hann-window STFTs, a nominal 15 ms hop, per-bin level balance, smoothed cross-spectra, magnitude-squared coherence and mid/side energy. |
| Grouping | Seed local masks on a log-frequency/pan grid, reserving candidates across stereo positions and four frequency registers. Join continuous same-pan spectral regions before calculating energy percentiles. A recurring broadband treble region with directional energy can be tracked as one part per side. The inspector identifies it as a treble region. Only its measured share is removed from the remaining masks. The energy field retains bin evidence independently of the mask and display limits. Stereo percentiles and coherence-informed spread produce separate left and right bounds. The default frequency interval contains the middle 80% of weighted energy. |
| Tracking | Associate groups with existing IDs using pan and log-frequency proximity. Smooth geometry and level, create tracks as needed, and fade unmatched tracks over 140 ms. |
| Display | Use available lookahead to confirm sustained parts on their first measured frame. With insufficient lookahead, wait for evidence to arrive. Rank parts by mix level and prominence within their register, with a penalty for redundant coverage. A returning sound with similar pan and register can reclaim its fading bar. The stage and inspector share the selected display frame. The CSV exporter retains the detailed analysis. |
| Depth | Examine envelope decay and stereo diffuseness together, look for delayed rises after a trough, track changes in LF/HF energy fractions, and measure level against a decaying mix reference. Weighted cues and a display curve control depth. The reflection and delay values are hypotheses. Intrinsic register by itself contributes no spectral distance cue on a steady new track. |
| Lookahead | Keep a bounded queue of timestamped frames and refine the current object's reflection and delay hypotheses with evidence from the same tracked ID. Only whole future hops within the selected budget contribute. Instant mode uses the trailing analysis window and prior state. |

A stereo master admits multiple spatial interpretations. Coincident sources may merge, a harmonic source may split, and an amplitude envelope can resemble a reverb decay. A stereo delay can be attributed to a second object. The displayed direct and reflected powers are estimates rather than measurements of isolated signals. This baseline needs perceptual evaluation on real mixes and room recordings.

## Streaming, playback and timing

The core accepts one stereo hop at a time. Offline export and the desktop worker call the same implementation. File playback has separate audio and analysis readers. The audio producer fills a fixed stereo FIFO and converts sample rate only when the output device requires it. At matching rates it copies decoded stereo samples directly. The device callback consumes ready samples and clears any missing output. Analysis, disk I/O and object rendering run outside that callback.

The worker pre-analyses upcoming file audio and keeps recent history for seeking, signed trim and live display edits. Each display frame is dated at the measured time centroid of its windowed stereo energy. The player aligns it to the device’s timestamp for the first output sample, or uses the driver’s reported output latency when timestamps are unavailable. The picture advances between callbacks and follows the last buffered audio through pause and end of file. Lookahead changes how much future evidence can confirm the identity. The status line shows the timing source, selected frame age and FIFO underruns. Delays beyond the reported audio route, including a display’s presentation delay, may still need manual trim.

The application targets 60 Hz rendering. Host delay compensation, AU, VST3 and live DAW input are future milestones.

## Repeatable validation

The CTest executable checks mono and panned placement, mono and diffuse extent, spectral centre and interval, separate simultaneous sources, relative opacity, track identity, release into silence, all five lookahead budgets, preservation of timestamps and independent depth weights. Burst fixtures exercise onset dating across FFT sizes and sample rates. Additional checks cover broadband energy percentiles, fixed RMS calibration, the map’s release and hold behaviour, and a quiet panned percussion pattern against a louder centre.

Generate all 20 stereo fixtures and their manifest with Python 3 and NumPy. They cover wet/dry RMS matching, shared reflections, echoes, modulation, partial widths, register versus depth, transients and dense mixes. The room-microphone example uses a synthetic reflection sequence. The manifest records stimulus parameters, PCM gain, channel RMS and duration.

```sh
python3 tools/fixtures.py --suite fixtures
build/soundstage_analyse fixtures/04-rms-matched.wav 0 > instant.csv
build/soundstage_analyse fixtures/04-rms-matched.wav 200 > standard.csv
```

The optional final argument is lookahead in milliseconds. CSV rows contain the frame sample, time, track ID, geometry-independent measurements, default cue combination and tracking state. Timing statistics go to standard error. The final partial hop is zero-padded. For multi-configuration generators the CLI binary may be under `build/Release`.

Application code is in `src/app`. The reusable analysis API in `src/core/Analysis.h` has no GUI, playback or DAW dependencies.
