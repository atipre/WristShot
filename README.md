
<div align="center">

<pre>
██╗    ██╗ ██████╗  ██╗ ███████╗ ████████╗ ███████╗ ██╗  ██╗  ██████╗  ████████╗
██║    ██║ ██╔══██╗ ██║ ██╔════╝ ╚══██╔══╝ ██╔════╝ ██║  ██║ ██╔═══██╗ ╚══██╔══╝
██║ █╗ ██║ ██████╔╝ ██║ ███████╗    ██║    ███████╗ ███████║ ██║   ██║    ██║&#32;&#32;&#32;
██║███╗██║ ██╔══██╗ ██║ ╚════██║    ██║    ╚════██║ ██╔══██║ ██║   ██║    ██║&#32;&#32;&#32;
╚███╔███╔╝ ██║  ██║ ██║ ███████║    ██║    ███████║ ██║  ██║ ╚██████╔╝    ██║&#32;&#32;&#32;
 ╚══╝╚══╝  ╚═╝  ╚═╝ ╚═╝ ╚══════╝    ╚═╝    ╚══════╝ ╚═╝  ╚═╝  ╚═════╝     ╚═╝&#32;&#32;&#32;
</pre>

</div>

<p align="center">
  <img alt="Raspberry Pi" src="https://img.shields.io/badge/raspberrypi-%23A22846.svg?style=for-the-badge&amp;logo=raspberrypi&amp;logoColor=white">
  <img alt="PlatformIO" src="https://img.shields.io/badge/platformio-%23000.svg?style=for-the-badge&amp;logo=platformio&amp;logoColor=F5822A">
</p>

## Overview

Firmware for the Purdue Proton (RP2350B), MPU-6050 IMU over I2C0, and MSP2202 /
ILI9341 TFT over SPI0. The installed flex/bend sensor gates each shot capture.

## Regular views and shot control

Live, rotation, and history views are available through USB Serial Monitor:

| Control | Behavior |
| --- | --- |
| `l` + Enter | Live acceleration, angular velocity, counts, and Z acceleration history |
| `r` + Enter | X/Y/Z rotation gauges; entering zeros the relative angles |
| `h` + Enter | Latest 20 shot averages and SD storage status |
| GP26 button | Arm a shot from either regular view or the previous results |

To capture an attempt:

1. Press and release GP26 once.
2. Hold the flex sensor straight and IMU still until the LCD and monitor say
   **READY - WAITING FOR BEND**. A one-second quiet window estimates gyro bias.
3. Bend the sensor. Its filtered ADC reading must stay **below 1000 for 50 ms**.
   Recording starts automatically; the LCD and monitor say **RECORDING**.
4. Return the sensor toward straight. Its reading must stay **above 1180 for
   50 ms**. Capture finishes, the LCD shows results and traces, and a brief
   shot-complete chime plays after the SD save attempt.
5. Press GP26 again to arm another attempt. Results stay visible until another
   attempt or a regular view is selected.

Pressing GP26 during preparation, waiting, or recording cancels that attempt.
`l`, `r`, and `h` remain available before and after capture; during an active attempt
these commands are ignored so the shot status stays visible. Returning to a
regular view preserves the shot history and statistics.

The thresholds are initial settings based on flex-sensor calibration:
straight around 1216-1252 counts, bent down to 541-624. A five-sample median rejects
brief ADC spikes; distinct start/return thresholds prevent chatter. The flex
sensor replaces the schematic's FSR and measures bending, not grip pressure.

## Results, statistics, and graphics

Results describe the **flex-defined capture interval**, not a verified ball-release
instant or a make/miss classification:

- Duration, from the first sustained bend crossing to the first sustained return.
  The 50 ms confirmation periods are not added to the reported duration.
- Peak magnitude of gyro rotation, plus absolute peak X/Y/Z rates. Capture metrics
  subtract the gyro bias measured while preparing this attempt.
- Time from capture start to the rotation peak.
- Peak acceleration magnitude in g, **including gravity**.
- Completed capture count for the current powered session. The result's `LAST`
  row shows average duration over the latest 20 completed shots, including saved
  shots from previous powered sessions.
- Duration variation: population standard deviation divided by mean duration
  over the latest 20 shots, shown as a percentage after at least two captures.
  This is a descriptive variability measure, not a shooting-quality score.
- Sample counts, missing IMU reads, irregular sampling intervals, and a warning
  when an axis approaches its configured measurement range.

