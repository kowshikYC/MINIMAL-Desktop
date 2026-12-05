#pragma once
#include "Common.h"
struct DesktopHost {
    HWND host = nullptr;
    RECT monitor{}, work{};
    bool Attach(HWND child);
    bool Valid(HWND child) const;
};
