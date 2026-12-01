# Linux DDC receiver (CLion / CMake)

The Linux receiver accepts Ethernet DDC data in RDDC and VBDR format. For each
complete, valid PRI it stores the signed 16-bit I/Q samples at the DBF input.
Capture ends there. The plot extractor receives an empty detection list and the tracker
receives an empty plot list. Antenna position and board status still come
from live data.

Each enabled sub-pulse has separate float I and Q planes with `ddcCount`
samples per configured DBF channel, in `chDbf` order. The receiver copies the
samples in the configured receive window exactly and keeps the padding zero.
`processor_dbf_input()` exposes a read-only view of the most recently accepted
PRI. Read it before accepting the next PRI or destroying the processor. Raw DDC
logging can retain all received channels and samples.

UDP reassembly, recording and replay, board commands and readback, and the Qt
interface use their existing formats. The receiver starts with the named `cfg`
structure compiled from [config/radar_config.h](config/radar_config.h). Its
default geometry has 24 receive elements and 20 configured DBF beams. The
header also contains the filter, Doppler, CFAR and tracking parameters.

## Build

Requirements: a C11 compiler (GCC or Clang), CMake 3.21 or newer,
OpenMP (optional, for multi-threading), Qt 5.12+ or Qt 6 Widgets
(optional, for the PPI) and zlib (optional: compressed `-v7` MAT-files, the
DDC files of `radar_stream_send` and the input files of `radar_export_config`,
are then inflated by zlib; without it a built-in inflate reads them).

**CLion:** *File > Open* the `radar_receiver_linux` folder; CLion loads
`CMakeLists.txt`. Choose the **Release** profile (*Settings > Build,
Execution, Deployment > CMake*, add a Release profile). Without it the code
is not optimised and runs about 10 times slower. Run configurations are
created for `radar_receiver` and the tests. Set the program arguments in the
run configuration, for example `--ppi`.
If CMake does not find Qt, add `-DCMAKE_PREFIX_PATH=<Qt>/lib/cmake` (for
example `~/Qt/6.7.2/gcc_64/lib/cmake` of the Qt installer) to the CMake
options.

**Command line:**

```sh
cmake -S radar_receiver_linux -B radar_receiver_linux/build -DCMAKE_BUILD_TYPE=Release
cmake --build radar_receiver_linux/build -j
cd radar_receiver_linux/build && ctest --output-on-failure
```

CMake options:

| Option | Default | Meaning |
|---|---|---|
| `RADAR_WITH_QT` | ON | build the PPI (the build continues without Qt when it is not found) |
| `RADAR_OPENMP` | ON | OpenMP threads |
| `RADAR_NATIVE` | ON | optimise for the CPU of the build machine (`-march=native`); switch it off when the program must run on other PCs |
| `RADAR_BUILD_TESTS` | ON | unit tests (`ctest`) |

On Ubuntu the packages of "Linux and real time" are all that is needed;
CMake finds the Qt of the distribution. The serial port is opened as
`/dev/ttyUSB0` and so on (user in the group `dialout`).

## Use with the MATLAB simulator

```matlab
cfg = radar_config;                       % the same cfg for both programs
cfg.udp.enable = true;                    % stream the DDC output
export_receiver_config(cfg);              % writes radar_receiver_linux/config/radar_config.h
```

```sh
cmake --build radar_receiver_linux/build --target radar_receiver
radar_receiver_linux/build/radar_receiver --ppi
```

Then run `run_radar_sim(cfg)` in MATLAB. When changing the input layout,
regenerate the header and rebuild the receiver. The simulator can continue running its full signal
chain while the Linux receiver captures the DDC stream.

## Configuration without MATLAB (`radar_export_config`)

The C receiver, Qt panel and command-line tools share the catalog in
[config/radar_config.h](config/radar_config.h). The C project builds and runs
without MATLAB, Octave or any `.m` file.

| Field in `cfg` | Contents |
|---|---|
| `general` | Shared parameters, including board addresses, command/reply ports, timeout and retries |
| `activeMode`, `activeName` | Startup mode ID and name |
| `modeCount`, `modes` | One entry per available mode in the configured order |
| `modes[i].number`, `.name` | The actual mode ID and its display name |
| `modes[i].settings`, `.records` | The mode's parameters and selectable options, and the prepared receiver data for its defaults |