The result graph overlays filtered flex counts (cyan) and bias-corrected rotation
speed magnitude (green). Each curve uses its own vertical scale. Small time bins
preserve flex minima/maxima and rotation peaks; start/end markers identify the
measured interval. Up to 200 ms before the bend and the 50 ms return-confirmation
period are included in the trace, but excluded from the interval's metrics.

All six IMU values, raw/filtered flex, timestamps, and read-validity flags are
stored in RAM for the most recent attempt. They are replaced on the next attempt.
The SD card retains summaries of the latest 20 completed shots. Full motion
traces and graph data are not stored on the card.

## SD shot history

The card is accessed over software SPI using the existing breadboard wiring:
GP24 MISO, GP25 CS, GP27 MOSI, and GP30 clock. The SD clock was moved off GP26,
which remains the shot button; the original schematic still shows GP26.
The LCD continues to use its separate SPI0 interface.

At startup the firmware reads the card type and capacity from its CSD register,
then mounts an existing FAT12, FAT16, or FAT32 filesystem using FatFs. Both
standard-capacity SDSC cards (byte addressing) and SDHC/SDXC cards (block
addressing) are supported. The filesystem must use 512-byte sectors. exFAT and
MMC cards are not supported. The firmware never formats the card or assumes its
capacity from a label or an erase-block size. Insert the card before startup.

Each completed shot is saved once, after acquisition stops. The 21st shot
replaces the oldest summary, and averages use the current window of up to 20.
Press `h` in Serial Monitor to see average duration, average peak angular speed,
average peak acceleration (including gravity), average X/Y/Z angular-speed
peaks, and duration variation. Variation appears after two shots. The `l` and `r`
views and GP26 arm/cancel/next behavior remain available.

Files are kept inside the card's `WRIST` directory:

- `SHOTS.CSV`: the current window in chronological order, with one header and
  at most 20 rows. Fields include session ID, shot number within that session,
  milliseconds since boot, duration, time to the angular-speed peak, peak speed,
  peak acceleration, X/Y/Z peaks, sample count, missing samples, timing gaps,
  largest sample interval, flex limits, and the range-limit flag.
- `HIST0.BIN` and `HIST1.BIN`: alternating, versioned snapshots with CRC32.
  Each snapshot is 1,308 bytes. The newest valid snapshot restores the window
  after reset; the previous snapshot provides a fallback if one is damaged.
  CSV is regenerated from the restored history. Filesystem allocation uses
  additional space beyond the file payloads.

A new session ID is selected after startup from the most recently saved session.
There is no wall-clock timestamp; `session_ms` is elapsed time since boot. Files
have a fixed filesystem date because no real-time clock is configured.

The result screen displays `SAVING`, `SD SAVED`, `CSV ERR`, or `RAM ONLY`.
The history view and Serial Monitor show capacity, filesystem type, storage
errors, and the number of unsaved records in the window. A binary snapshot can
be saved even if CSV export fails; this is reported separately. Saving completes
only after closing/flushing the snapshot. Wait for the save result before
resetting or removing power. Alternating files reduce the impact of an
interrupted save but do not make FAT metadata or the SD card power-failure-proof.

If the card is absent, incompatible, full, or fails during a save, acquisition
continues and the rolling window remains available in RAM. Unsaved records are
lost on reset. Restart with a working card to retry initialization. Cancelled
and failed captures are never added. If both snapshot files are damaged, they
are left untouched and storage is disabled for that boot; copy them off the
card before removing the damaged files to start a new history.

Cancelled attempts, missing neutral preparation, a 30-second wait with no bend,
a missing return within 5 seconds, a bend interval under 100 ms, ADC rail readings,
major sampling gaps, and unusable IMU data produce **CAPTURE STOPPED** and do not
increment the completed count. More than 5% missing IMU reads rejects the result;
smaller losses remain flagged. A read outage or acquisition gap over 50 ms stops
the attempt. Remaining timing intervals above 7 ms are reported as timing gaps.

Thresholds and capture limits are in `include/shot.h`; preparation, button debounce,
and recording logic are in `src/shot.c`. These initial settings need validation
with real wrist-mounted attempts.

## Wiring

| Signal | Proton connection |
| --- | --- |
| IMU SDA / SCL | GP4 / GP5, I2C0 |
| TFT CS | GP17 |
| TFT SCK / SDI-MOSI | GP18 / GP19, SPI0 |
| TFT DC-RS | GP20 |
| TFT RESET | GP21 |
| TFT LED | GP22 |
| Shot arm/cancel/next | GP26 onboard button, active high |
| SD MISO / CS / MOSI / SCK | GP24 / GP25 / GP27 / GP30, software SPI |
| Flex/bend divider output | GP40, ADC0 |
| Speaker PWM output | GP31, through the input filter/coupling network to the LM386 |
| IMU, flex divider, TFT, and SD power / ground | 3.3 V / GND |
| LM386 amplifier power / ground | 5 V / GND |
| TFT SDO-MISO | Unconnected; display writes only |

