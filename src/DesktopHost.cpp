#include "DesktopHost.h"
namespace {
bool ClassIs(HWND w, const wchar_t* name) {
    wchar_t s[128]{}; GetClassNameW(w,s,128); return wcscmp(s,name)==0;
}
HWND FindHost(HWND& iconLayer) {
    HWND progman=FindWindowW(L"Progman",nullptr);
    if (!progman) return nullptr;
    DWORD_PTR result=0;
    // Undocumented shell handshake. Never send synchronously without a timeout.
    SendMessageTimeoutW(progman,0x052C,0xD,0,SMTO_ABORTIFHUNG,500,&result);
    SendMessageTimeoutW(progman,0x052C,0xD,1,SMTO_ABORTIFHUNG,500,&result);
    HWND icons=FindWindowExW(progman,nullptr,L"SHELLDLL_DefView",nullptr);
    if (icons && (GetWindowLongPtrW(progman,GWL_EXSTYLE)&WS_EX_NOREDIRECTIONBITMAP)) {
        iconLayer=icons;
        return progman;
    }
    SendMessageTimeoutW(progman,0x052C,0,0,SMTO_ABORTIFHUNG,500,&result);
    HWND found=nullptr;
    EnumWindows([](HWND top, LPARAM data)->BOOL {
        if (!FindWindowExW(top,nullptr,L"SHELLDLL_DefView",nullptr)) return TRUE;
        HWND w=FindWindowExW(nullptr,top,L"WorkerW",nullptr);
        if (w && !FindWindowExW(w,nullptr,L"SHELLDLL_DefView",nullptr)) {
            *reinterpret_cast<HWND*>(data)=w; return FALSE;
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&found));
    if (found) return found;
    // Some newer shell layouts place the wallpaper WorkerW under Progman.
    for (HWND w=GetWindow(progman,GW_CHILD); w; w=GetWindow(w,GW_HWNDNEXT)) {
        if (ClassIs(w,L"WorkerW") && !FindWindowExW(w,nullptr,L"SHELLDLL_DefView",nullptr)) return w;
    }
    return nullptr; // Do not cover icons by guessing Progman or an arbitrary WorkerW.
}
}
bool DesktopHost::Valid(HWND child) const {
    return IsWindow(host) && IsWindow(child) && GetParent(child)==host;
}
bool DesktopHost::Attach(HWND child) {
    HWND iconLayer=nullptr;
    host=FindHost(iconLayer); if (!host) return false;
    POINT origin{0,0}; MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromPoint(origin,MONITOR_DEFAULTTOPRIMARY),&mi)) return false;
    monitor=mi.rcMonitor; work=mi.rcWork;
    SetWindowLongPtrW(child,GWL_STYLE,WS_CHILD|WS_CLIPSIBLINGS|WS_CLIPCHILDREN);
    SetLastError(ERROR_SUCCESS);
    HWND previous=SetParent(child,host);
    if (!previous && GetLastError()!=ERROR_SUCCESS) return false;
    if (iconLayer) {
        SetWindowLongPtrW(child,GWL_EXSTYLE,GetWindowLongPtrW(child,GWL_EXSTYLE)|WS_EX_LAYERED);
        if (!SetLayeredWindowAttributes(child,0,255,LWA_ALPHA)) return false;
    }
    RECT r=monitor;
    MapWindowPoints(HWND_DESKTOP,host,reinterpret_cast<POINT*>(&r),2);
    return SetWindowPos(child,iconLayer?iconLayer:HWND_BOTTOM,r.left,r.top,r.right-r.left,r.bottom-r.top,
        SWP_NOACTIVATE|SWP_FRAMECHANGED|SWP_SHOWWINDOW)!=FALSE;
}