The receiver selects an entry by its numeric ID. For example, with entries
`[7, 0, 2]`, selecting mode 2 loads the third entry. The Qt panel shows the
selected ID and name, and reads the allowed choices from that entry. A
selection updates `radarMode` and `radarModeName` in that receiver's live
`RadarConfig`. Its `catalog` reference keeps the shared settings and all mode
entries accessible. The startup choice is stored in the compiled header.

Numeric settings and prepared arrays in the header use signed 16-, 32- or
64-bit integers. Each field or array has a binary scale. Its value is the
stored integer multiplied by `2^exponent`. Counts, IDs and ports have scale
one. The exporter preserves a double only for special IEEE values or when
the full range and precision of an array cannot fit one signed 64-bit scale.
On mode selection the receiver decodes the parameters into their runtime
types. Plot extraction and tracking continue to use floating-point arithmetic.

Each configured DBF matrix `W` is stored as column-major `RadarComplexI16` pairs.
The `re` and `im` components are both `int16_t` and share one exponent for
the matrix. For normalized weights the exponent is −15 (Q1.15). Thus −1
is stored as −32768, 0.5 as 16384, and +1 as 32767. A custom matrix with
larger weights uses a coarser scale if its components need more range.

Matched and mismatch filter coefficients are stored in `short_taps` and
`long_taps` for each enabled pulse. Both the C and MATLAB exporters use a
signed integer array with one binary exponent for all its real and imaginary
components. They preserve the coefficients exactly whenever possible. If a
single scale cannot represent every component exactly, the exporters round to
the nearest signed 64-bit code, with ties rounded away from zero. The maximum
absolute error is half a step at the stored scale. Filter coefficients must be
finite.

To make a new default configuration from C, build the **radar_export_config**
target. Its repeatable `--set` option changes settings in memory.
`--out` selects the output file and defaults to `config/radar_config.h`.
Rebuild the receiver and other affected targets after replacing their header.
After a manual edit to the source settings, the receiver can derive the new
default from the catalog and input tables. Running the exporter once also
updates the prepared records stored in the header.

```sh
radar_receiver_linux/build/radar_export_config --set "cfg.board.replyPort = 5102;"
cmake --build radar_receiver_linux/build
```

The optional MATLAB command `export_receiver_config(cfg)` can also generate a
catalog from the simulation settings. An explicit `.bin` destination in either
exporter writes just the selected mode's receiver parameters for the legacy
`radar_receiver --config profile.bin` interface. Binary profiles carry the
receiver layout; the Qt mode list comes from the compiled catalog. The native
exporter accepts `--config-m FILE` only as an explicit import into a legacy
`.bin` profile. Use `export_receiver_config(cfg)` to migrate a set of MATLAB
mode definitions into a complete C header.

The native tools read calibration and coefficient tables in MAT format from
the input files named by the catalog. These are binary data files. When moving
the tools to a new machine, copy the `inputs/` directory and set
`RADAR_DATA_ROOT` to its parent. The prepared receiver defaults for each mode
are already in the header. Custom paths and settings that require different
tables must point to the corresponding data files.

A default input file whose `madeFor` does not match the configuration (for
example after changing `cfg.ant.nElements`, `cfg.fc` or `cfg.adc.fs_Hz`) is
rebuilt by MATLAB; `radar_export_config` computes the same default data in
memory (antenna pattern, DDC filters, DBF matrix; a note says so) and leaves
the file as it is. Only the phase codes and mismatch filters are not
recomputed: it then asks to run `make_input_files(cfg, 'phaseCode')` in
MATLAB once, or to give a file without `madeFor`. Missing input files are
an error as well (the repository has all default files). Checked against
MATLAB's export (Octave 8.4) for the default radar, staggered PRF, phase
codes with mismatch filters, one element, 4 MHz DDC output, the three CFAR
windows with and without a fixed threshold, the CA, GO, SO and OS detectors
(also another OS rank), the FIR clutter filter (fixed and staggered), the EKF
with the CA model in 2-D and the speed gate, the PMBM tracker (3-D, 2-D with
two IMM models, one element), a given CPI length and FFT length, and rebuilt
default files (32 elements, other carrier frequency, other ADC rate): every
record within 3e-14 (relative).

The export includes the mode parameters, including filters, axes,
thresholds, channel selection, PRFs and tracker settings.

## Generating the DDC files without MATLAB (`radar_generate_ddc`)

