#pragma once
#include "Common.h"
#include <d2d1.h>
struct Config {
    fs::path wallpaper;
    std::wstring font = L"Segoe UI", dateFormat = L"dddd, d MMMM yyyy";
    float fontSize = 72, dateSize = 24, x = 64, y = 64, shadowOffset = 3;
    D2D1_COLOR_F color{1,1,1,1}, shadowColor{0,0,0,0.65f};
    bool use24Hour = true, showSeconds = true;
    bool centeredClock = false;
    std::wstring weekdayFont = L"Anurati";
    float weekdaySize = 80;
    float clockXPercent = 50, clockYPercent = 50;
    static Config Load(const fs::path& path);
};
