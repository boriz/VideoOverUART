# Arduino Beetle + Light Curtain

Random Arduino used in this project is Beetle Leonardo, based on ATMEGA32U4, available from multiple sources, for example [here](https://www.ebay.com/itm/395441935272).

The curtain is this one. It happened to be based on WS2812 addressable RGB LEDs.



## Arduino Wiring

The light Curtain is only 3 pins:

* 5V: connect to the 5V Arduino pin
* LED pin: Connect to Arduino pin 9 (see #define MATRIX_PIN in the code)
* GND: Connected to Arduino GND pin 



## Used Arduino Libraries

* Adafruit BusIO, v1.17.4
* Adafruit GFX Library, v1.12.5
* FastLED, v3.10.3
* FastLED NeoMatrix, v1.1
* Framebuffer GFX, v1.0