GP22 also drives the Proton's red user LED, which lights with the TFT backlight.
The unused haptic-enable output stays low. The original schematic names
an IMU and force sensor different from the installed MPU-6050 and flex sensor.

## Shot audio

A completed bend-to-straight capture automatically plays an embedded three-note
chime through GP31 and the installed 5 V LM386 amplifier input. The original
schematic shows a PAM8302; the breadboard uses an LM386 instead. Cancelled,
failed, and unarmed bends do not play audio. Playback starts after the SD save
attempt, keeping storage writes and speaker playback separate. It also works
when a completed shot remains in RAM because SD storage is unavailable.

The original 320 ms clip uses ascending 880, 1046.5 and 1318.5 Hz notes with smooth
edges. `assets/audio/shot_complete.wav` contains the unsigned 8-bit, 8 kHz mono
source clip. To regenerate it and `include/feedback_samples.h`, run:

```sh
python3 tools/generate_feedback.py
```

The generator uses only Python's standard library. Audio is embedded in the
firmware; playback does not read the WAV from the SD card or require a computer.

PCM amplitude is reduced eightfold. Eight duty updates per source sample preserve
fractional amplitude. DMA paces these updates at 64 kHz; the PWM carrier is about
586 kHz at the Proton's 150 MHz clock. Playback uses short start/stop ramps and
no per-sample interrupt handler. DMA pacing and PWM stop after playback; GP31 is
held low while idle. Starting the next shot fades any remaining playback out
before its one-second calibration can complete.

The firmware currently provides one completed-shot cue. Known hardware issue:
idle speaker rattling has been observed on the breadboard. PWM is disabled
between clips; the source of the rattling remains undiagnosed.

## Build, upload, and monitor

Connect both the debug probe and the main Proton USB ports. Upload uses the debug
probe; monitoring uses the target's USB connection. Close an existing monitor with
Ctrl+C before uploading. Use the PlatformIO extension's build, upload, and monitor
actions, or run these commands from the project directory:

```sh
pio run -e proton
pio run -e proton -t upload
```

After `[SUCCESS]`, open the monitor:

```sh
pio device monitor -e proton
```

For upload followed by monitoring, use `pio run -e proton -t upload -t monitor`.
If `pio` is not on PATH on macOS or Linux, use `~/.platformio/penv/bin/pio`
in place of `pio`.

The Proton platform currently omits the USB-reset component introduced by Pico
SDK 2.3. `tools/pico_sdk_compat.py` adds its headers and source when that component
exists and handles the SDK's renamed RP2350 boot-stage padding utility and
split linker scripts, allowing builds with SDK 2.3 while remaining compatible
with SDK 2.2. No installed SDK files need modification.

The monitor finds the target using USB VID:PID `2E8A:0009`, so macOS port-number
changes do not require editing the configuration. The debug probe has a different
PID and is excluded. The target runs without a computer attached; USB is needed
only for monitoring and changing the regular view. State changes and result
summaries print automatically. No terminal command is needed to arm a capture.

On macOS, the regular PlatformIO **Upload and Monitor** action also runs
`tools/usb_monitor.py`. It closes an existing PlatformIO monitor only when that
process holds this target's serial port, then waits up to ten seconds after upload
for the target USB console to become usable. It reports a visible port owner's
program name and PID when another application holds it. Other applications are
left running. If the console stays unavailable, the upload hook reports the
serial error rather than immediately launching another failing monitor.

## Acquisition and regular rotation view

The MPU-6050 is polled at nominal 200 Hz (5 ms intervals) with approximately
94 Hz accel / 98 Hz gyro filtering, +/-8 g acceleration range, and +/-1000
degrees/second gyro range. Identity is checked before configuration. Core 0
acquires samples, debounces GP26 for 30 ms, and handles capture. Core 1 draws the
SPI display from a protected mailbox; display updates are approximately 5 Hz.
The nominal polling rate is not a guarantee of capturing every hardware frame;
actual timestamps and sampling-quality flags are retained.

