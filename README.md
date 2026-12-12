# ecgmon: two-lead ECG monitor for QNX 8 on Raspberry Pi 4

A native QNX SDP 8.0 application for the Raspberry Pi 4 and one or two **Duinotech
ECG Heart Rate Sensor Kits** (Analog Devices AD8232 front end). It samples
**Lead I** and **Lead II** from electrodes on the right arm (RA), left arm (LA) and
left leg (LL), then calculates **Lead III, aVR, aVL and aVF** from them. It shows
everything as **live scrolling plots**:

* **ECG 'paper' view**: 2, 3 or all 6 limb leads on a 1 mm / 5 mm grid, a 1 mV
  calibration pulse per row, beat markers, scroll or sweep mode, 12.5/25/50 mm/s
  speed, and 2.5–40 mm/mV gain (or auto-fit)
* **Raw ADC strip per board**, autoscaled and unfiltered, for checking electrodes,
  hum and clipping
* **Heart rate** taken from both leads, and kept running from the other lead if one
  electrode comes off; plus a 5-minute trend
* **Leads-off** banner that names the electrode (RA, LA, LL), from each board's
  LO+/LO− outputs
* Diagnostics: worst sampler wake-up lateness, dropped samples, ADC errors

> **Not a medical device.** For hobby and educational use only. Don't use it for
> diagnosis or monitoring of anyone. See the safety notes below.

![two-lead view](docs/screenshot.png)

![six-lead view](docs/screenshot-6lead.png)

---

## 1. Hardware

* **Two AD8232 boards (two kits).** One AD8232 measures one voltage *difference*,
  which is one lead. Lead I (LA − RA) and Lead II (LL − RA) need one board each.
  With only one board, run `-N 1` to get Lead I as before.
* **An ADC.** Each board's `OUTPUT` pin is an **analog** voltage (0–3.3 V, centred
  near 1.65 V), and the Pi 4 has no analog inputs. The digital pins (LO+, LO−,
  SDN) go straight to GPIO.
* **A breadboard for prototyping.** Anything works, the 'keyestudio' XC9042 GPIO
  Extensionboard makes it particularly to find the right pins.

| ADC | Interface | Leads | Notes |
|---|---|---|---|
| MCP3008 | SPI0 | Both leads are sampled within ~0.1 ms | 10-bit, 8 channels, about $5, DIP-16.|

Leads III, aVR, aVL and aVF are differences of I and II. They are only right if
both leads are sampled at the same instant and with the same gain.

With no hardware attached you can still run everything using `-a sim`, which
generates a synthetic two-lead ECG.

## 2. Electrodes: three contacts plus a reference

Each AD8232 board has three electrode connections: `RA` (its −IN input), `LA` (its
+IN input) and `RL`. **RL is not an input.** It is the output of the board's
"right-leg drive" amplifier, which pushes the body's common-mode voltage to mid-rail
so the inputs stay in range and mains hum is cancelled. The RL output of **exactly
one board** may touch the body. Two of them would fight each other.

### Recommended: RA, LA, LL + a separate RL reference (4 electrodes)

| Electrode on the body | Placement (torso / Mason-Likar) | Board A pad (Lead I) | Board B pad (Lead II) |
|---|---|---|---|
| **RA** right arm | below the right collarbone | `RA` (−IN) | `RA` (−IN), **jumpered to board A's RA** |
| **LA** left arm | below the left collarbone | `LA` (+IN) | – |
| **LL** left leg | lower left abdomen, near the hip | – | pad marked `LA` (+IN) |
| **RL** right leg, reference | lower right abdomen | `RL` (drive) | **not connected** |

The board columns use the pad names **as printed on the AD8232 boards**, and every
board is labelled for Lead I (`RA`, `LA`, `RL`). Board B measures Lead II, so the
left-leg electrode goes to its pad marked `LA`. That pad is simply the
amplifier's +IN input. The silkscreen stays the same; only what's connected to it
changes.

This is the standard arrangement for limb leads, and all three measured potentials
stay clean.

### Three contacts only (RA, LA, LL)

Without a fourth electrode, board A's `RL` drive has to go onto the **LL** electrode,
which board B also reads as its +IN:

| Electrode on the body | Board A pad (Lead I) | Board B pad (Lead II) |
|---|---|---|
| **RA** right arm | `RA` (−IN) | `RA` (−IN), jumpered to board A's RA |
| **LA** left arm | `LA` (+IN) | – |
| **LL** left leg | pad marked `RL` (drive output) | pad marked `LA` (+IN) |

The left-leg electrode is wired to two pads here: board A's pad marked `RL`, and
board B's pad marked `LA`.

This works, and Lead I is unaffected. The drive current flowing through the LL
electrode's skin contact adds noise and baseline drift to Lead II, and so to III,
aVR, aVL and aVF. Classic 3-wire monitors avoid this by showing one lead at a time.
If you can, add the fourth (reference) electrode.

### Sharing RA between the two boards

Most AD8232 breakout boards, including the SparkFun-pattern ones, bring `RA`, `LA`
and `RL` out to solder pads next to the 3.5 mm jack, wired in parallel with the jack.

* Run a short wire from board B's `RA` pad to board A's `RA` pad.
* Connect the LL (left leg) electrode to board B's pad marked `LA` (its +IN input).
  You can cut a lead off the second kit's cable for this.
* Leave board B's `RL` pad unconnected.

If your boards have no pads, use a 3.5 mm TRS breakout on board B. Check which jack
contact is which with a multimeter, because the cable colours vary between kits.

**Polarity:** on the reference design, the `LA` lead is +IN. Done as above, a normal
heart gives an upright QRS in both I and II. If one lead comes out upside down,
invert it in software: `-I 0` for Lead I, `-I 1` for Lead II.

## 3. Wiring to the Pi (MCP3008)

Power everything from the Pi's **3.3 V** rail. Both boards and the ADC share it,
and it is also the ADC reference.

| From | To | Pi header pin |
|---|---|---|
| Board A and B `3.3V` | Pi 3.3 V | 1 |
| Board A and B `GND` | Pi GND | 6 / 9 |
| Board A `OUTPUT` (Lead I) | MCP3008 CH0 (pin 1) | – |
| Board B `OUTPUT` (Lead II) | MCP3008 CH1 (pin 2) | – |
| Board A `LO+` / `LO-` | GPIO23 / GPIO24 | 16 / 18 |
| Board B `LO+` / `LO-` | GPIO5 / GPIO6 | 29 / 31 |
| Board A and B `SDN` | tie to 3.3 V | - |
| MCP3008 VDD (16) + VREF (15) | Pi 3.3 V | 17 |
| MCP3008 AGND (14) + DGND (9) | Pi GND | 20 |
| MCP3008 CLK (13) | GPIO11 SCLK | 23 |
| MCP3008 DOUT (12) | GPIO9 MISO | 21 |
| MCP3008 DIN (11) | GPIO10 MOSI | 19 |
| MCP3008 CS/SHDN (10) | GPIO8 CE0 | 24 |

Fit a 100 nF capacitor across the MCP3008's VDD and GND, right at the chip. Keep
the two `OUTPUT` wires short and away from the SPI clock line.

Sit still and relaxed while recording, because muscle activity swamps the ECG.

## 4. Build

### On the Pi with the QNX Developer Desktop (native)

```sh
cd ecgmon
make                 # builds with the Screen backend
make SDL=1           # also builds the SDL2 backend, if SDL2 is installed
```

If `cc` isn't on the path, use `make CC=gcc` (or `CC=clang`).

### Cross-compiling from a PC with QNX SDP 8.0

```sh
source ~/qnx800/qnxsdp-env.sh
make CROSS=1
make deploy PI=<pi-address> PI_USER=root    # copies ecgmon, setup script, spi conf
```

### Testing on a Linux PC (no hardware)

```sh
make test            # DSP self-test against the simulator
make demo            # 10 s headless run -> demo.ppm
./ecgmon -a sim      # live window (needs libsdl2-dev)
```

## 5. Set up pins and drivers, then run (on the Pi, as root)

```sh
./scripts/setup-ecg-io.sh
./ecgmon                    # Leads I+II from MCP3008 CH0/CH1, 250 Hz
./ecgmon -S 6               # start in six-lead view
./ecgmon -N 1               # single board: Lead I only (v1 behaviour)
```