`radar_generate_ddc` (`tools/generate_ddc.c`, a CLion run configuration of
its own: choose **radar_generate_ddc** and press *Run*) does what
`../generate_ddc_files.m` does. It loads the compiled catalog and the input
tables named in `cfg.files`,
simulates every active PRI of the schedule (`cfg.sim.nScans`,
`cfg.sim.sectors_deg`) up to the DDC output and writes the DDC files of the
simulator, `ddc_<n>.mat` (I, Q int16 [nDdc x nElements], `hdr` with every
field of `pulse_header.m`), into `cfg.io.ddcFolder`, and with
`cfg.io.saveRaw` (or `--raw`) the raw ADC data `pulse_<n>.mat` into
`cfg.io.rawFolder` (`cfg.io.matFormat`: `-v6`, or `-v7` compressed with zlib).
`radar_stream_send` then sends them to the receiver. Per PRI, as
`generate_rx_signal.m`, `adc_sample.m` and `ddc.m`: the targets (radar
equation, element phases, two-way patterns, Swerling 1 per antenna pass,
maneuvers of `target_state.m`) on the 30 MHz IF of every sub-pulse that is on (LO tuned to its carrier), the
terrain clutter (`clutter_terrain.m`: land, mountains, hills, desert, sea,
shapes, shadowing, elevation groups; sigma0 from `cfg.clutter.cnr_dB` as
`clutter_cnr.m`; Rayleigh cells with the Gaussian or exponential internal
motion; FFT convolution with the IF pulse), the transmitter leakage, the STC,
thermal noise, the receiver gain, the 16-bit ADC with its noise (ENOB), and
the fixed-point two-stage DDC (NCO fixed at the 30 MHz IF,
rounding and saturation of both stages). The PRIs run in parallel (OpenMP).

| Option | Meaning |
|---|---|
| `--set STATEMENT` | an assignment applied to the compiled settings (repeatable), e.g. `--set "cfg.sim.sectors_deg = [20 45];"` |
| `--out FOLDER` | the DDC files (default `cfg.io.ddcFolder`) |
| `--raw`, `--no-raw` | also / not the raw ADC data (default `cfg.io.saveRaw`) |
| `--threads N` | PRIs in parallel (default: all cores) |
| `--targets FILE` | the targets from a CSV file (`name,rcs_m2,x,y,z,vx,vy,vz[,tStart,turn_dps,accelAlong,accelUp]...`, written by `export_targets_csv(cfg.targets, FILE)`) instead of `cfg.scenario.type` (`'six'`, `'challenge'`, `'random'`) |
| `--max-pulses N` | only the first N active PRIs |
| `--quiet` | print only errors and warnings |

```sh
radar_receiver_linux/build/radar_generate_ddc --set "cfg.sim.sectors_deg = [20 45];" --no-raw
radar_receiver_linux/build/radar_stream_send output/ddc_pulses --port 50000
```

Random numbers: the RCS of every scan, a random scenario and the clutter map
come from one stream seeded with `cfg.sim.seed`; every PRI has its own
stream (seed and pulse number), so the files do not depend on the number of
threads (`test_generate_ddc_c`). They are not MATLAB's numbers (another
generator): the same statistics. Without noise, clutter fluctuation and
Swerling fluctuation the files equal those of `generate_ddc_files.m`
(headers equal; at most a few samples 1 LSB apart, MATLAB sums the signal in
single precision), also with the 4 MHz output, other carriers, a sub-pulse
off and phase codes; with fixed clutter reflectivities (environment variable
`RADAR_GEN_FIXED_CLUTTER=1`, for that test) over the mountains and the hills
as well. The generator requires a quantized ADC (`cfg.adc.quantize = true`).

## Options

The signal-processing switches and display selectors remain available for
configuration compatibility. The capture worker supplies no signal-derived
profiles, video, range-Doppler maps, detections, plots or tracks.

