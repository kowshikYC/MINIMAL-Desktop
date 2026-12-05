#include "DesktopHost.h"
#include "PowerPolicy.h"
#include "Renderer.h"
#include "VideoPlayer.h"
#include <shellapi.h>
#include <wtsapi32.h>
#include <dbt.h>
#include <memory>
#include <cwctype>
namespace {
constexpr UINT_PTR PolicyTimer=1;
constexpr UINT Reload=100,Edit=101,Startup=102,Pause=103,Exit=104;
constexpr wchar_t ControllerClass[]=L"QuietDesktop.Controller";
constexpr wchar_t WallpaperClass[]=L"QuietDesktop.Wallpaper";
constexpr wchar_t RunKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
class App {
public:
    HWND control=nullptr,window=nullptr;
    DesktopHost desktop;
    VideoPlayer video;
    std::unique_ptr<Renderer> renderer;
    Config config;
    fs::path configPath=ExecutablePath().parent_path()/L"config.json";
    NOTIFYICONDATAW tray{};
    UINT taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
    HPOWERNOTIFY powerNotify=nullptr;
    bool locked=false,displayOff=false,manual=false,shuttingDown=false,failed=false;
    PolicyState policy;
    ULONGLONG lastAttach=0;
    ~App() {
        shuttingDown=true; video.Stop(); renderer.reset();
        if (IsWindow(window)) DestroyWindow(window);
        if (powerNotify) UnregisterPowerSettingNotification(powerNotify);
        if (control) WTSUnRegisterSessionNotification(control);
        Shell_NotifyIconW(NIM_DELETE,&tray);
    }
    void Notice(const std::string& text) {
        auto wide=Wide(text); OutputDebugStringW((wide+L"\n").c_str());
        tray.uFlags=NIF_INFO;
        wcscpy_s(tray.szInfoTitle,L"QuietDesktop");
        wcsncpy_s(tray.szInfo,wide.c_str(),_TRUNCATE); tray.dwInfoFlags=NIIF_WARNING;
        Shell_NotifyIconW(NIM_MODIFY,&tray);
    }
    void AddTray() {
        tray={}; tray.cbSize=sizeof(tray); tray.hWnd=control; tray.uID=1;
        tray.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP; tray.uCallbackMessage=WM_TRAY;
        tray.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
        wcscpy_s(tray.szTip,L"QuietDesktop - right-click for settings");
        Shell_NotifyIconW(NIM_ADD,&tray); tray.uVersion=NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION,&tray);
    }
    bool IsVideo() const {
        auto e=config.wallpaper.extension().wstring();
        for (auto& ch:e) ch=static_cast<wchar_t>(towlower(ch));
        return e==L".mp4" || e==L".webm";
    }
    void DropSurface() {
        video.Stop(); renderer.reset();
        if (IsWindow(window)) DestroyWindow(window);
        window=nullptr; desktop.host=nullptr;
        // Discard posted notifications from the previous player before reusing it.
        MSG m{};
        while (PeekMessageW(&m,control,WM_VIDEO_FRAME,WM_VIDEO_ERROR,PM_REMOVE)) {}
    }
    void Rebuild() {
        DropSurface();
        window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,WallpaperClass,L"QuietDesktop wallpaper",
            WS_POPUP,0,0,1,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!window) throw std::runtime_error("Cannot create wallpaper window");
        if (!desktop.Attach(window)) {
            DestroyWindow(window); window=nullptr;
            throw std::runtime_error("Explorer wallpaper WorkerW unavailable; retrying. Desktop icons remain untouched.");
        }
        renderer=std::make_unique<Renderer>(); renderer->Initialize(window); renderer->SetConfig(config);
        policy=EvaluatePolicy(desktop.monitor,desktop.work,locked,displayOff,manual);
        try {
            if (IsVideo()) video.Start(config.wallpaper,renderer->Device(),control,policy.Pause());
            else renderer->LoadImage(config.wallpaper);
        } catch (const std::exception& e) { Notice(e.what()); }
        if (!policy.Hidden()) renderer->Render();
        failed=false;
    }
    void ReloadConfig() {
        Config next;
        try { next=Config::Load(configPath); }
        catch (const std::exception& e) { Notice(e.what()); return; }
        config=std::move(next); failed=false; Rebuild();
    }
    void Tick() {
        if (shuttingDown || failed) return;
        if (!desktop.Valid(window) || (renderer && !renderer->MatchesWindow(window))) {
            // Hidden controller survives shell-owned child destruction.
            if (GetTickCount64()-lastAttach<5000) return;
            lastAttach=GetTickCount64(); Rebuild();
        }
        policy=EvaluatePolicy(desktop.monitor,desktop.work,locked,displayOff,manual);
        video.Pause(policy.Pause());
        if (renderer && !policy.Hidden()) renderer->Render(); // <=1 Hz while paused/static.
    }
    std::wstring StartupCommand() const { return L"\""+ExecutablePath().wstring()+L"\""; }
    bool StartsWithWindows() const {
        wchar_t value[32768]{}; DWORD size=sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER,RunKey,L"QuietDesktop",RRF_RT_REG_SZ,nullptr,value,&size)==ERROR_SUCCESS
            && value==StartupCommand();
    }
    void ToggleStartup() {
        bool enabled=StartsWithWindows(); HKEY key=nullptr;
        auto result=RegCreateKeyExW(HKEY_CURRENT_USER,RunKey,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr);
        if (result!=ERROR_SUCCESS) throw std::runtime_error("Cannot open per-user startup registry key");
        auto command=StartupCommand();
        result=enabled?RegDeleteValueW(key,L"QuietDesktop"):
            RegSetValueExW(key,L"QuietDesktop",0,REG_SZ,reinterpret_cast<const BYTE*>(command.c_str()),
                static_cast<DWORD>((command.size()+1)*sizeof(wchar_t)));
        RegCloseKey(key);
        if (result!=ERROR_SUCCESS) throw std::runtime_error("Cannot update per-user startup entry");
    }
    void Menu() {
        HMENU menu=CreatePopupMenu(); if (!menu) return;
        AppendMenuW(menu,MF_STRING,Reload,L"Reload config.json");
        AppendMenuW(menu,MF_STRING,Edit,L"Edit config.json");
        AppendMenuW(menu,MF_STRING|(manual?MF_CHECKED:0),Pause,L"Pause video");
        AppendMenuW(menu,MF_STRING|(StartsWithWindows()?MF_CHECKED:0),Startup,L"Start with Windows");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr); AppendMenuW(menu,MF_STRING,Exit,L"Exit");
        POINT p{}; GetCursorPos(&p); SetForegroundWindow(control);
        UINT command=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,p.x,p.y,0,control,nullptr);
        DestroyMenu(menu); PostMessageW(control,WM_NULL,0,0);
        if (command) SendMessageW(control,WM_COMMAND,command,0);
    }
    LRESULT Handle(UINT msg,WPARAM wp,LPARAM lp) {
        if (msg==taskbarCreated) {
            AddTray(); DropSurface(); failed=false; lastAttach=0; return 0;
        }
        switch(msg) {
        case WM_CREATE:
            AddTray();
            WTSRegisterSessionNotification(control,NOTIFY_FOR_THIS_SESSION);
            powerNotify=RegisterPowerSettingNotification(control,&GUID_CONSOLE_DISPLAY_STATE,DEVICE_NOTIFY_WINDOW_HANDLE);
            SetTimer(control,PolicyTimer,1000,nullptr);
            ReloadConfig(); return 0;
        case WM_TIMER: if (wp==PolicyTimer) Tick(); return 0;
        case WM_VIDEO_FRAME: {
            auto frame=video.TakeFrame();
            if (frame && renderer && !policy.Pause()) { renderer->AcceptVideo(frame.Get()); renderer->Render(); }
            return 0;
        }
        case WM_VIDEO_ERROR: {
            auto error=video.TakeError();
            if (!error.empty()) { video.Stop(); Notice(error); } return 0;
        }
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            failed=false; DropSurface(); lastAttach=0; return 0;
        case WM_WTSSESSION_CHANGE:
            if (wp==WTS_SESSION_LOCK) locked=true;
            if (wp==WTS_SESSION_UNLOCK) locked=false;
            Tick(); return 0;
        case WM_POWERBROADCAST:
            if (wp==PBT_POWERSETTINGCHANGE) {
                auto setting=reinterpret_cast<POWERBROADCAST_SETTING*>(lp);
                if (setting && setting->PowerSetting==GUID_CONSOLE_DISPLAY_STATE && setting->DataLength>=sizeof(DWORD)) {
                    DWORD state=0; memcpy(&state,setting->Data,sizeof(state)); displayOff=state==0;
                }
            }
            if (wp==PBT_APMSUSPEND) displayOff=true;
            if (wp==PBT_APMRESUMEAUTOMATIC || wp==PBT_APMRESUMESUSPEND) displayOff=false;
            Tick(); return TRUE;
        case WM_TRAY:
            if (LOWORD(lp)==WM_CONTEXTMENU || LOWORD(lp)==NIN_SELECT || LOWORD(lp)==NIN_KEYSELECT) Menu();
            return 0;
        case WM_COMMAND:
            switch(LOWORD(wp)) {
            case Reload: ReloadConfig(); break;
            case Edit: {
                wchar_t system[MAX_PATH]{}; GetSystemDirectoryW(system,MAX_PATH);
                auto editor=fs::path(system)/L"notepad.exe";
                auto args=L"\""+configPath.wstring()+L"\"";
                if (reinterpret_cast<INT_PTR>(ShellExecuteW(control,L"open",editor.c_str(),args.c_str(),nullptr,SW_SHOWNORMAL))<=32)
                    throw std::runtime_error("Cannot launch Notepad");
                break;
            }
            case Startup: ToggleStartup(); break;
            case Pause: manual=!manual; Tick(); break;
            case Exit: DestroyWindow(control); break;
            }
            return 0;
        case WM_QUERYENDSESSION: return TRUE;
        case WM_ENDSESSION: if (wp) DestroyWindow(control); return 0;
        case WM_CLOSE: DestroyWindow(control); return 0;
        case WM_DESTROY:
            shuttingDown=true; KillTimer(control,PolicyTimer); DropSurface();
            Shell_NotifyIconW(NIM_DELETE,&tray); PostQuitMessage(0); return 0;
        }
        return DefWindowProcW(control,msg,wp,lp);
    }
};
LRESULT CALLBACK ControlProc(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    auto app=reinterpret_cast<App*>(GetWindowLongPtrW(w,GWLP_USERDATA));
    if (msg==WM_NCCREATE) {
        app=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        app->control=w; SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(app));
    }
    if (!app) return DefWindowProcW(w,msg,wp,lp);
    try { return app->Handle(msg,wp,lp); }
    catch (const std::exception& e) {
        // Never unwind C++ exceptions through the Win32 callback boundary.
        // Invalid JSON keeps the prior running config. Graphics/media initialization
        // errors stop rendering until Reload; a missing Explorer host is retried.
        if (msg==WM_COMMAND && LOWORD(wp)!=Reload) { app->Notice(e.what()); return 0; }
        app->video.Pause(true);
        if (!app->desktop.Valid(app->window)) {
            app->DropSurface(); app->lastAttach=GetTickCount64();
        } else app->failed=true;
        app->Notice(e.what()); return 0;
    }
}
LRESULT CALLBACK WallpaperProc(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    if (msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg==WM_NCHITTEST) return HTTRANSPARENT;
    if (msg==WM_ERASEBKGND) return 1;
    if (msg==WM_PAINT) { PAINTSTRUCT ps{}; BeginPaint(w,&ps); EndPaint(w,&ps); return 0; }
    return DefWindowProcW(w,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    HANDLE singleton=CreateMutexW(nullptr,FALSE,L"Local\\QuietDesktop.SingleInstance");
    if (!singleton || GetLastError()==ERROR_ALREADY_EXISTS) { if(singleton) CloseHandle(singleton); return 0; }
    HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED); bool mediaStarted=false; int exitCode=0;
    try {
        Check(com,"Initialize COM"); Check(MFStartup(MF_VERSION,MFSTARTUP_FULL),"Start Media Foundation"); mediaStarted=true;
        WNDCLASSEXW c{sizeof(c)}; c.hInstance=instance; c.lpfnWndProc=ControlProc; c.lpszClassName=ControllerClass;
        if (!RegisterClassExW(&c)) throw std::runtime_error("Register controller class failed");
        c.lpfnWndProc=WallpaperProc; c.lpszClassName=WallpaperClass;
        if (!RegisterClassExW(&c)) throw std::runtime_error("Register wallpaper class failed");
        App app;
        // Hidden TOP-LEVEL window: message-only windows do not receive shell broadcasts.
        HWND controller=CreateWindowExW(WS_EX_TOOLWINDOW,ControllerClass,L"QuietDesktop control",WS_OVERLAPPED,
            0,0,0,0,nullptr,nullptr,instance,&app);
        if (!controller) throw std::runtime_error("Create controller failed");
        MSG msg{}; BOOL result;
        while ((result=GetMessageW(&msg,nullptr,0,0))>0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        if (result<0) exitCode=1;
        if (IsWindow(controller)) DestroyWindow(controller);
    } catch (const std::exception& e) {
        MessageBoxW(nullptr,Wide(e.what()).c_str(),L"QuietDesktop",MB_OK|MB_ICONERROR); exitCode=1;
    }
    if (mediaStarted) MFShutdown();
    if (SUCCEEDED(com)) CoUninitialize(); CloseHandle(singleton); return exitCode;
}