At startup the firmware clears an interrupted I2C transfer before initializing
the MPU-6050. Failed initialization is retried automatically, with at least one
second between attempts. Ten consecutive failed motion reads also request
recovery. Recovery restores the bus and resets/reconfigures the MPU-6050; it
never runs while an attempt is preparing, waiting, or recording. A prolonged
outage stops that attempt first, so it cannot produce a completed result from
missing data. The regular display resumes when readings return; after a stopped
attempt, press GP26 to try again. Recovery messages appear in Serial Monitor.

The bus-clear procedure releases SDA with up to nine clock pulses and generates
a STOP, following [NXP UM10204 section 3.1.16](https://www.nxp.com/docs/en/user-guide/UM10204.pdf).
All waits are bounded. If a device keeps SCL or SDA low, software recovery may
fail; the monitor reports the held-low line condition and retries. A board reset
does not remove power from the external sensor, so a persistent hardware lockup
may still require cycling power to both the Proton and sensor.

In the regular `r` view, needle direction shows relative accumulated angle and
needle length shows speed, reaching full radius at 180 degrees/second. Green
means positive rate, orange negative, and white magnitude below 0.5 deg/s.
`A` is signed angle in degrees; `S` is signed rate in degrees/second. Those gauges
retain their original raw-rate behavior: per-axis integrals are not fused 3D
orientation and can drift. Pressing `r` zeros the gauges; capture bias correction
is specific to shot analysis and does not silently alter the normal readings.

## Files

| File | Purpose |
| --- | --- |
| `platformio.ini` | Proton build, debug probe upload, and USB monitor settings |
| `src/main.c` | Acquisition, regular-view commands, and automatic status reporting |
| `src/audio.c` | Nonblocking PWM/DMA shot-complete chime and quiet idle output |
| `src/board.c` | I2C transfers and bus recovery, flex ADC, and GP26 initialization |
| `src/mpu6050.c` | IMU identification, configuration, and six-axis reads |
| `src/shot.c` | Button flow, calibration, capture buffer, and real result calculations |
| `src/tft.c` | ILI9341 initialization, SPI transfers, text, and drawing |
| `src/font.c` | 6x12 and 8x16 ASCII font tables |
| `src/display.c` | Regular views, shot status, result statistics, and graphs on core 1 |
| `src/rotation.c` | Relative per-axis integration for the regular rotation view |
| `src/history.c` | Latest-20 summaries, rolling averages, and CRC-protected serialization |
| `src/sd_spi.c` | SD SPI initialization, capacity detection, sector transfers, and FatFs disk I/O |
| `src/sd_log.c` | History restore/save and CSV export between captures |
| `lib/fatfs/` | Vendored FAT12/16/32 filesystem with its original license notices |
| `tools/usb_monitor.py` | macOS USB readiness and monitor handoff during upload |
| `tools/pico_sdk_compat.py` | Proton build compatibility for Pico SDK 2.3 USB and boot/link changes |
| `tools/generate_feedback.py` | Reproduce the shot-complete WAV and embedded PCM header |
| `assets/audio/shot_complete.wav` | Source audio clip for the automatic shot-complete cue |
| `include/` | Module interfaces, shot settings, and GPIO assignments |
| `362 Final Project.kicad_sch` | Original hardware schematic |

## Display font

All screens use the 6x12 and 8x16 bitmap fonts in `src/font.c`, declared in
`include/font.h`. The title uses the 8x16 font enlarged 2x. The tables include
printable ASCII, lowercase, and punctuation.

Font attribution: Purdue University ECE 362 Proton lab materials,
`project-lcd/lcd.zip`, `src/lcd.c` (`asc2_1206` and `asc2_1608`); the upstream file
credits the lcdwiki.com examples. Glyph bytes are unchanged; table names/types
and the renderer were adapted for this project. The source repository is distributed
under [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/), with
its [license text here](https://github.com/ece362-purdue/proton-labs/blob/main/LICENSE).
Font source: [Purdue's LCD package](https://github.com/ece362-purdue/proton-labs/blob/main/project-lcd/lcd.zip),
Git blob SHA `afaed7021bb4971f8bc504f212eddbf330b28ae2`.

## References

- [Purdue Proton documentation](https://ece362-purdue.github.io/proton-labs/)
- [ECE 362 kit display documentation](https://ece362-purdue.github.io/proton-labs/lab-kit/)
- [MPU-6050 register map](https://cdn.sparkfun.com/datasheets/Sensors/Accelerometers/RM-MPU-6000A.pdf)
- [ILI9341 command reference](https://ece362-purdue.github.io/proton-labs/assets/kit-components/ILI9341_Datasheet.pdf)