| Option | Meaning |
|---|---|
| `--config FILE` | optional binary profile overriding the settings compiled from `config/radar_config.h` |
| `--port N` | UDP port of the DDC stream (default 50000) |
| `--format rddc\|vbdr` | packet format of the DDC stream (default: `cfg.udp.format` of the configuration; `vbdr`: the VBDR board, see below) |
| `--config-set STMT`, `--no-board` | the Radar Settings of the PPI (see Radar Settings below) |
| `--record FILE` | also store every received datagram in FILE |
| `--replay FILE` | read the datagrams from a recorded FILE instead of the network (as fast as possible) |
| `--ppi` | show the interactive PPI (Qt build, see below) |
| `--ppi-snapshot FILE` | save the PPI as a PNG at the end and close it |
| `--ppi-show MODE` | what the PPI shows at the start: `plots` (default, after the plot extractor), `detections` (detections before it), `both`, `video` (raw video display), `dbf` (DBF output of the selected beam; only with the DBF), `slc` (sidelobe canceller output of the selected beam; only with the SLC) or `mf` (pulse compression output of the selected beam); a mode that is not available shows the plots |
| `--ppi-beam N` | the beam after the DBF of `dbf`, `slc`, `mf` and the range-Doppler tab at the start (default 1; also in the panel) |
| `--ppi-tab TAB` | tab at the start: `ppi` (default) or `rd` (range-Doppler map of the selected beam next to a small PPI) |
| `--ppi-rd-plot P` | plot below the range-Doppler map at the start: `spectrum` (default, Doppler spectrum of a range bin) or `range` (range profile of a Doppler bin); also in the selector on top of that plot |
| `--ppi-rd-rate HZ` | range-Doppler maps per second handed to that tab (default `cfg.display.rdRate_Hz` in the configuration, 10) |
| `--cfar-threshold DB` | configured CFAR threshold factor 10 log10(alpha) in dB for the selected detector and window (default: the configuration, i.e. the method's Pfa); can also be changed in the PPI |
| `--log-dir DIR` | start a capture log into `DIR/<name>` (also sets the folder field in *Controls*) |
| `--log-name NAME` | name of the log folder (default `log_<date>_<time>`) |
| `--log-blocks LIST` | blocks of the log, comma separated: `ddc`, `dbf`, `slc` (only with the SLC), `mf`, `doppler`, `detection` (default `ddc,detection`), and `screen`: with `--ppi` the video of the window |
| `--ffmpeg PATH` | the ffmpeg program of the screen recording (default: `ffmpeg` next to `radar_receiver`, else the one on `PATH`) |
| `--record-audio SPEC` | sound of the screen recording: `auto` (default: the default microphone), `none`, or an ffmpeg input `FORMAT:DEVICE` (`-f FORMAT -i DEVICE`), e.g. `pulse:default`, `alsa:hw:1,0` |
| `--record-fps N` | frames per second of the screen recording (default 10) |
| `--serial DEVICE` | select a serial port (e.g. `/dev/ttyUSB0`) |
| `--baud N` | serial baud rate (default 921600) |
| `--serial-content X` | `detections` (default: the pruned CFAR detections of every CPI update) or `plots` |
| `--threads N` | retained thread-count parameter. DBF input capture uses one worker |
| `--mf auto\|direct\|fft` | retained matched-filter selection |
| `--update-every N` | configured update interval in pulses (default from the configuration: 1) |
| `--plots-csv FILE` | plot list (default `plots.csv`; `''` = none) |
| `--detections-csv FILE` | all pruned CFAR detections (default none) |
| `--tracks-csv FILE` | every track update and deletion: id, confirmed, deleted, time, x, y, z, vx, vy, vz (East, North, up relative to the antenna), hits, misses, ax, ay, az (0 with the constant-velocity model) (default none) |
| `--idle-timeout S` | stop when no PRI arrived for S seconds after the first one (default 0 = never) |
| `--quiet` | suppress per-plot and track messages (default from `cfg.console.plots`) |
| `--print-plots` | print them (overrides `cfg.console.plots = false`) |
| `--queue N` | PRIs buffered between the input thread and the processing (default 64) |
| `--no-skip` | retain the configured update schedule during input backlog |
| `--rt-priority N` | Linux: SCHED_FIFO priority N (1 ... 98) of the capture worker, N + 1 for the UDP input thread (the PPI stays at normal priority); see "Linux and real time" |
| `--cpus LIST` | Linux: CPUs available to the capture worker, e.g. `2-7` or `2,4,6` |
| `--input-cpus LIST` | Linux: CPUs of the UDP input thread (default: those of `--cpus`) |
| `--mlock` | Linux: lock all memory of the process (`mlockall`), so the processing gets no page faults |

Ctrl+C (or closing the PPI window) stops the receiver. The open plots are
closed and the processing times are printed.

## Input: UDP packets

Each RDDC datagram is a 64-byte little-endian header followed by int16 (I, Q)
pairs, channel after channel (see "Raw data and UDP format" in
`../README.md`). The receiver reassembles every PRI from its packets in any
order. It ignores duplicates and foreign datagrams, drops PRIs with missing
packets (counted as incomplete), and follows the sender when it restarts.

The input thread queues complete PRIs. A live PRI that arrives when the queue
is full is dropped and counted. File replay waits for queue space. The
receiver validates the incoming channel count, sample count, rates and
configured receive intervals. Use the same input layout for sender and receiver.

For a 48-channel configuration (about 1400 DDC samples
per PRI and 1000 PRIs/s), the stream is 340 MB/s (2.7 Gbit/s). It needs
10 Gbit Ethernet, and the socket receive buffer should be large. The
receiver asks for 32 MB; on Linux, allow it with
`sysctl -w net.core.rmem_max=33554432`.

**VBDR stream** (`--format vbdr`, or `cfg.udp.format = 'vbdr'` in the
configuration, see "VBDR stream and board control" in `../README.md`): every
PRI is one stream of N packets with a 28-byte label (stream number, packet
number, N, `Loss=`); the packets of a stream are kept until all N arrived
(in any order, duplicates ignored), then the two halves are joined and the
4 channels sorted into the PRI. A stream with a missing packet is dropped
when the next one starts (counted as incomplete). The PRI time comes from
the PRTs of the streams (the first at 0; lost streams estimated), the scan
from the azimuth wrap, the stagger position from the current PRT and the
DDC layout from the configuration; at the end the receiver prints the
streams that never arrived and the last `Loss=` of the board.

## Radar Settings (VBDR board)

With `--ppi`, the tab *Controls* has the section **Radar Settings** below
*Logging* (see "Radar Settings of the PPI" in `../README.md`): Radar Mode,
Phase Code, Stagger Pattern, RPM, STC Main, STC Auxiliary, Gain Main, Gain
Auxiliary, Operation Mode, F1 and F2 with Apply, Reset defaults for this mode
/ for all modes, Export / Import settings (MAT-file), and the status. Each
Auxiliary dropdown lists the options shared by J1, J2 and J3 and applies the
selection to all three. It shows *Mixed* when their settings differ. A
thread of its own (`board_control.c`) writes every change to the board
(`board_link.c`: `CNTL W 0xAA 0xVV` to `cfg.board.host:port`, answers on
`cfg.board.replyPort`), reads it back, and keeps the confirmed settings of
every mode until the program ends. After a confirmed change, the worker
loads the selected mode's receiver configuration, applies the confirmed
options and updates the display. It logs the change to the console and to
`log_info.txt` when recording. At startup the receiver reads back the board
registers and reports any difference from its configuration.

| Option | Meaning |
|---|---|
| `--config-set STMT` | Apply an override to the native catalog in memory. Repeat for additional settings. |
| `--no-board` | Disable the Radar Settings section and board commands. |

## Outputs

The PPI displays the antenna sweep, range rings, board settings and status.
The plot, track, video, profile and range-Doppler views have no measured
returns. The existing CSV and serial output formats represent empty result
sets. A zero-length extractor or tracker input contains no plot or detection
records.

*Controls* provides logging and screen recording as well as Radar Settings.
The DDC log stores raw I/Q with the PRI header, and the receiver parameter log
records the configuration. Removed processing stages supply no data to their
log selections. The range-Doppler tab and the processing controls can still
be inspected. *Save screenshot* saves the selected tab and panel as PNG.

Raw DDC logs are written as `ddc/ddc_<n>.mat` with `I` and `Q` as int16
arrays (samples × channels) and `hdr` as the PRI header. The files use the
same format as the simulator and can be replayed with `radar_stream_send`.
`radar_parameters.mat` records the settings at log start. For window
recordings, install ffmpeg and select *Screen record* in *Controls*.
`--record-audio none` records video only. *Stop logging* flushes queued data
and finalizes `screen_record.mp4`.

**Serial frames** (little-endian; CRC-16/CCITT-FALSE, polynomial 0x1021,
init 0xFFFF, over the bytes after the sync word up to the CRC):

| Frame | Layout |
|---|---|
| Detections (type 1), 16 + 24 N bytes, N <= 200 per frame | `A5 5A`, u8 type = 1, u8 pulse (0 short, 1 long), u32 pulse number, f32 azimuth [deg], u16 N, then N records: u16 beam, u16 range cell, u16 Doppler bin, u16 reserved, f32 range [m], f32 radial velocity [m/s], f32 elevation [deg], f32 SNR [dB]; u16 CRC |
| Plot (type 2), 42 bytes | `A5 5A`, u8 type = 2, u8 pulse, u32 pulse number, f64 time [s], f32 azimuth, range, elevation, radial velocity, SNR, u16 beam, u16 hits, u16 CRC |

`tools/decode_serial.py` decodes data from a port or a recording, for example
`decode_serial.py /dev/ttyUSB0` or `decode_serial.py capture.bin --csv`.

The PPI is interactive:

| Action | Effect |
|---|---|
| mouse wheel | zoom in/out around the cursor (up to x500); rings adapt to the visible range |
| left drag | pan |
| double click, `R`, `Home` | reset the view |
| hover over a plot or detection | data tip: range, azimuth, elevation, radial velocity, SNR, time, sub-pulse, CPI hits (plots), beam/cell/bin, pulse number |
| click on a plot or detection | pin its data tip on the display (click again to remove it) |
| right click | options: show plots / detections / both, short/long pulse, plot labels, range rings, antenna trail, plots shown (until the antenna passes again / two scans / all until cleared), minimum SNR, reset view, clear display, remove data tips, pause, save a screenshot |
| `+` `-`, arrows | zoom, pan |
| `C` | remove the pinned data tips |
| `D` | next display mode (plots / detections / both) |
| space, *Pause display* button | pause/resume the display (the processing continues; no new plots, video or range-Doppler map are taken, those of the pause are shown on resume, up to the queue limits) |
| `S` | save a screenshot (PNG) |
| `T` | show/hide the tracks |

The status line shows the zoom and the range, azimuth and east/north
position of the cursor.

## Linux and real time

The receiver builds and runs on Linux as it is (all tests run on Linux);
nothing has to be changed. For CLion and Qt on Ubuntu 24.04 / Debian 12:

```sh
sudo apt install build-essential cmake qt6-base-dev zlib1g-dev
```

(OpenMP comes with GCC; Qt 5 works too: `qtbase5-dev`.) In CLion open the
`radar_receiver_linux` folder and choose the Release profile. Allow the large UDP
receive buffer (2.7 Gbit/s with 48 elements) and, for `--serial`, the serial
port:

```sh
echo 'net.core.rmem_max=33554432' | sudo tee /etc/sysctl.d/90-radar.conf
sudo sysctl --system
sudo usermod -aG dialout $USER
```

**Ubuntu real-time kernel** (https://ubuntu.com/real-time, PREEMPT_RT).
From Ubuntu 26.04 on it is in the normal archive, free and without Ubuntu
Pro:

```sh
sudo apt install ubuntu-realtime
sudo reboot
uname -v                            # contains PREEMPT_RT
```

Ubuntu 22.04 and 24.04 need Ubuntu Pro (free for personal use on up to 5
machines): `sudo pro attach <token>`, `sudo pro enable realtime-kernel`.
The previous kernel stays installed and can be chosen in the GRUB menu
(Esc or Shift while booting); remove the real-time one with
`sudo apt remove ubuntu-realtime` and its `linux-image-*realtime*`
packages. Before installing it, measure whether it is needed at all: the
average processing time does not get shorter (the kernel bounds the delays,
it does not speed up the processing; throughput can even drop a little),
and with the PRI queue of the input thread delays of a few ms cost no PRI.
`sudo apt install rt-tests; sudo cyclictest -m -p 90 -t -i 200 -D 5m` shows
the largest scheduling delay (`Max`, us) of this computer under its normal
load. The proprietary NVIDIA driver and DKMS modules (VirtualBox, some
Wi-Fi drivers) may not build for the real-time kernel.
(For Intel Core / Atom CPUs Ubuntu also offers `--variant=intel-iotg`, the
same kernel with Intel's time-coordinated computing support; the generic
variant is enough here.) The real-time kernel bounds the time until a
thread of high priority runs, but only threads with a real-time priority
profit from it: the receiver therefore sets it itself (nothing else changes
in the program):

```sh
radar_receiver --config cfg.bin --ppi --rt-priority 40 --cpus 2-7 --input-cpus 1 --mlock
```

* `--rt-priority 40` assigns SCHED_FIFO 40 to the capture worker and 41 to
  the UDP input thread. The Qt GUI keeps its normal priority.
* `--cpus 2-7` limits the capture worker to those CPUs. `--input-cpus 1`
  binds the UDP input thread to CPU 1.

* `--mlock`: all memory is locked (`mlockall`) and freed memory stays in the
  process, so no buffer causes a page fault during the processing.

Without the permission the receiver prints a warning and runs with normal
priority (or unlocked memory). Allow it once for the user (log in again):

```sh
echo "$USER - rtprio 95"          | sudo tee -a /etc/security/limits.d/90-radar.conf
echo "$USER - memlock unlimited"  | sudo tee -a /etc/security/limits.d/90-radar.conf
```

or for the program: `sudo setcap cap_sys_nice,cap_ipc_lock+ep radar_receiver`
(again after every build). Further settings of the system that make the
timing steadier (none is needed to run the receiver):

* keep the processing CPUs free of other work: kernel parameters
  `isolcpus=2-7 nohz_full=2-7 rcu_nocbs=2-7` (in `GRUB_CMDLINE_LINUX`,
  then `sudo update-grub`); the receiver's `--cpus 2-7` still uses them;
* the interrupts of the network card on the CPU of the input thread or next
  to it: `/proc/irq/<n>/smp_affinity_list` (stop `irqbalance`);
* CPU frequency governor `performance` (`cpupower frequency-set -g
  performance`), and in the BIOS/UEFI deep C-states off when the latency
  still varies.

## Sending DDC files or a recording with the PRI timing (`radar_stream_send`)

`radar_stream_send` sends recorded DDC data over UDP at the real PRI rate
(or `--speed X` times faster), so the receiver can be tested in real time
without MATLAB. The source is either

* a folder of DDC files `ddc_<n>.mat`, written by the simulator with
  `cfg.io.saveDdc = true` (one file per PRI: `I`, `Q`, `hdr`), or
* a stream recorded with `radar_receiver --record FILE`.

The data are not processed: every PRI of a DDC file is split into exactly
the datagrams that the simulator sends live (`udp_make_packets.m`), with
`--payload` bytes of samples per datagram; a recording is sent datagram by
datagram as it was received.

```sh
radar_stream_send ../output/ddc_pulses --host 192.168.1.20 --port 50000
radar_stream_send ../output/ddc_pulses --payload 8192 --spread 0.8 --timing-csv timing.csv
radar_receiver --config cfg.bin --port 50000 --record stream.rec   # while MATLAB streams
radar_stream_send stream.rec --port 50001 --loops 10
```

| Option | Default | Meaning |
|---|---|---|
| `--host H`, `--port N` | 127.0.0.1, 50000 | destination (IPv4) |
| `--speed X` | 1 | replay speed (0 = as fast as possible) |
| `--payload BYTES` | 1400 | DDC bytes per datagram (DDC files only; 1400 fits a 1500-byte MTU) |
| `--spread F` | 0 | send the datagrams of a PRI evenly over the fraction F of the PRI instead of as one burst |
| `--no-gaps` | | a skipped sector (gap in the pulse numbers) lasts one PRI instead of its real duration |
| `--catch-up` | | after a late PRI, send the next ones at once until the original schedule is reached (default: keep the PRI spacing, no burst) |
| `--loops N` | 1 | send the data N times; pulse numbers and times continue |
| `--queue N` | 256 | PRIs read ahead (filled before the first PRI is sent) |
| `--timing-csv FILE` | | scheduled and real send time and delay of every PRI |
| `--quiet` | | only the summary |
| `--format rddc\|vbdr` | rddc | `vbdr`: the DDC files as the streams of the VBDR board (the first 4 channels; a recorded VBDR stream is sent as it is), and the board commands are answered (printed) |
| `--vbdr-payload BYTES` | 1400 | bytes per VBDR packet (`cfg.udp.vbdr.payloadBytes`) |
| `--board-port N`, `--board-reply H:P` | 5000, 127.0.0.1:5100 | the board commands (VBDR) |
| `--no-board` | | do not answer them |

Timing:
* The send time of every PRI is its PRI start time from the header
  (`hdr.time_s`) divided by `--speed`, on one monotonic clock: errors do not
  accumulate. The sender sleeps until 2 ms before the send time (20 ms on
  Windows, where `Sleep` can wake a timer tick late) and busy-waits for the
  rest. On this 4-vCPU VM, with nothing else running, the PRIs left with a
  median delay of 0.1 us and the PRI intervals were within 13 ... 34 us
  (99 %) of the 1 ms PRI, 1000 PRIs/s at 2.2 Gbit/s with 1400-byte payloads.
  Late PRIs come from the operating system (the VM stalled the process for
  up to a few ms now and then).
* A reader thread reads and splits the files ahead into a queue of
  `--queue` PRIs, so reading never delays a PRI (1 ms PRI: 256 PRIs =
  0.26 s of data, 88 MB for 48 channels). Reading a 48-channel file takes
  less than 0.5 ms.
* At the end a summary gives the number of late PRIs, the largest and the
  median delay and the error of the PRI intervals.

## Real-time simulator (`radar_live_sim`)

`radar_live_sim` (a run configuration in CLion) is `radar_generate_ddc` in
real time: it simulates every PRI of the selected catalog mode (targets, terrain
clutter, leakage, STC, noise, ADC, fixed-point DDC) and sends it to the
receiver at its PRI time, in the format of `cfg.udp.format` (RDDC or VBDR),
until Ctrl+C. Producer threads (`--threads`, default all cores) simulate the
next PRIs ahead into a ring of 64 PRIs; the main thread sends every PRI on
one clock and answers the board commands in the idle time (it acts as the
board: every command is printed, the registers are kept and read back).

A write of the radar mode, the phase code, F1, F2, the stagger pattern or,
with `cfg.board.sendRpm = true`, the rotation speed (0x32) changes the
simulation: 0.3 s after the last command it loads the selected catalog mode with
the new settings, drops the PRIs simulated ahead and goes on from the time,
azimuth and pulse number reached. STC, gain and the operation mode are only
stored. With the receiver's PPI (Radar Settings) this gives a closed loop:
choose another mode in the PPI, the simulator switches, the receiver
uses the new input configuration.

```sh
radar_live_sim                                        # compiled UDP and board defaults, until Ctrl+C
radar_live_sim --format vbdr --set "cfg.ant.nElements = 1;" --fidelity fast
radar_live_sim --set "cfg.sim.sectors_deg = [20 60];" --speed 0.25 --threads 2
```

| Option | Default | Meaning |
|---|---|---|
| `--set STMT` | compiled catalog | as `radar_generate_ddc` |
| `--host H`, `--port N` | `cfg.udp.host`, `cfg.udp.port` | the receiver |
| `--format rddc\|vbdr` | `cfg.udp.format` | packet format |
| `--payload BYTES` | `cfg.udp.payloadBytes` (VBDR: `cfg.udp.vbdr.payloadBytes`) | bytes per datagram |
| `--threads N` | all cores | producer threads |
| `--targets FILE.csv` | `cfg.scenario` | targets (as `radar_generate_ddc`) |
| `--fidelity full\|fast` | `cfg.sim.liveFidelity` | `full`: as `radar_generate_ddc`; `fast`: the signal at the DDC rate (targets, leakage, STC, noise; no terrain clutter, no ADC clipping, the pulse not shaped by the DDC filters) |
| `--board-port N`, `--board-reply H:P` | `cfg.board.port`, `cfg.board.pcHost:replyPort` | the board commands |
| `--no-board` | | do not answer the board commands |
| `--speed X` | 1 | send X times as fast as real time (e.g. 0.25 when the receiver runs on the same slow computer) |
| `--max-pulses N`, `--duration S` | | stop after N PRIs / S seconds of simulated time |
| `--quiet` | | only errors and the summary |

The schedule is endless (`cfg.sim.nScans` is not used); `cfg.sim.sectors_deg`
limits the PRIs simulated and sent, the time and azimuth advance outside
the sectors too. When the producers cannot keep up, the PRIs go out later
than their time and the simulated time runs slower than the real time: the
PRTs in the stream stay those of the radar, and the progress line (every
5 s) says how many PRIs were late and how far the simulation is behind.

## Tests

Run the Linux receiver suite with the CMake/CTest commands in **Build**.
It covers DDC capture, configuration files, UDP reassembly, recording and
replay, the board command/reply protocol, plot extraction and the tracker.
Qt builds also exercise the PPI off-screen.
