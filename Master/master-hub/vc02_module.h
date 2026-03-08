#pragma once

#include <Arduino.h>

void vcInit();
void vcHandleFrames();
void vcForwardModeOverride(const String& modeText);
void vcTriggerGeminiListen();
