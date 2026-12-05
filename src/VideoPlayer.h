#pragma once
#include "Common.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <d3d11.h>
#include <thread>
#include <mutex>
#include <condition_variable>
class VideoPlayer {
public:
    ~VideoPlayer() { Stop(); }
    void Start(const fs::path& path, ID3D11Device* device, HWND notify, bool paused);
    void Stop();
    void Pause(bool value);
    ComPtr<IMFSample> TakeFrame();
    std::string TakeError();
private:
    void Run(fs::path path, ComPtr<ID3D11Device> device);
    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool stop_=false, paused_=false, resetClock_=true;
    ComPtr<IMFSample> latest_;
    std::string error_;
    HWND notify_=nullptr;
};
