#pragma once
#include "Common.h"
struct PolicyState {
    bool battery=false, fullscreen=false, covered=false, locked=false, displayOff=false, manual=false;
    bool Pause() const { return battery||fullscreen||covered||locked||displayOff||manual; }
    bool Hidden() const { return covered||locked||displayOff; }
};
PolicyState EvaluatePolicy(const RECT& monitor, const RECT& work, bool locked, bool displayOff, bool manual);
