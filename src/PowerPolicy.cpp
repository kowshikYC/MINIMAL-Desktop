#include "PowerPolicy.h"
#include <dwmapi.h>
namespace {
bool Candidate(HWND w) {
    DWORD pid=0; GetWindowThreadProcessId(w,&pid);
    if (pid==GetCurrentProcessId() || !IsWindowVisible(w) || IsIconic(w)) return false;
    wchar_t name[128]{}; GetClassNameW(w,name,128);
    if (!wcscmp(name,L"Progman") || !wcscmp(name,L"WorkerW") ||
        !wcscmp(name,L"Shell_TrayWnd") || !wcscmp(name,L"Shell_SecondaryTrayWnd")) return false;
    DWORD cloaked=0;
    if (SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_CLOAKED,&cloaked,sizeof(cloaked))) && cloaked) return false;
    // Conservative: uncertain opacity never counts as fully covering the wallpaper.
    auto ex=GetWindowLongPtrW(w,GWL_EXSTYLE);
    return !(ex&(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW));
}
bool Bounds(HWND w, RECT& r) {
    return SUCCEEDED(DwmGetWindowAttribute(w,DWMWA_EXTENDED_FRAME_BOUNDS,&r,sizeof(r))) || GetWindowRect(w,&r);
}
bool Covers(const RECT& a, const RECT& b) {
    return a.left<=b.left+1 && a.top<=b.top+1 && a.right>=b.right-1 && a.bottom>=b.bottom-1;
}
struct Coverage { HRGN remaining; bool failed=false; };
}
PolicyState EvaluatePolicy(const RECT& monitor,const RECT& work,bool locked,bool displayOff,bool manual) {
    PolicyState p; p.locked=locked; p.displayOff=displayOff; p.manual=manual;
    SYSTEM_POWER_STATUS power{};
    if (GetSystemPowerStatus(&power)) p.battery=power.ACLineStatus==0;
    RECT r{}; HWND foreground=GetForegroundWindow();
    p.fullscreen=Candidate(foreground) && Bounds(foreground,r) && Covers(r,monitor);
    Coverage c{CreateRectRgn(work.left,work.top,work.right,work.bottom)};
    if (!c.remaining) return p;
    // Work area excludes the taskbar: a maximized window should suspend playback.
    // Subtract the union of ordinary opaque windows, including snapped windows.
    EnumWindows([](HWND w,LPARAM data)->BOOL {
        auto& c=*reinterpret_cast<Coverage*>(data); RECT r{};
        if (!Candidate(w) || !Bounds(w,r)) return TRUE;
        HRGN region=CreateRectRgn(r.left,r.top,r.right,r.bottom);
        if (!region) { c.failed=true; return FALSE; }
        // Respect nonrectangular window regions when Windows exposes them.
        HRGN shape=CreateRectRgn(0,0,0,0);
        if (shape && GetWindowRgn(w,shape)!=ERROR) {
            RECT window{}; GetWindowRect(w,&window); OffsetRgn(shape,window.left,window.top);
            CombineRgn(region,region,shape,RGN_AND);
        }
        if (shape) DeleteObject(shape);
        int kind=CombineRgn(c.remaining,c.remaining,region,RGN_DIFF);
        DeleteObject(region);
        if (kind==ERROR) c.failed=true;
        return kind!=NULLREGION && kind!=ERROR;
    },reinterpret_cast<LPARAM>(&c));
    RECT box{}; p.covered=!c.failed && GetRgnBox(c.remaining,&box)==NULLREGION;
    DeleteObject(c.remaining); return p;
}
