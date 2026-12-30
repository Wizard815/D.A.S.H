// A first sketch for the simulator: blinks a pin, prints to Serial, and draws
// on the screen. Tap the screen to reset the count.
// Unlike the Arduino IDE, declare a function before you use it.
#include <TFT_eSPI.h>

TFT_eSPI tft;
int count = 0;

void show() {
  tft.fillRect(0, 100, 320, 60, TFT_BLACK);
  tft.drawString(String(count), 160, 130, 7);
}

void setup() {
  Serial.begin(115200);
  pinMode(22, OUTPUT);
  tft.init();
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.drawString("Blink count", 160, 60, 4);
  tft.drawString("Tap to reset", 160, 420, 4);
  show();
}

uint32_t last = 0;

// No long delay(): the touch screen has to be read often, as on the board.
void loop() {
  uint16_t x, y;
  if (tft.getTouch(&x, &y)) {
    count = 0;
    Serial.printf("touched %u,%u: count reset\n", x, y);
    show();
  }
  if (millis() - last >= 1000) {
    last = millis();
    count++;
    digitalWrite(22, count % 2);
    Serial.printf("count %d\n", count);
    show();
  }
  delay(20);
}
