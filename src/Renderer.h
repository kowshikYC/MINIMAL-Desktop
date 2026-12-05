#pragma once
#include "Config.h"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <mfobjects.h>
class Renderer {
public:
    void Initialize(HWND window);
    void SetConfig(const Config& config);
    void LoadImage(const fs::path& file);
    void AcceptVideo(IMFSample* sample);
    void Render();
    ID3D11Device* Device() const { return device_.Get(); }
    bool MatchesWindow(HWND window) const {
        RECT r{};
        return GetClientRect(window,&r) && static_cast<UINT>(r.right)==width_ &&
            static_cast<UINT>(r.bottom)==height_ && static_cast<float>(GetDpiForWindow(window))==dpi_;
    }
private:
    void ClockLayouts();
    Config config_;
    UINT width_=0,height_=0;
    float dpi_=96;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<IDCompositionDevice> composition_;
    ComPtr<IDCompositionTarget> compositionTarget_;
    ComPtr<IDCompositionVisual> compositionVisual_;
    ComPtr<ID2D1Factory1> factory_;
    ComPtr<ID2D1Device> d2device_;
    ComPtr<ID2D1DeviceContext> d2_;
    ComPtr<ID2D1Bitmap1> target_,image_,video_;
    ComPtr<IDWriteFactory> write_;
    ComPtr<IWICImagingFactory> wic_;
    ComPtr<IDWriteTextFormat> timeFormat_,dateFormat_,weekdayFormat_;
    ComPtr<IDWriteTextLayout> timeLayout_,dateLayout_,weekdayLayout_;
    ComPtr<ID2D1SolidColorBrush> foreground_,shadow_;
    std::wstring lastTime_,lastDate_,lastWeekday_;
    ComPtr<ID3D11VideoDevice> videoDevice_;
    ComPtr<ID3D11VideoContext> videoContext_;
    ComPtr<ID3D11VideoProcessorEnumerator> enumerator_;
    ComPtr<ID3D11VideoProcessor> processor_;
    ComPtr<ID3D11Texture2D> videoTexture_;
    ComPtr<ID3D11VideoProcessorOutputView> videoOutput_;
    UINT inputWidth_=0,inputHeight_=0;
};
