# Soundstage

Soundstage is a standalone desktop listening experiment. Open a stereo WAV, AIFF or MP3, play it, and click a bar to inspect the sound that produced it. The bundled 12-second reference mix starts paused. It uses the same audio and analysis paths as an opened file.

Use the selector above the map to switch between three views.

| View | Read the map |
| --- | --- |
| **Frequency plane** | Read stereo balance horizontally and frequency vertically. The blue field shows stereo energy before grouping. Each block sits at the part’s balance point. Its horizontal whisker shows stereo extent. |
| **Perspective stage** | Shaded faces and a floor shadow place each block on the pitched stage. Camera elevation changes how much space the floor occupies. |
| **Level & depth** | Frequency rises vertically. Each block sits at its estimated depth from near on the left to far on the right. Its width follows its RMS level in dB. The gold **2+** strip marks quarter octaves shared by at least two currently active, displayed groups. |

The solid body spans the middle 80% of the part’s weighted energy by default. Striped bands show where the group also carries quieter energy. Each stripe represents a measured quarter octave within 30 dB of the group’s strongest band and above −80 dBFS. Gaps between supported harmonics remain visible. The narrow frequency-colour stripe follows the Hz axis from amber through aqua to violet. The rest of the block keeps its part colour. Both the band profile and percentile edges follow the motion smoothing control.

## Run on an Apple Silicon Mac

For frequent testing, build from a Git checkout on the Mac where you listen. Install Apple’s command-line developer tools once with `xcode-select --install` if needed. Run the launcher from the repo directory.

```sh
./tools/run-mac
```

The launcher uses CMake on your PATH (3.22 or later required). If the command is missing, it downloads Kitware’s CMake 4.5.1 for Mac (93 MB), verifies its SHA-256 checksum and keeps a private copy in `build-tools/` for future runs.

The first run also downloads the pinned JUCE 8.0.6 source, verifies its checksum and builds Soundstage. Later runs reuse the build directory and recompile changed code. Quit Soundstage when you finish testing. To try a build that was pushed to GitHub, use `git pull --ff-only && ./tools/run-mac`. A locally compiled app can launch directly. This workflow works without an Apple Developer membership.

