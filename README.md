# Multisensor Polygraph

E155 final project, Fall 2026 — Ishita Raje and Kathy Guo, Harvey Mudd College

A real-time polygraph that compares heart rate, heart-rate variability and skin conductance against a person's resting baseline and shows a live 0–100 response score on a 3.5" TFT.

- **FPGA (UPduino v3.1):** reads a GSR sensor through an ADS1118 ADC at 32 Hz, buffers samples in block RAM, filters them, detects skin conductance responses, and sends a 16-byte frame to the MCU over SPI.
- **MCU (STM32L432KC):** reads a MAX30102 PPG sensor over I²C at 100 Hz, detects heartbeats, reads the FPGA frame every 10 ms, computes the score, and drives the ILI9488 TFT.

Session: **Start → 30 s calibration → 2 min questioning (six 20 s questions) → summary.** Reset returns to idle.

<!-- TODO: block diagram image, link to final report and demo video -->

## Where to find things

| Path | Contents |
|---|---|
| `fpga/src/final_project.sv` | FPGA top level |
| `fpga/src/` | ADC SPI master, BRAM buffer, IIR filter, baseline/SCR features, frame + SPI slave |
| `fpga/tb/` | Testbenches and ADS1118 / STM32 SPI models |
| `fpga/script/`, `fpga/vectors/` | Python filter model and test vectors |
| `mcu/src/main.c` | 10 ms main loop and build flags |
| `mcu/lib/` | Peripheral drivers (GPIO, TIM, SPI, I²C, USART), sensor and TFT drivers, PPG processing, session and scoring |
| `mcu/test/` | Host-side unit tests (run on a laptop) |
| `mcu/script/` | Python live plotter, PPG model, TFT-vs-UART check |
| `pins.pcf`, `jacquard.json` | UPduino pin assignments and FPGA project |

## Build and run

**FPGA:** synthesize `fpga/src/` (excluding the milestone top `top_1e_link.sv`) with top `final_project` and pins from `pins.pcf`, then program the UPduino.

**MCU:** build `mcu/src/` and `mcu/lib/` for the STM32L432KC and flash. Flags at the top of `main.c` turn subsystems on or off (e.g. `PPG_SYNTHETIC`, `TFT_STATIC_TEST`).

<!-- TODO: name the tools used (Radiant/Jacquard, SEGGER, etc.) -->

**Use:** put one finger on the PPG sensor and the GSR electrodes on two others, press **Start**, sit still for calibration, then answer one question per 20 s slot. The summary shows which question had the largest GSR response.

## Testing

- FPGA: run the testbenches in `fpga/tb/`; `tb_final_project.sv` prints PASS/FAIL. Generate filter vectors first with `python3 fpga/script/gen_filter_vectors.py fpga/vectors`.
- MCU: `cd mcu/test && gcc -I../lib test_session.c ../lib/SESSION.c ../lib/SCORE.c -lm -o test_session && ./test_session`
- Live data: `python3 mcu/script/ppg_plot.py PORT` plots the MCU's UART stream.
