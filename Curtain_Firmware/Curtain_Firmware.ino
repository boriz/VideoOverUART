// Video over UART project. Controlling cheap off-the-shelf RGB LED curtain.

#include <FastLED.h>
#include <Adafruit_GFX.h>
#include <FastLED_NeoMatrix.h>

#define MATRIX_PIN 9
#define MATRIX_WIDTH 20
#define MATRIX_HEIGHT 20
#define NUM_LEDS (MATRIX_WIDTH * MATRIX_HEIGHT)
#define FRAME_BYTES ((NUM_LEDS + 7) / 8)

// Configure LED matrix Parameters: array, width, height, pin, arangement
CRGB matrixleds[NUM_LEDS];
FastLED_NeoMatrix* matrix = new FastLED_NeoMatrix(matrixleds, MATRIX_WIDTH, MATRIX_HEIGHT, NEO_MATRIX_TOP + NEO_MATRIX_LEFT + NEO_MATRIX_COLUMNS);

static bool specialChar = false;
static bool inFrame = false;
static uint32_t byte_index = 0;
static uint32_t frameCount = 0;
static uint32_t missedFrames = 0;
static uint32_t lastStatMs = 0;
static uint32_t bytesPerSec = 0;


/*************************** Sketch Code ************************************/
void setup() 
{
  Serial.begin(115200);
  Serial.configure()
  delay(300);

  // Initialize matrix library
  FastLED.addLeds<WS2812, MATRIX_PIN, RGB>(matrixleds, NUM_LEDS); 
  
  matrix->begin();   
  matrix->setBrightness(255);  
  matrix->clear();

  // Fill color
  matrix->fillScreen(matrix->Color(0, 0, 100));
  matrix->show();
  delay(300);  

  Serial.println("Beetle VideoOverUART is ready");
}


// Main loop
void loop() 
{
  while (Serial.available() > 0)
  {
    int c = Serial.read();
    bytesPerSec++;
    if (c < 0) 
    {
      continue;
    }
    uint8_t b = (uint8_t)c;
    
    if (!specialChar && b == 0x69)
    {
      specialChar = true;
      continue;
    }

    if (specialChar)
    {
      specialChar = false;
      if (b == 0x01)
      {
        if (inFrame && byte_index > 0 && byte_index < FRAME_BYTES)
        {
          missedFrames++;
        }
        byte_index = 0;
        inFrame = true;
        continue;
      }
    }

    if (!inFrame)
    {
      continue;
    }

    if (byte_index < FRAME_BYTES)
    {
      // Each byte carries 8 horizontal pixels in row-major order, MSB first.
      uint32_t firstPixelIndex = byte_index * 8;
      for (uint8_t bit = 0; bit < 8; bit++)
      {
        uint32_t pixelIndex = firstPixelIndex + bit;
        if (pixelIndex >= NUM_LEDS)
        {
          break;
        }

        uint16_t color = (b & (0x80 >> bit)) ? matrix->Color(100, 100, 100) : 0;
        uint16_t x = pixelIndex % MATRIX_WIDTH;
        uint16_t y = pixelIndex / MATRIX_WIDTH;
        matrix->drawPixel(x, y, color);
      }

      byte_index++;
      if (byte_index >= FRAME_BYTES)
      {
        matrix->show();
        frameCount++;
        inFrame = false;
      }
    }
  }

  uint32_t now = millis();
  uint32_t elapsedMs = now - lastStatMs;
  if (elapsedMs >= 1000)
  {
    uint32_t fps = (elapsedMs > 0) ? (frameCount * 1000UL / elapsedMs) : 0;
    Serial.print("Missed frames per sec: ");
    Serial.println(missedFrames);
    
    Serial.print("FPS: ");
    Serial.println(fps);

    Serial.print("BPS: ");
    Serial.println(bytesPerSec);
    
    frameCount = 0;
    missedFrames = 0;
    bytesPerSec = 0;
    lastStatMs = now;
  }
}