For an existing JUCE 8.0.6 checkout, pass `-DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE` when first configuring CMake. To run the test suite locally, use `cmake --build build --config Release --parallel 3` followed by `ctest --test-dir build -C Release --output-on-failure`. [JUCE licence](https://github.com/juce-framework/JUCE/blob/8.0.6/LICENSE.md)

### Downloadable builds with Apple notarization

GitHub Actions builds and tests the app for Apple Silicon on macOS 13 or later. The regular **Soundstage-macOS-arm64** artifact uses an ad hoc signature. For a download that Gatekeeper can verify, set up the **macos-signing** GitHub environment once. This requires Apple Developer Program membership. [GitHub environment settings](https://github.com/tristandl/soundstage/settings/environments)

1. Obtain a **Developer ID Application** certificate for your team. In Keychain Access on your Mac, export the identity and its private key together as a password-protected `.p12`. [Apple’s Developer ID guide](https://developer.apple.com/developer-id/)
2. In the **macos-signing** environment, select **main** as the allowed deployment branch and enter the following environment secrets. For unattended builds, leave required reviewers off.

   | Environment secret | Value |
   | --- | --- |
   | `DEVELOPER_ID_P12_BASE64` | The exported identity, base64 encoded. On the Mac, `base64 -i /path/to/signing.p12 \| pbcopy` copies it for pasting into the secret field. |
   | `DEVELOPER_ID_P12_PASSWORD` | The password used during export. |
   | `APPLE_ID` | Apple Account email with notarization access for the team. |
   | `APPLE_TEAM_ID` | The ten-character Team ID from your developer account. |
   | `APPLE_APP_SPECIFIC_PASSWORD` | An app-specific password generated for notarization in the Apple Account’s **Sign-In and Security** settings. |

3. Open **Actions → Apple Silicon standalone → Run workflow**, select **main** and check **Create an Apple-notarized download from main**. For automatic signing of every push to **main**, set the **repository variable** `NOTARIZE_MAIN_BUILDS` to `true` under **Settings → Secrets and variables → Actions → Variables**. [Workflow](https://github.com/tristandl/soundstage/actions/workflows/macos.yml)
4. Download **Soundstage-macOS-arm64-notarized** from the successful run. Unzip the artifact and its inner archive, then open **Soundstage.app**. The signing job waits for Apple’s acceptance, staples the ticket to the app and checks it with Gatekeeper before uploading.

## Identify the parts in a recording

Open a stereo file and wait for the local scan. **In song** counts the rows across the recording, excluding hidden parts. Scroll the **Parts** list to reach all of them. **On stage** counts current and briefly held matches, subject to Sensitivity. Outlines are counted separately. Seeing six boxes in a song with 17 parts is normal.

**Detected** counts the scan results. **Merged** counts extra detections combined into visible rows for the whole song. **Hidden** counts rows you can restore. Renaming by itself keeps the same number of parts. Splits and new passage-only parts can add rows. Use **Recover…** to see where a detection went before changing any names.

- **Show all** bypasses the sensitivity limit. An outline marks the last position or a measured example when the detector has no current match. Selected, soloed and muted parts keep a position even with Show all off. A spectral selection can still pick up audio while the tracker has no confident match.
- **Solo** adds a part to the group you hear. Click **Off** to remove just that part. **Mute** takes a part out of the mix. Mute as many as you like. On the same row, turning one on clears the other. Muted boxes turn grey. While any solos are active, everything outside the solo group turns grey and the solos take priority. Releasing the last solo returns to the remaining mutes. **Full mix** clears both groups. Playback choices are temporary.
- Click a name to locate the part. Click its time to jump to a measured example. Both actions leave your solos and mutes alone. If playback is paused, press **Play** to hear the selection.
- Double-click the name or choose **Name…** to label a part. A question mark marks a guess. **Merge…** combines several sounds, keeping their separate stereo and spectral profiles. A merged solo uses the same union as soloing those rows together. Giving two rows the same name offers **Merge**, **Keep separate** or **Cancel**.
- Choose **Split…** to try separating two sounds in one part. You can listen before you change anything.
- **… → Hide part** removes a false detection. **Recover…** lists hidden rows and shows which row contains each original detection. Pick one to pull it out of a merge or reassemble its split pieces without discarding unrelated edits. Check **Other bass and low sounds** for additional low-frequency candidates when available. **Undo** and **Redo** let you compare corrections. The last 32 edits can be undone.

### Assign a sound for one passage

If a Horns solo catches an organ tail in the intro, you can send that sound to Organ just for the intro.

1. Right-click the **Horns** box, or select its row and click **Assign here…**. The song waits at the playhead. You can also open the editor from the row’s **…** menu.
2. Choose **Organ** in **Move to**, or choose **New part…** and type a name to create a row that exists only during the passage.
3. The initial selection covers four seconds around the playhead. Drag across the source waveform to narrow it. To mark the intro, pause where it ends and choose **Start to here**. You can also type start and end times in seconds or minutes and seconds. For a long selection, check the duration at the bottom. **Hear start** and **Hear end** move the four-second listening loop to either boundary.
4. Click **Source** to hear what the Horns mask picks up. With an existing destination, **Before** and **After** compare the Organ solo at the same point in the loop. Only the highlighted interval changes. **Assign passage** saves the edit. **Cancel** and Escape leave the layout untouched.
5. During playback, **Assigned here** marks the destination. An outline keeps it clickable even in a gap in the scan. **Outside range** means the source row has no material assigned at that time. Use **… → Jump to passage** to revisit a range or **Undo** to reverse the edit.

The edit moves the selected row’s entire spectral selection during that interval, including earlier splits and merges. The stage, Solo, Mute and WAV export use the same time ranges. If the source was soloed, its solo follows the destination. The audio windows overlap briefly at the edges. Later horn phrases keep their original assignment. The edit leaves the recording and the instrument detector unchanged. If two instruments occupy the same box at the same time, try **Split…** first.

### Try a split by ear

1. Select a row in **Parts** and click **Split…**. **Timing** scans that solo across the whole recording, even if the two sounds share a stereo position. The main song waits at your position. Cancel to stop the scan.
2. Look for passages where A and B take turns in the two activity lanes. Each lane is scaled to its own peak. Click the graph to move the four-second listening loop, or use the menu to choose **Focus on A**, **Focus on B**, **Compare** or **Playhead**.
3. Click **Original**, **Hear A** and **Hear B** to compare the same phrase without losing the beat. The percentages show the energy share of each preview in this loop. They measure neither confidence nor activity across the whole recording.
4. Choose **Keep split** to create two rows for the whole song. Both inherit the original solo or mute. Rename them after listening. **Cancel** or Escape leaves the layout untouched. **Undo** reverses a saved split. **Merge…** can rejoin the two rows.

**How timing works.** Soundstage collects the selected part’s frequency content about every 30 ms. It learns two recurring spectra using non-negative matrix factorisation, then estimates how strongly each pattern is playing throughout the song. In an overlap, both parts can receive some of the same frequency. A sound’s low and high partials can stay together even if another sound sits between them. The activity estimates follow seeks and feed the stage, Solo, Mute and WAV exports. The profiles and timing estimates are saved with the edits.

The editor offers a timing split only when both patterns stand out repeatedly. A part that changes tone or pitch can also produce two patterns. Listen for that before keeping the split. Sounds that always play in lockstep or have the same spectrum may remain together. Each detection supports one timing split. The scan runs locally when you open the editor.

**Manual splits.** **Frequency** and **Stereo position** are available during the scan, on timing children and when there is no clear timing split, provided the example has enough spread. These modes use the current loop to suggest a fixed divider. Drag the line to adjust it. Frequency sends lower sounds to A and higher sounds to B. Stereo position divides sounds by their measured balance, so both can sit to the right of centre. **Reset split** returns to the suggested divider.

### Save audio and edits

Open **Parts → Save…** to export the selected part, all listed parts, or the mix with current mutes. You can also use **… → Export WAV…** on any row. A batch creates a new folder with numbered files and a **Parts.json** layout. Mute and Solo do not filter the batch. Hidden parts are skipped.

Each stereo WAV spans the full recording at its original sample rate, in 32-bit floating point. Drop the files at the same start time in a DAW. The listening boost is omitted. Each mask is applied independently, so shared sounds can occur in more than one WAV. Adding every stem together can change the balance. A stem and its complementary muted mix reconstruct the source.

**Save part edits…** writes a portable JSON file with names, search list, passage assignments, merges, splits, hidden rows and undo history. Open the original recording or an exact copy and choose **Load part edits…**. The layout contains no audio. Version 0.14 or later is needed to read timing splits. Loading asks before replacing your edits.

Soundstage also saves edits locally for each recording. On Mac they live in `~/Library/Application Support/Soundstage/Parts/`. The recording stays untouched. Moving, renaming or replacing it starts a fresh local layout. Use a portable edits file to transfer your work. The built-in reference mix keeps changes for the current session unless you export them.

## Listen and experiment

- Choose **Open file...** or drop a two-channel WAV, AIFF or MP3 onto the window. Press **Play** or Space, drag the timeline to seek, and use **Restart** or Home to return to the beginning.
- **Stable parts** is the default when you open a song. Each recurring sound keeps its identity and colour. The box follows its measured pan, frequency range, depth and level. It fades away when the part stops and returns when the sound comes back. A pinned part remains as an outline during a gap.
- Use **Live tracking** beside the view selector (or **Controls → Object stability → Bar positions**) to see sounds moving around the mix or explore sounds the scan couldn’t identify. Both modes support all three camera views. In **Level & depth**, width still responds to loudness.
- Click a stable box to add or remove its estimated sound from the solo group. You can also use **Solo part** for the current Inspector selection. The transport shows which part is soloed and any audition boost for a quiet part (up to 12 dB). Stereo peaks are limited together. If paused, press **Play** to listen. Solo follows seeks while the display continues to analyse the full mix.
- The scan checks roughly 120 ms of changes in pitch, level and stereo position to link overtones to the note they follow. If a sub attack arrives while a bass note’s upper harmonics stay steady, some of that low energy can go to a separate part. The display follows the grouped frequencies. Solo, Mute and WAV export use the same sequence of measured bins. They fall back to the part’s average profile where local evidence is missing. Expect some bleed or missing notes when two instruments share pitch, timing and stereo position.
- Every 512 output samples, the experimental solo looks up the scan at the centre of its 2,048-sample Hann window. It interpolates between adjacent observations, applies the stereo and spectral mask and respects each manual split. Playback uses source time for the lookup across seeks and sample-rate changes. The scan runs locally and adds no playback delay.
- Click a bar in Live tracking or choose a part in **Inspector** to pin its label on the map. In Live tracking, a “last seen” marker keeps its position when the tracker loses it. Choose **Auto-select** in the inspector to release the pin.
- Choose **Find percussion** to see the last two seconds of treble in three fixed lanes. Left and Right show filtered channel levels. Sides shows their half-difference, which cancels material identical in both channels. Strokes underneath the curves show rises within narrow frequency bands. This can reveal a pulse underneath steadier treble. These traces come from the decoded audio and remain available at every sensitivity setting.
- For a quiet panned shaker, start at **4–12 kHz** and switch between **Hear left**, **Hear sides** and **Full mix** while following the rhythm. The left and right buttons play the corresponding ear. The sides button plays the difference signal in both ears. Try **2–6 kHz** or **8–16 kHz** to check another register. Other instruments can share any band. Hiding the panel or opening another file restores the full mix.
- Drag **Sensitivity** left to narrow the stage to as few as two boxes. **Stable parts** defaults to ten slots. At maximum it shows every active or fading match, even in a mix with more than ten parts. When space is tight, the selected sound gets priority, followed by level, prominence relative to each sound’s usual level and continuity. **Live tracking** allows two to ten bars with six by default.
- In **Controls → Stage view**, adjust **Depth haze**, set **Frequency colour** to **Part colours only** to hide the stripe, or adjust **Pan spread**. At 1× the screen shows the measured balance on a constant-power pan scale. The 2× default expands moderate offsets while keeping centre and hard pan fixed. The inspector always reports the measured value. The plane’s **Stereo energy layer** can be shown under the bars, viewed alone or switched off. Sensitivity also sets how much low-level detail the layer reveals. The field represents left/right level balance per frequency bin.
- **Search list…** changes which instruments the scan looks for. Enter any number of names separated by commas or line breaks. Editing the search list reuses the scan and can change which sounds match. Use **Parts → Name…** for a correction that keeps the current detection.
- **Find a part…** lists the available passages and any unmatched search terms. Click an entry to jump to it. In Stable parts the menu includes your corrections.
- A question mark indicates a guess. The scan uses pitch, rhythm, harmonic structure, stereo position and spectral shape. Try names such as maracas, low sabar, bass guitar, organ and horns. Left/right and low/high qualifiers help distinguish similar parts. Unnamed sounds such as **L 3.8k** show their typical stereo position and frequency. One instrument can produce several sounds and instruments that overlap can share a box. A name without enough evidence stays unmatched.
- In **Live tracking**, **Inspector → Name…** still uses the current sound as a training example for future suggestions. Switch to **Parts** for song-specific edits.
- Use **Controls → Save…** to keep the list and its examples in a preset. **Load…** restores them, including lists from older six-candidate presets. The Inspector’s confirmed assignments follow the current tracking pass. Later passes use the saved examples.
- In **Level & depth**, width varies linearly over the selected dB range up to the level reference. The width key shows the midpoint of that range. Opacity retains its own floor and curve.
- **Controls → Object stability** puts **Hold time** and **Motion smoothing** first. At the 1.5-second default, Stable parts releases brightness between hits and removes the box after 1.5 seconds without a match. Live tracking holds a missing bar for one second, then fades it over half a second. Hold is adjustable from 0.25 to 4 seconds. Motion smoothing covers the spectral edges, stereo bounds, balance, depth and blue energy field. The default 0.32-second time constant settles a sustained change about 95% in one second. Level attacks remain quick, with a smoother release. The inspector’s RMS reading reports the current measurement.
- **Picture advance (ms)** trims the automatic sync by up to 500 ms in either direction. Use a positive value if the picture looks late, or a negative value if it looks early. The trim also works on a paused passage.
- **Level reference** defaults to the loudest active object. Choose **Fixed RMS level** to compare across time, starting at −10 dBFS. Levels at or above the reference reach full opacity. **Dynamic range**, **Opacity floor** and **Opacity curve** control how quieter parts appear. The inspector shows the stereo RMS estimate and the difference from the loudest active part.
- **Energy percentiles** sets the fraction of each group’s energy covered vertically (0.80 by default). **Custom height mapping** enables the pixel scale and limits. **Frequency centre** chooses the centre or dominant-bin marker.
- Scroll over the controls to move through the panel. Click or drag a slider to adjust it. **Save**, **Load** and **Reset** let you compare settings between sessions.

- For a repeatable listening comparison, pause at a passage, set every depth weight to zero, and bring up one cue at a time. Compare the same section at instant, 100, 200, 500 and 1,000 ms lookahead. Listen for stable identity and depth before, during and after an onset.

## How the baseline works

| Stage | Implementation |
| --- | --- |
| Stereo analysis | Overlapping Hann-window STFTs, a nominal 15 ms hop, per-bin level balance, smoothed cross-spectra, magnitude-squared coherence and mid/side energy. |
| Grouping | Seed local masks on a log-frequency/pan grid, reserving candidates across stereo positions and four frequency registers. Join continuous same-pan spectral regions before calculating energy percentiles. Link resolved harmonic series by spacing, stereo balance and recent motion. Sparse notes require additional support. A pair alone requires strong envelope correlation and two resolved peaks. Nearby notes can share a low bin, with excess attack energy available to the remaining groups. A recurring broadband treble region with directional energy can be tracked as one part per side. The inspector identifies it as a treble region. Only its measured share is removed from the remaining masks. The energy field retains bin evidence independently of the mask and display limits. Stereo percentiles and coherence-informed spread produce separate left and right bounds. The default frequency interval contains the middle 80% of weighted energy. |
| Tracking | Associate groups with existing IDs using pan and log-frequency proximity. Smooth geometry and level, create tracks as needed, and fade unmatched tracks over 140 ms. |
| Display | Use available lookahead to confirm sustained parts on their first measured frame. With insufficient lookahead, wait for evidence to arrive. Rank parts by mix level and prominence within their register, with a penalty for redundant coverage. A returning sound with similar pan and register can reclaim its fading bar. The stage and inspector share the selected display frame. The CSV exporter retains the detailed analysis. |
| Instrument suggestions | A separate local reader scans the full song for recurring groups with similar spectra and stereo positions. The scan measures sustain, spectral movement, harmonic support and repeating high-frequency accents. The names in the mix list and any saved examples rank these groups. A suggested passage must match a measured box at that time and clear a margin over competing names. Overlapping instruments in the stereo mix can remain ambiguous. |
| Depth | Examine envelope decay and stereo diffuseness together, look for delayed rises after a trough, track changes in LF/HF energy fractions, and measure level against a decaying mix reference. Weighted cues and a display curve control depth. The reflection and delay values are hypotheses. Intrinsic register by itself contributes no spectral distance cue on a steady new track. |
| Lookahead | Keep a bounded queue of timestamped frames and refine the current object's reflection and delay hypotheses with evidence from the same tracked ID. Only whole future hops within the selected budget contribute. Instant mode uses the trailing analysis window and prior state. |

A stereo master admits multiple spatial interpretations. Coincident sources may merge, a harmonic source may split, and an amplitude envelope can resemble a reverb decay. A stereo delay can be attributed to a second object. The displayed direct and reflected powers are estimates rather than measurements of isolated signals. This baseline needs perceptual evaluation on real mixes and room recordings.

## Streaming, playback and timing

The core accepts one stereo hop at a time. Offline export and the desktop worker call the same implementation. File playback has separate audio and analysis readers. The audio producer fills a fixed stereo FIFO and converts sample rate only when the output device requires it. At matching rates it copies decoded stereo samples directly. The device callback consumes ready samples and clears any missing output. Analysis, disk I/O and object rendering run outside that callback.

The worker pre-analyses upcoming file audio and keeps recent history for seeking, signed trim and live display edits. Each display frame is dated at the measured time centroid of its windowed stereo energy. The player aligns it to the device’s timestamp for the first output sample, or uses the driver’s reported output latency when timestamps are unavailable. The picture advances between callbacks and follows the last buffered audio through pause and end of file. Lookahead changes how much future evidence can confirm the identity. The status line shows the timing source, selected frame age and FIFO underruns. Delays beyond the reported audio route, including a display’s presentation delay, may still need manual trim.

The application targets 60 Hz rendering. Host delay compensation, AU, VST3 and live DAW input are future milestones.

## Repeatable validation

The CTest executable checks mono and panned placement, mono and diffuse extent, spectral centre and interval, separate simultaneous sources, relative opacity, track identity, release into silence, all five lookahead budgets, preservation of timestamps and independent depth weights. Burst fixtures exercise onset dating across FFT sizes and sample rates. Additional checks cover broadband energy percentiles, fixed RMS calibration, the map’s release and hold behaviour, a quiet panned percussion pattern against a louder centre, shared energy between a harmonic series and a separate tone, candidate filtering, and the pan and level display scales. Stability checks cover duplicate measurements, short and long gaps, paused playback, sensitivity and seeking. The part-finder test scans a stereo mix with a late-entering rhythmic shaker, swaps the channels and checks the suggested time, side and box without a labelled example. Additional fixtures cover twelve independent sounds with an unknown search term, ranking when slots run out and two horn phrases separated by an unrelated sound in the same register. Editing tests cover hidden and restored sounds, collision detection, persistence, undo and redo, split geometry, merged energy and two notes separated by stereo or frequency masks. Temporal tests compare matching and opposing envelopes at the same harmonic ratio, then follow a synthetic bass line through an overlapping harmonic voice and repeated sub attacks. They check leakage, harmonic retention, seeking, manual cuts and reconstruction from a stem plus its muted mix. The timing fixture starts with two centred sounds playing together, then gives each separate entries. It checks their interleaved partials during the opening, a shared 750 Hz component, switching output rates, recombining both solos and declining a split when the spectra move in unison.

Generate all 20 stereo fixtures and their manifest with Python 3 and NumPy. They cover wet/dry RMS matching, shared reflections, echoes, modulation, partial widths, register versus depth, transients and dense mixes. The room-microphone example uses a synthetic reflection sequence. The manifest records stimulus parameters, PCM gain, channel RMS and duration.

```sh
python3 tools/fixtures.py --suite fixtures
build/soundstage_analyse fixtures/04-rms-matched.wav 0 > instant.csv
build/soundstage_analyse fixtures/04-rms-matched.wav 200 > standard.csv
```

The optional final argument is lookahead in milliseconds. CSV rows contain the frame sample, time, track ID, geometry-independent measurements, default cue combination and tracking state. Timing statistics go to standard error. The final partial hop is zero-padded. For multi-configuration generators the CLI binary may be under `build/Release`.

Application code is in `src/app`. The reusable analysis API in `src/core/Analysis.h` has no GUI, playback or DAW dependencies.
