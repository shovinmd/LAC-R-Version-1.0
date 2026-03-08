#pragma once
#include <Arduino.h>

void drawCameraScreen();
void drawCameraScreen(uint8_t selectedIndex);
void updateCameraSelection(uint8_t previousIndex, uint8_t selectedIndex);