The setup script uses the BSP utilities `gpio-bcm2711` and `spi-bcm2711`.
If your image doesn't include them, copy them from the Raspberry Pi 4
BSP package (`com.qnx.qnx800.bsp.hw.raspberrypi_bcm2711_rpi4`) in QNX Software
Center.

Root is needed to start the drivers, to map the GPIO registers for lead-off
detection, and to run the sampling thread at `SCHED_FIFO` priority 50. If you run
without root, use `-l none -p 0`.

### Options

```
-a mcp3008|sim           ADC                     -r hz      sample rate (250)
-N 1|2                   leads measured (2)      -c a,b     ADC channels for I,II (0,1)
-l a+,a-,b+,b- | none    LO GPIOs (23,24,5,6)    -I list    invert leads, e.g. -I 1
-g gain                  AD8232 board gain (1100)
-H hz / -L hz            high/low-pass (0.5/40)  -n hz      mains notch 50|60|0 (50)
-D screen|sdl|null       display backend         -W WxH     size (default full screen)
-S 2|3|6                 leads shown (2)         -m scroll|sweep
-s mm/s                  paper speed (25)        -G mm/mV   gain, 0 = auto-fit (0)
-o file.csv              log samples             -x f.ppm   screenshot on exit
-t sec                   run time limit          -v         print stats every 5 s
```

**Keys:** `q`/Esc quit · space freeze · `+`/`-` gain · `a` auto-fit gain · `[` `]`
speed · `l` lead set (2 → 3 → 6) · `m` scroll/sweep · `f` filter on/off · `n`
notch on/off · `s` save a screenshot (PPM).

The CSV log has one row per sample: `t_s, adc_v_I, adc_v_II, I_mv, II_mv, lo_flags,
beat`. In `lo_flags`, bit 0 is LA off, bit 1 RA off, bit 2 LL off and bit 3 RA off
as seen by board B.

## 6. How it works

```
 board A ─OUTPUT─► MCP3008 CH0 ┐
 board B ─OUTPUT─► MCP3008 CH1 ┴─SPI─► io-spi ─┐
 LO± A/B ─────► GPIO23/24, 5/6 (GPLEV0) ───────┤  ecg-acq thread, SCHED_FIFO 50
                                               │  absolute-deadline clock_nanosleep
                                               ▼
                                  lock-free SPSC ring (8192 sample sets)
                                               │
                      main thread  ◄───────────┘
  per lead:  mV ← volts / gain → HP 0.5 Hz → notch 50 Hz → LP 40 Hz → I, II
             └→ own Pan-Tompkins detector (5–15 Hz BP, d/dt, ², 150 ms MWI,
                adaptive threshold) ─┐
  beats from both leads fused (±250 ms) ┴→ median RR → BPM
  III, aVR, aVL, aVF = combinations of I and II, computed while drawing
  software renderer (0xAARRGGBB) → Screen window | SDL2 | off-screen
```

* **Sampling:** a dedicated real-time thread wakes on absolute `CLOCK_MONOTONIC`
  deadlines, so there is no cumulative drift. Each wake-up does one SPI exchange per
  lead (`DCMD_SPI_DATA_XCHNG`, ~25 µs each at 1 MHz) and one GPIO register read.
  "LATE MAX" in the header shows the worst wake-up delay in the last second. Values
  up to about the system tick (typically 1 ms) are normal and don't matter at
  250 Hz.
* **Derived leads** use Einthoven's and Goldberger's relations:
  III = II − I, aVR = −(I+II)/2, aVL = I − II/2, aVF = II − I/2. They are drawn in
  a lighter colour, and blanked whenever either measured lead is off.
* **Beat detection** runs separately on each lead, and the results are merged. If
  one electrode comes off, the other lead keeps the heart rate going without a
  gap. A detector re-learns for 2 s only when its own lead comes back.
* **Filters** are biquads that are pre-loaded to steady state on start-up and after
  every leads-off event, so the 1.65 V offset doesn't cause a slow high-pass
  "swoop".
* **Auto-fit gain** picks the largest standard gain at which a 1.2 mV R wave fits
  in a row. Two leads on a 720p screen gets 10 mm/mV; six leads gets 2.5 mm/mV.
  Press `+` for more and accept some clipping of tall R waves.
