#pragma once
#include <Arduino.h>

void drawMenuScreen();
void drawMenuScreen(uint8_t selectedIndex);
void updateMenuSelection(uint8_t previousIndex, uint8_t selectedIndex);
