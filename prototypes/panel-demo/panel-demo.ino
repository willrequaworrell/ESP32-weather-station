#include <Arduino.h>
#include "EPD.h"
#include "dashboard_bitmap.h"

static uint8_t framebuffer[EPD_W * EPD_H / 8];

void setup() {
  Serial.begin(115200);
  delay(250);
  Serial.println("Fogland demo: starting");
  pinMode(7, OUTPUT);
  digitalWrite(7, HIGH);
  EPD_GPIOInit();
  Paint_NewImage(framebuffer, EPD_W, EPD_H, Rotation, WHITE);
  Paint_Clear(WHITE);

  Serial.println("Fogland demo: clearing panel");
  EPD_FastMode1Init();
  EPD_Display_Clear();
  EPD_Update();

  Serial.println("Fogland demo: rendering dashboard");
  EPD_GPIOInit();
  EPD_FastMode1Init();
  EPD_ShowPicture(0, 0, 792, 272, dashboard_bitmap, WHITE);
  EPD_Display(framebuffer);
  EPD_FastUpdate();
  EPD_DeepSleep();
  Serial.println("Fogland demo: dashboard refresh complete");
}

void loop() {
  delay(1000);
}
