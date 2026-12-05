#include "VideoPlayer.h"
#include <chrono>
#include <winternl.h>
namespace {
void RequireHardwareOnlyOS() {
    using RtlGetVersionFn=LONG (WINAPI*)(PRTL_OSVERSIONINFOW);
    auto fn=reinterpret_cast<RtlGetVersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));
    RTL_OSVERSIONINFOW version{}; version.dwOSVersionInfoSize=sizeof(version);
    if (!fn || fn(&version)!=0 || version.dwBuildNumber<26200)
        throw std::runtime_error("Strict GPU video requires Windows 11 25H2 (build 26200+) or newer. Static wallpaper still works.");
}
}
void VideoPlayer::Start(const fs::path& path,ID3D11Device* device,HWND notify,bool paused) {
    Stop(); RequireHardwareOnlyOS();
    notify_=notify; stop_=false; paused_=paused; resetClock_=true;
    thread_=std::thread(&VideoPlayer::Run,this,path,ComPtr<ID3D11Device>(device));
}
void VideoPlayer::Stop() {
    { std::lock_guard lock(mutex_); stop_=true; }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    std::lock_guard lock(mutex_); latest_.Reset(); error_.clear();
}
void VideoPlayer::Pause(bool value) {
    { std::lock_guard lock(mutex_);
      if (paused_==value) return;
      paused_=value; resetClock_=true;
      if (value) latest_.Reset();
    }
    cv_.notify_all();
}
ComPtr<IMFSample> VideoPlayer::TakeFrame() {
    std::lock_guard lock(mutex_); ComPtr<IMFSample> s; s.Swap(latest_); return s;
}
std::string VideoPlayer::TakeError() {
    std::lock_guard lock(mutex_); return std::exchange(error_,{});
}
void VideoPlayer::Run(fs::path path,ComPtr<ID3D11Device> device) {
    HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    try {
        Check(com,"Decoder COM initialization");
        UINT token=0; ComPtr<IMFDXGIDeviceManager> manager;
        Check(MFCreateDXGIDeviceManager(&token,&manager),"Create DXGI manager");
        Check(manager->ResetDevice(device.Get(),token),"Attach decoder to GPU");
        ComPtr<IMFAttributes> attributes; Check(MFCreateAttributes(&attributes,8),"Create reader attributes");
        Check(attributes->SetUnknown(MF_SOURCE_READER_D3D_MANAGER,manager.Get()),"Set D3D manager");
        Check(attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS,TRUE),"Enable hardware transforms");
        // Requires the 25H2 SDK declaration AND the runtime gate above. Older Windows
        // may silently ignore unknown attributes, so setting the GUID alone is unsafe.
        Check(attributes->SetUINT32(MF_READWRITE_USE_ONLY_HARDWARE_TRANSFORMS,TRUE),"Require hardware transforms");
        Check(attributes->SetUINT32(MF_READWRITE_D3D_OPTIONAL,FALSE),"Disallow system-memory output");
        Check(attributes->SetUINT32(MF_SOURCE_READER_DISABLE_DXVA,FALSE),"Enable DXVA");
        Check(attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING,FALSE),"Disable CPU video processing");
        ComPtr<IMFSourceReader> reader;
        Check(MFCreateSourceReaderFromURL(path.c_str(),attributes.Get(),&reader),"Open video/container (installed MF codecs required)");
        Check(reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS,FALSE),"Disable all streams");
        Check(reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM,TRUE),"Select video only");
        ComPtr<IMFMediaType> output; Check(MFCreateMediaType(&output),"Create NV12 media type");
        Check(output->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video),"Set video major type");
        Check(output->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_NV12),"Set NV12 subtype");
        Check(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,nullptr,output.Get()),
            "No matching hardware decoder/NV12 path; software fallback is disabled");
        ComPtr<IMFMediaType> actual;
        Check(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM,&actual),"Get negotiated video format");
        UINT frameWidth=0,frameHeight=0;
        Check(MFGetAttributeSize(actual.Get(),MF_MT_FRAME_SIZE,&frameWidth,&frameHeight),"Get visible frame size");
        if (!frameWidth || !frameHeight) throw std::runtime_error("Empty video dimensions");
        UINT aspectN=1,aspectD=1;
        MFGetAttributeRatio(actual.Get(),MF_MT_PIXEL_ASPECT_RATIO,&aspectN,&aspectD);
        if (aspectN!=aspectD || MFGetAttributeUINT32(actual.Get(),MF_MT_VIDEO_ROTATION,0)!=0)
            throw std::runtime_error("MVP requires square pixels and no rotation metadata");
        UINT interlace=MFGetAttributeUINT32(actual.Get(),MF_MT_INTERLACE_MODE,MFVideoInterlace_Progressive);
        if (interlace!=MFVideoInterlace_Progressive) throw std::runtime_error("MVP requires progressive video");
        UINT transfer=MFGetAttributeUINT32(actual.Get(),MF_MT_TRANSFER_FUNCTION,MFVideoTransFunc_709);
        if (transfer==MFVideoTransFunc_2084 || transfer==MFVideoTransFunc_HLG)
            throw std::runtime_error("HDR video needs a separate tone-mapping pipeline; use SDR video");
        UINT matrix=MFGetAttributeUINT32(actual.Get(),MF_MT_YUV_MATRIX,
            frameHeight>576?MFVideoTransferMatrix_BT709:MFVideoTransferMatrix_BT601);
        if (matrix!=MFVideoTransferMatrix_BT709 && matrix!=MFVideoTransferMatrix_BT601)
            throw std::runtime_error("MVP supports BT.601 or BT.709 SDR video");
        UINT range=MFGetAttributeUINT32(actual.Get(),MF_MT_VIDEO_NOMINAL_RANGE,MFNominalRange_16_235);
        using Clock=std::chrono::steady_clock;
        auto anchor=Clock::now(); LONGLONG basePts=0, lastPts=-1, lastDuration=333333;
        bool anchored=false, hadFrame=false;
        for (;;) {
            { std::unique_lock lock(mutex_);
              cv_.wait(lock,[&]{return stop_ || !paused_;}); if (stop_) break; }
            DWORD flags=0; LONGLONG pts=0; ComPtr<IMFSample> sample;
            Check(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM,0,nullptr,&flags,&pts,&sample),"Read GPU video frame");
            if (flags&MF_SOURCE_READERF_ERROR) throw std::runtime_error("Media source reported a decoding error");
            if (flags&MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                throw std::runtime_error("Midstream format changes are not supported by this MVP");
            if (sample) {
                ComPtr<IMFMediaBuffer> buffer; Check(sample->GetBufferByIndex(0,&buffer),"Get video buffer");
                ComPtr<IMFDXGIBuffer> gpuBuffer;
                Check(buffer.As(&gpuBuffer),"Reject non-GPU video sample");
                // Preserve visible dimensions: decoder textures may have padded rows.
                Check(MFSetAttributeSize(sample.Get(),MF_MT_FRAME_SIZE,frameWidth,frameHeight),"Tag visible frame size");
                Check(sample->SetUINT32(MF_MT_YUV_MATRIX,matrix),"Tag video matrix");
                Check(sample->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE,range),"Tag video range");
                if (lastPts>=0 && pts<lastPts) anchored=false;
                std::unique_lock lock(mutex_);
                for (;;) {
                    cv_.wait(lock,[&]{return stop_ || !paused_;}); if (stop_) break;
                    if (!anchored || resetClock_) {
                        anchor=Clock::now(); basePts=pts; anchored=true; resetClock_=false;
                    }
                    auto due=anchor+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<LONGLONG,std::ratio<1,10000000>>(pts-basePts));
                    if (!cv_.wait_until(lock,due,[&]{return stop_||paused_||resetClock_;})) break;
                }
                if (stop_) break;
                bool post=!latest_; latest_=sample;
                lock.unlock(); if (post) PostMessageW(notify_,WM_VIDEO_FRAME,0,0);
                lastPts=pts; hadFrame=true;
                LONGLONG duration=0;
                if (SUCCEEDED(sample->GetSampleDuration(&duration)) && duration>0) lastDuration=duration;
            }
            if (flags&MF_SOURCE_READERF_ENDOFSTREAM) {
                if (!hadFrame) throw std::runtime_error("Video contains no decodable frames");
                // Keep the last frame for its duration before looping, including 1-frame clips.
                { std::unique_lock lock(mutex_);
                  cv_.wait_until(lock,anchor+std::chrono::duration_cast<Clock::duration>(
                    std::chrono::duration<LONGLONG,std::ratio<1,10000000>>(lastPts-basePts+lastDuration)),
                    [&]{return stop_||paused_;}); if (stop_) break; }
                PROPVARIANT start{}; start.vt=VT_I8; start.hVal.QuadPart=0;
                Check(reader->SetCurrentPosition(GUID_NULL,start),"Loop video");
                anchored=false; lastPts=-1; hadFrame=false;
            }
        }
    } catch (const std::exception& e) {
        bool report=false;
        { std::lock_guard lock(mutex_); if (!stop_) { error_=e.what(); report=true; } }
        if (report) PostMessageW(notify_,WM_VIDEO_ERROR,0,0);
    }
    if (SUCCEEDED(com)) CoUninitialize();
}
