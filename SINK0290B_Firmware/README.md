# Tiny 2040 + SINK0290B

Cringy 296x128 monochrome video on a [Surenoo 290B1-B0W](https://www.aliexpress.us/item/3256805040417601.html) e-paper display using an SSD1680Z controller.

Frames arrive through the Tiny 2040 USB serial port.

Module information is below for historical purpose.

<img src="README.Images/FrontBack.png" alt="SINK0290B front and back" style="zoom:43%;" />

<img src="README.Images/Drawings.png" alt="Display dimensions" style="zoom:43%;" />

<img src="README.Images/Pinout.png" alt="Display pinout" style="zoom:80%;" />

<img src="README.Images/MCU.png" alt="MCU connection" style="zoom:50%;" />



## Wiring

| Tiny 2040 | Display |
|---|---|
| 3V3 | VCC |
| GND | GND |
| GP2 | SCL |
| GP3 | SDA |
| GP4 | RES |
| GP5 | DC |
| GP1 | CS |
| GP6 | BUSY |



## Build

Run `./docker_build.sh`, flash `build/sink0290b_video.uf2`, then select its USB COM port in `VideoSenderDotNET`.



## Turbo Refresh

Turbo refresh uses a minimal two-frame waveform at 125 Hz, skips the settle phase and per-frame power ramp, and drives the panel at the SSD1680's maximum legal ±17 V source voltage. This reduces refresh time at the cost of weaker transitions, heavy ghosting, and likely accelerated panel wear.

On this display, it increased the displayed rate from ~1 FPS to ~20 FPS.

Turbo refresh is enabled by default. Set `SSD1680_AGGRESSIVE_LUT` to `0` in `main.c` to restore the original partial-refresh mode. Full cleanup refreshes still use `0xF7` when enabled.