* **Text:** small labels use a crisp 5×7 pixel font. Large text (heart rate,
  title, lead names, banners) uses antialiased glyphs from DejaVu Sans Mono Bold,
  stored as a signed distance field so it stays smooth at any size. The
  `SMOOTH_MIN_SCALE` constant in `src/render.c` sets where the switch happens.
  Because antialiased text blends with what's underneath, the Screen window is
  created with `SCREEN_USAGE_READ | SCREEN_USAGE_WRITE`.

## 7. Troubleshooting

| Symptom | Check |
|---|---|
| `open(/dev/io-spi/spi0/dev0)` fails | Run `scripts/setup-ecg-io.sh`, or start `spi-bcm2711 -c config/spi-ecg.conf` yourself |
| A trace is flat; its raw strip is pinned near 0 V or 3.3 V | That board's OUTPUT isn't on the expected channel (`-c`), or SDN is low |
| Raw strip sits at a constant ~1.65 V with no beats | Electrodes not making contact. Use fresh gel pads |
| Lead II much noisier than Lead I | Expected with three contacts (LL also carries the drive). Add the RL reference electrode |
| Both leads swamped by 50 Hz, raw strips drifting | No RL drive connected to the body, or **both** boards' RL connected. It must be exactly one |
| QRS points down in I or II | That board's +IN/−IN are swapped. Use `-I 0` or `-I 1`, or swap the wires |
| aVR not mostly negative, or I + III ≠ II by eye | One lead is inverted, or the boards have different gains. Check the polarity, and that both boards are the same kit |
| Permanent LEADS OFF on one board | Its LO pins are on different GPIOs (`-l`), or it isn't powered |
| No window on the Developer Desktop | The Screen window uses z-order 10 (`-z`). If the desktop compositor covers it, try `-z 100`, or build with `SDL=1` and use `-D sdl` |
| ECG amplitude looks wrong | Clone boards vary; set the real board gain with `-g` (the SparkFun reference design is 1100) |

## 8. Safety

ECG electrodes create a low-resistance path into your body. Don't connect yourself
to anything that is earthed to the mains.

* The safest setup runs entirely on battery: power the Pi from a USB power bank and
  use the official DSI touchscreen. Use a remote session only over Wi-Fi.
* If you use a mains plug-pack and an HDMI monitor, make sure both are
  double-insulated (Class II, the square-in-a-square symbol). While wired up, don't
  touch anything earthed, such as metal cases, taps or radiators.
* Never use it on anyone with an implanted device, or anyone who is unwell.

### Sensor Board Schematics
![Sensor Board Schematics](hardware/ecgmon-wiring.pdf)

### Battery Driven Setup
![Battery Driven Setup](docs/ecgmon-hw-battery-ops.JPG)

### Sensor Boards Closeup
![Sensor Closeup](docs/ecgmon-hw-closeup.JPG)

## Files

```
src/main.c              options, UI loop, key handling, CSV
src/acq.[ch]            real-time sampling thread
src/spsc.h              lock-free sample ring, lead-off flag bits
src/adc_mcp3008.c       MCP3008 via io-spi devctl (one frame per lead)
src/adc_sim.c           synthetic two-lead ECG
src/leadoff_bcm2711.c   LO+/LO- of both boards via BCM2711 GPLEV registers
src/leads.h             lead definitions and derived-lead formulas
src/dsp.[ch]            filters, per-lead QRS detectors, beat fusion, heart rate
src/render.[ch]         multi-row grid, traces, text; PPM writer
src/display*.c          Screen / SDL2 / null backends
src/font5x7.h           pixel font, generated by tools/gen_font.py
src/font_sdf.h          smooth large-text font, generated by tools/gen_sdf_font.py
third_party/            DejaVu / Bitstream Vera font licence
config/spi-ecg.conf     io-spi config for the MCP3008
scripts/setup-ecg-io.sh pin mux + driver start-up
test/                   DSP and render tests; QNX API stubs for `make check-qnx`
```
## License

This project is licensed under the GNU General Public License v3.0. See the [LICENSE](LICENSE) file for details.
