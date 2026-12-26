# ESP32 Edge Vibration Monitor

[![ci](https://github.com/Ar3mis17/esp32-vibration-monitor/actions/workflows/ci.yml/badge.svg)](https://github.com/Ar3mis17/esp32-vibration-monitor/actions/workflows/ci.yml)

A small predictive maintenance node built from an ESP32, an MPU6050 and an OLED. It attaches to a machine such as a fan, pump or motor, learns what its normal vibration looks like, and raises an alarm when that changes. It also reports which frequency band changed, which is the first clue to the cause: imbalance, misalignment and bearing wear each show up at different frequencies.

All of the processing happens on the ESP32. There is no cloud service, no PC and no pre-trained model. The firmware is written in C on ESP-IDF 6.1 and FreeRTOS, and the FFT, the anomaly model and both device drivers are written from scratch.

![OLED pages: no baseline, learning, healthy and anomaly](docs/oled.png)

*OLED pages, rendered by the firmware's own drawing code from simulated vibration.*

## Highlights

- **1 kHz sampling through the sensor FIFO**, with overflow detection, so a busy CPU or bus does not silently lose data.
- **Each 512-sample window analysed in 0.5 ms**, down from 1.1 ms after [profiling on the board](#inference-optimization). Two real axes are packed into one complex FFT, and the summed spectrum does not depend on how the sensor is mounted.
- **On-device learning.** Eight features are modelled with a mean and full covariance, and scored with the Mahalanobis distance. The alarm limit is a 99.9 % statistical prediction limit, checked on held-out data.
- **Explains its alarms** by naming the feature that moved most and by how many standard deviations.
- **Measures its own sample clock** against the ESP32 crystal and corrects the frequency axis.
- **Live web dashboard** over the board's own WPA2 Wi-Fi network, with a random key per board.
- **Survives real wiring.** If the sensor drops off the bus, the firmware finds it again without a restart. The learned baseline is kept in flash.
- **Tested off the board.** The signal processing and the model are plain C, unit tested on a PC and in CI with address and undefined behaviour sanitizers.
- **Tools for a real dataset.** A recorder saves labelled raw sessions from the board and rejects any with missing samples. An evaluator then runs the firmware's own model on sessions it was not trained on. See [Dataset and evaluation](#dataset-and-evaluation).

## Parts

| Part | Notes |
|---|---|
| ESP32 DevKit V1 (30 pin) | Any ESP32-WROOM-32 board works |
| MPU6050 module (GY-521) | MPU6500 clones sold as MPU6050 are detected and supported |
| OLED 128x64, 0.96 inch, I2C, SSD1306 | The 4 pin version: GND, VCC, SCL, SDA |
| Breadboard, 8 jumper wires, USB data cable | A charge-only USB cable will not work |

## Wiring

Disconnect USB before wiring. Both modules share the same two I2C lines.

![Wiring diagram](docs/wiring.svg)

| ESP32 pin | MPU6050 pin | OLED pin | Purpose |
|---|---|---|---|
| **3V3** | VCC | VCC | 3.3 V supply |
| **GND** | GND | GND | Common ground |
| **D21** (GPIO21) | SDA | SDA | I2C data |
| **D22** (GPIO22) | SCL | SCL | I2C clock |
| not connected | XDA, XCL, AD0, INT | | Not used |

1. The DevKit has a single 3V3 pin, so run 3V3 and GND to the breadboard power rails and feed both modules from there.
2. Read the labels on the OLED before connecting it. Some modules have VCC and GND in the opposite order, and swapping them can destroy the display.
3. Use 3V3 and not VIN. VIN carries 5 V from USB, and the OLED module may then pull the I2C lines above what the ESP32 pins accept.
4. No extra resistors are needed. Both modules carry I2C pull-ups.
5. Keep the wires short, below about 20 cm, because the bus runs at 400 kHz.

The two modules can share the bus because their addresses differ: 0x68 for the MPU6050 and 0x3C for the OLED. The BOOT button and the blue LED used by this project are already on the board.

**Mounting.** The sensor must move with the machine. Fix it firmly to the housing, close to a bearing, with screws or thin double-sided tape. Foam tape and loose wires absorb the vibration you want to measure. Mount it only on the outside of the machine and never near rotating parts or exposed mains.

## Build and flash

1. Install [ESP-IDF 6.1](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/get-started/) and open its terminal.
2. Install the [CP210x driver](https://www.silabs.com/developer-tools/usb-to-uart-bridge-vcp-drivers) if the board does not appear as a serial port. Some boards use a CH340 chip instead.
3. Find the port. On Windows, Device Manager should show "Silicon Labs CP210x USB to UART Bridge (COMx)". Check the name and not only the number, because phones and other devices can take the same COM number.
4. Build and flash:

```sh
git clone https://github.com/Ar3mis17/esp32-vibration-monitor.git
cd esp32-vibration-monitor
idf.py build
idf.py -p COM3 flash monitor
```

If flashing stops at "Connecting...", hold the BOOT button until it continues. Press Ctrl+] to leave the monitor.

## How to use it

1. **Power it.** The OLED shows a live spectrum and `NO BASELINE`.
2. **Start the machine** and let it reach its normal speed.
3. **Hold BOOT for one second.** The display shows `LEARNING`. This takes about 45 seconds, and the machine should run normally the whole time. The first two seconds are ignored so that pressing the button does not affect the result.
4. **Leave it running.** The display shows `HEALTHY` and a score. A score above 1 for three windows in a row (about 0.8 s) turns on the blue LED and shows `ANOMALY` with the cause.
5. Learn again after moving the sensor or changing the machine. The baseline is stored in flash and survives a power cut.

| Control | Action |
|---|---|
| Tap BOOT | Switch between the spectrum and the Wi-Fi page |
| Hold BOOT for 1 s | Learn a new baseline |
| Blue LED | On while an anomaly is active |

**A quick demo without a machine.** Tape the sensor to a desk fan, learn the baseline at one speed, then stick a small piece of tape on the guard or change the speed. You can also rest the sensor on a table, learn the quiet table, then place a vibrating phone beside it.

### Dashboard

Tap BOOT to see the network name, key and address. Join that Wi-Fi network and open `http://192.168.4.1`. Your phone may warn that the network has no internet, which is expected.

![Dashboard showing an anomaly](docs/dashboard.png)

*Dashboard with simulated readings.*

The same data is available as JSON from `GET /api/status`. `POST /api/learn` starts learning.

## How it works

```mermaid
flowchart LR
  S[MPU6050<br/>1 kHz, FIFO] -->|I2C burst<br/>every 20 ms| W[512 sample window<br/>50 % overlap]
  W --> F[Remove gravity<br/>Hann window<br/>FFT on 3 axes]
  F --> X[8 features]
  X --> L[Learn<br/>mean and covariance]
  L --> N[(Flash)]
  X --> M[Mahalanobis<br/>distance]
  N --> M
  M --> A[3 window debounce] --> O[OLED, LED, dashboard]
```

| Task | Core | Work |
|---|---|---|
| `vib` | 1 | Drains the FIFO, runs the FFT, learns and scores |
| `ui` | 0 | Draws the OLED five times a second, reads the BOOT button |
| HTTP server and Wi-Fi | 0 | Serves the dashboard |

**Features.** Log energy in six bands between 6 and 199 Hz, the spectral centroid, and the kurtosis of the acceleration magnitude, which rises when impacts appear. Band edges are placed so that 25, 50, 100 and 150 Hz never fall on a boundary.

**Learning.** The first 120 windows give the mean and covariance using Welford's running update, so no training data is stored. The covariance is normalised, regularised and factorised with Cholesky. The next 40 windows are held out. If they do not fit, the machine was changing during training and the baseline is rejected.

**Scoring.** `score = d² / limit`, where `d` is the Mahalanobis distance and the limit is Hotelling's T² prediction limit at 99.9 %. Because the covariance is included, the model knows which features normally move together and reacts when they stop doing so.

**Velocity.** Velocity RMS in mm/s is integrated from the spectrum between 10 and 199 Hz. This is the quantity used by machine condition standards such as ISO 20816, but this device is not a calibrated instrument.

### Design decisions

| Decision | Reason |
|---|---|
| Read the FIFO on a timer and leave the INT pin unused | An interrupt per sample would wake the CPU 1000 times a second. The FIFO holds 170 ms, so polling every 20 ms leaves a wide margin and saves a wire |
| Sample and analyse in one task | Analysis takes 0.5 ms and the FIFO holds 170 ms, so a second task and a queue would add complexity without benefit |
| Send the OLED one 8-row page at a time | A full frame holds the shared bus for about 25 ms. Separate pages let the sensor read in between |
| 184 Hz low-pass filter in the sensor | Reduces aliasing before the 1 kHz sampling, where software can no longer remove it |
| Statistical model and not a neural network | It trains on the device in 45 seconds from normal data only, which suits machines where fault recordings do not exist, and every alarm can be explained |

## Tests

```sh
gcc -O2 -Imain test/test_vib.c main/vib.c main/screen.c -lm -o test_vib && ./test_vib
```

The tests check the FFT against a direct DFT and known tones, energy conservation, independence from mounting angle, a frozen sensor, rejection of an unstable baseline, and the alarm debounce. They then train on a simulated 25 Hz machine with 6 mg of sensor noise per axis and inject faults:

| Simulated case | Result |
|---|---|
| Healthy for one hour (14,063 windows) | 0 alarms, 4 single windows over the limit |
| Imbalance, 1x tone +50 % | Alarm after 0.77 s, `20-39Hz` +17 sigma |
| Misalignment, 2x tone tripled | Alarm after 0.77 s, `39-70Hz` +21 sigma |
| Bearing impacts of 60 mg | Alarm after 0.77 s, `freq shift` +25 sigma |
| Speed drop from 25 to 22 Hz | Alarm after 0.77 s, `freq shift` -6 sigma |
| Machine stopped | Alarm after 0.77 s |

0.77 s is the shortest time the debounce allows. These numbers come from simulation. Real machines vary more, so treat them as evidence that the algorithm works and not as field accuracy.

### Measured on the board

DevKit V1 (ESP32-D0WD-V3) with an MPU6050 (`WHO_AM_I` 0x68), read from the once-a-second serial log over three runs of about one minute each. The last run was made after the [optimization](#inference-optimization) below and gives the analysis time. The other values come from the first two runs.

| Measurement | Result |
|---|---|
| Analysis time per 256 ms window | 0.49 ms typical, about 0.2 % of one core |
| Longest logged pass, which included the flash write after learning | 6.6 ms before the optimization, against a FIFO that holds 170 ms |
| True sample rate | 1001.1 to 1001.4 Hz, and the frequency axis is corrected for it |
| FIFO overflows | 0 in all three runs |
| Vibration level at rest, including sensor noise | 6 mg RMS |
| Learning, from BOOT press to `HEALTHY` | 44 s |

While undisturbed the board scored about 0.1. Bursts of low-frequency movement raised the alarm, and it returned to `HEALTHY` once they stopped. The baseline was still there after a reset. The sensor connection dropped out several times, most likely a loose contact, and the firmware reconnected by itself each time.

The OLED and the dashboard, opened on a phone over the board's own Wi-Fi, both showed the anomaly.

Not yet tested: a real machine with a known fault. The next sections describe the tools for doing so.

## Inference optimization

Timed on the ESP32 at 240 MHz with the CPU cycle counter, median of 60 runs. The last row comes from the `dsp=` field that the firmware prints in its log.

| Step | Before | After |
|---|---|---|
| FFT of the x and y axes, 512 points | 462 µs | 200 µs |
| FFT of the z axis | 462 µs (512 points) | 85 µs (256 points) |
| Complete window analysis, `vib_analyze()` | 1069 µs | 425 µs |
| Analysis and scoring in the running firmware | 1103 µs | 492 µs |

1. Radix-4 passes replace pairs of radix-2 passes. They need fewer multiplications and half as many trips through memory.
2. The z axis used to be transformed as a complex signal with an empty imaginary part. It now goes through a transform of half the length and is rebuilt afterwards.
3. Samples are written in bit-reversed order while the window function is applied, so there is no separate reordering pass.

Moving the code to internal RAM did not change the typical time, and `-O3` was slightly slower at 428 µs, so neither is used.

The results are the same as before. Run side by side on the board, the two versions differed by at most 0.001 % in the spectrum and 0.000003 in any feature. The earlier version is `main/vib.c` in commit `291c77b`.

## Dataset and evaluation

The simulated tests show that the algorithm works. Only recordings from a real machine can show how often it raises false alarms and which faults it misses. The tools below use the same `main/vib.c` as the firmware, so they measure the model that runs on the board.

**Status: no real dataset has been recorded yet, so this page gives no accuracy figure for a real machine.** The tools are tested in CI with simulated sessions. On the board, a 46 second recording had no missing samples, and the RMS calculated from it matched the firmware's own log in all 44 windows compared.

### Record sessions

```sh
python tools/record.py normal
python tools/record.py imbalance --note "tape on one blade"
```

Each run saves one session of two minutes in `data/<condition>/` as a WAV file with three channels, and lists it in `data/sessions.csv`. The monitor keeps working while it records. Every sample is numbered and every block carries a checksum, so the recorder can tell when something is missing and does not save that session. The script needs `pyserial`, which the ESP-IDF terminal already has.

For results that can be trusted:

1. Use one machine at one speed and leave the sensor mounted, as in normal use.
2. Record at least six normal sessions and three of each fault. Stop and restart the machine between sessions, and spread them over several hours or days.
3. Alternate normal and fault sessions. Otherwise a slow change, such as the machine warming up, can look like a fault.
4. Remove the fault and apply it again for each fault session. Unplug the machine before touching it, and keep the guards on while it runs.
5. Fix the features and limits before looking at the results. If they are changed afterwards, record new sessions for the final figures.

### Evaluate

```sh
gcc -O2 -Imain tools/evaluate.c main/vib.c -lm -o evaluate
./evaluate data/*/*.wav
```

PowerShell does not expand the wildcard, so use `.\evaluate.exe (Get-Item data\*\*.wav).FullName` there.

Each normal session takes a turn as the training data, and the model is tested only on the other sessions. The report shows:

- how many test runs raised an alarm for each condition, and how long that took
- the share of single windows over the limit, and the AUC, which is the chance that a fault window scores above a normal one
- the false alarm rate with a 95 % confidence limit
- the same figures for a simple alarm on the overall vibration level, to show whether the model is worth its extra complexity

The amount of normal recording limits what can be claimed. No false alarms in one hour only shows that the rate is below 3 per hour, so a claim of less than 0.3 per hour needs ten hours. `--seconds 3600` records a longer session.

`python test/test_tools.py ./evaluate` checks both tools without a board.

## Troubleshooting

| Symptom | Check |
|---|---|
| OLED stays dark | VCC and GND order, SDA and SCL not swapped, and that the module is the 4 pin I2C version |
| `MPU6050 NOT FOUND` | VCC, GND, D21 and D22. The header pins must be soldered to the module, because pins that are only pushed in do not make contact. The firmware retries twice a second, so it recovers as soon as the wire is fixed |
| OLED picture shifted by two columns | The module uses an SH1106 controller and not an SSD1306 |
| `BASELINE UNSTABLE` | The machine was changing speed, or the sensor was touched. Let it settle and hold BOOT again |
| Frequent false alarms | Learn again with the machine warm. Check that the sensor is mounted firmly |
| Display switches between `MPU6050 NOT FOUND` and the spectrum | A loose sensor wire or an unsoldered header pin |
| `lost` counter rises | Wires too long or a poor breadboard contact on the I2C lines |

## Limits

- The useful range ends near 199 Hz, or about 12,000 rpm. Early bearing defects often appear at several kHz and need a faster sensor.
- One baseline is stored, so a machine with several normal speeds needs learning at the speed being monitored.
- Changes in speed that stay within one band are the hardest to detect.
- The dashboard uses plain HTTP inside the WPA2 network. Anyone with the key can start learning.

## Repository layout

| Path | Contents |
|---|---|
| `main/main.c` | Tasks, state machine, button, flash storage |
| `main/vib.c` | FFT, features, learning and scoring (portable C) |
| `main/screen.c` | OLED pages and font (portable C) |
| `main/mpu6050.c`, `main/ssd1306.c` | Device drivers |
| `main/web.c`, `main/index.html` | Access point, JSON API, dashboard |
| `main/record.c` | Raw sample stream for the recorder |
| `tools/record.py` | Saves labelled sessions from the board |
| `tools/evaluate.c` | Tests the firmware's model on recorded sessions |
| `test/test_vib.c` | Host tests and machine simulator |
| `test/test_tools.py` | Tests for the recorder and evaluator |

## License

Released under the [MIT License](LICENSE). The 5x7 font in `main/screen.c` comes from the Adafruit GFX Library and stays under its own [BSD license](third_party/Adafruit-GFX-LICENSE.txt).
