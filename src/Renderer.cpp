#include "Renderer.h"
#include <d3d10.h>
#include <algorithm>
#include <mfapi.h>
void Renderer::Initialize(HWND window) {
    RECT r{}; GetClientRect(window,&r); width_=r.right; height_=r.bottom;
    if (!width_ || !height_) throw std::runtime_error("Invalid wallpaper window dimensions");
    dpi_=static_cast<float>(GetDpiForWindow(window));
    D3D_FEATURE_LEVEL level{};
    const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
    Check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT|D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
        levels,2,D3D11_SDK_VERSION,&device_,&level,&context_),"Create hardware D3D11 device");
    ComPtr<ID3D10Multithread> protection; Check(context_.As(&protection),"D3D multithread protection");
    protection->SetMultithreadProtected(TRUE); // MF decode and UI rendering share this device.
    ComPtr<IDXGIDevice> dxgi; Check(device_.As(&dxgi),"Get DXGI device");
    ComPtr<IDXGIAdapter> adapter; Check(dxgi->GetAdapter(&adapter),"Get adapter");
    ComPtr<IDXGIFactory2> dxgiFactory; Check(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory)),"Get DXGI factory");
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width=width_; desc.Height=height_; desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count=1; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount=2; desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.Scaling=DXGI_SCALING_STRETCH; desc.AlphaMode=DXGI_ALPHA_MODE_IGNORE;
    if (GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_LAYERED) {
        Check(dxgiFactory->CreateSwapChainForComposition(device_.Get(),&desc,nullptr,&swap_),"Create desktop composition swap chain");
        Check(DCompositionCreateDevice(dxgi.Get(),IID_PPV_ARGS(&composition_)),"Create desktop composition device");
        Check(composition_->CreateTargetForHwnd(window,TRUE,&compositionTarget_),"Attach desktop composition target");
        Check(composition_->CreateVisual(&compositionVisual_),"Create desktop composition visual");
        Check(compositionVisual_->SetContent(swap_.Get()),"Bind wallpaper swap chain");
        Check(compositionTarget_->SetRoot(compositionVisual_.Get()),"Set wallpaper visual root");
        Check(composition_->Commit(),"Commit desktop composition");
    } else {
        Check(dxgiFactory->CreateSwapChainForHwnd(device_.Get(),window,&desc,nullptr,nullptr,&swap_),"Create flip swap chain");
        dxgiFactory->MakeWindowAssociation(window,DXGI_MWA_NO_ALT_ENTER);
    }
    D2D1_FACTORY_OPTIONS options{};
    Check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,__uuidof(ID2D1Factory1),&options,
        reinterpret_cast<void**>(factory_.GetAddressOf())),"Create D2D factory");
    Check(factory_->CreateDevice(dxgi.Get(),&d2device_),"Create D2D device");
    Check(d2device_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&d2_),"Create D2D context");
    ComPtr<IDXGISurface> surface; Check(swap_->GetBuffer(0,IID_PPV_ARGS(&surface)),"Get swap buffer");
    auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),dpi_,dpi_);
    Check(d2_->CreateBitmapFromDxgiSurface(surface.Get(),&props,&target_),"Create D2D target");
    d2_->SetTarget(target_.Get()); d2_->SetDpi(dpi_,dpi_);
    d2_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    Check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(write_.GetAddressOf())),"Create DirectWrite");
    Check(CoCreateInstance(CLSID_WICImagingFactory2,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic_)),"Create WIC");
}
void Renderer::SetConfig(const Config& c) {
    config_=c; timeFormat_.Reset(); dateFormat_.Reset(); foreground_.Reset(); shadow_.Reset();
    timeLayout_.Reset(); dateLayout_.Reset(); lastTime_.clear(); lastDate_.clear();
    Check(write_->CreateTextFormat(c.font.c_str(),nullptr,DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,c.fontSize,L"",&timeFormat_),"Create clock font");
    Check(write_->CreateTextFormat(c.font.c_str(),nullptr,DWRITE_FONT_WEIGHT_NORMAL,DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,c.dateSize,L"",&dateFormat_),"Create date font");
    Check(timeFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP),"Set clock wrapping");
    Check(dateFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP),"Set date wrapping");
    weekdayFormat_.Reset();
    weekdayLayout_.Reset();
    lastWeekday_.clear();
    if (c.centeredClock) {
        Check(write_->CreateTextFormat(c.weekdayFont.c_str(),nullptr,DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,c.weekdaySize,L"en-US",
            &weekdayFormat_),"Create weekday font");
        Check(weekdayFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP),"Set weekday wrapping");
        for (auto* format : {weekdayFormat_.Get(),dateFormat_.Get(),timeFormat_.Get()})
            Check(format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER),"Center clock text");
    }
    Check(d2_->CreateSolidColorBrush(c.color,&foreground_),"Create foreground brush");
    Check(d2_->CreateSolidColorBrush(c.shadowColor,&shadow_),"Create shadow brush");
}
void Renderer::LoadImage(const fs::path& file) {
    image_.Reset(); video_.Reset();
    if (file.empty()) return;
    ComPtr<IWICBitmapDecoder> decoder;
    Check(wic_->CreateDecoderFromFilename(file.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder),
        "Load image (WebP needs an installed WIC decoder)");
    ComPtr<IWICBitmapFrameDecode> frame; Check(decoder->GetFrame(0,&frame),"Get image frame");
    ComPtr<IWICFormatConverter> converter; Check(wic_->CreateFormatConverter(&converter),"Create image converter");
    Check(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,
        WICBitmapPaletteTypeCustom),"Convert static image");
    Check(d2_->CreateBitmapFromWicBitmap(converter.Get(),nullptr,&image_),"Upload static image");
}
void Renderer::AcceptVideo(IMFSample* sample) {
    ComPtr<IMFMediaBuffer> buffer; Check(sample->GetBufferByIndex(0,&buffer),"Get frame buffer");
    ComPtr<IMFDXGIBuffer> dxgi; Check(buffer.As(&dxgi),"Require DXGI video buffer");
    ComPtr<ID3D11Texture2D> source; Check(dxgi->GetResource(IID_PPV_ARGS(&source)),"Get decoded GPU texture");
    UINT subresource=0; Check(dxgi->GetSubresourceIndex(&subresource),"Get decoded array slice");
    D3D11_TEXTURE2D_DESC sd{}; source->GetDesc(&sd);
    if (sd.Format!=DXGI_FORMAT_NV12 || sd.MipLevels!=1) throw std::runtime_error("Only 8-bit NV12 GPU video is supported");
    UINT visibleWidth=0,visibleHeight=0;
    Check(MFGetAttributeSize(sample,MF_MT_FRAME_SIZE,&visibleWidth,&visibleHeight),"Read visible video size");
    if (visibleWidth>sd.Width || visibleHeight>sd.Height) throw std::runtime_error("Invalid decoder texture size");
    if (!processor_ || inputWidth_!=sd.Width || inputHeight_!=sd.Height) {
        inputWidth_=sd.Width; inputHeight_=sd.Height;
        videoOutput_.Reset(); video_.Reset(); videoTexture_.Reset(); processor_.Reset(); enumerator_.Reset();
        if (!videoDevice_) Check(device_.As(&videoDevice_),"Get D3D video device");
        if (!videoContext_) Check(context_.As(&videoContext_),"Get D3D video context");
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
        content.InputFrameFormat=D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        content.InputWidth=sd.Width; content.InputHeight=sd.Height;
        content.OutputWidth=width_; content.OutputHeight=height_;
        content.InputFrameRate={30,1}; content.OutputFrameRate={30,1};
        content.Usage=D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        Check(videoDevice_->CreateVideoProcessorEnumerator(&content,&enumerator_),"Create GPU video processor enumerator");
        Check(videoDevice_->CreateVideoProcessor(enumerator_.Get(),0,&processor_),"Create GPU video processor");
        D3D11_TEXTURE2D_DESC out{}; out.Width=width_; out.Height=height_; out.MipLevels=1; out.ArraySize=1;
        out.Format=DXGI_FORMAT_B8G8R8A8_UNORM; out.SampleDesc.Count=1;
        out.Usage=D3D11_USAGE_DEFAULT; out.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        Check(device_->CreateTexture2D(&out,nullptr,&videoTexture_),"Create retained video texture");
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ov{}; ov.ViewDimension=D3D11_VPOV_DIMENSION_TEXTURE2D;
        Check(videoDevice_->CreateVideoProcessorOutputView(videoTexture_.Get(),enumerator_.Get(),&ov,&videoOutput_),"Create video output view");
        ComPtr<IDXGISurface> surface; Check(videoTexture_.As(&surface),"Get video surface");
        auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);
        Check(d2_->CreateBitmapFromDxgiSurface(surface.Get(),&props,&video_),"Wrap retained video for D2D");
        videoContext_->VideoProcessorSetStreamFrameFormat(processor_.Get(),0,D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        videoContext_->VideoProcessorSetStreamAutoProcessingMode(processor_.Get(),0,FALSE);
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE inputColor{};
        inputColor.YCbCr_Matrix=MFGetAttributeUINT32(sample,MF_MT_YUV_MATRIX,MFVideoTransferMatrix_BT709)==MFVideoTransferMatrix_BT709;
        inputColor.Nominal_Range=MFGetAttributeUINT32(sample,MF_MT_VIDEO_NOMINAL_RANGE,MFNominalRange_16_235)==MFNominalRange_0_255?
            D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255:D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE outputColor{}; outputColor.RGB_Range=0;
        videoContext_->VideoProcessorSetStreamColorSpace(processor_.Get(),0,&inputColor);
        videoContext_->VideoProcessorSetOutputColorSpace(processor_.Get(),&outputColor);
        RECT dst{0,0,static_cast<LONG>(width_),static_cast<LONG>(height_)};
        // Center-crop to fill, using even source coordinates for NV12 chroma.
        float scale=std::max(float(width_)/visibleWidth,float(height_)/visibleHeight);
        LONG sw=static_cast<LONG>(width_/scale)&~1L, sh=static_cast<LONG>(height_/scale)&~1L;
        LONG x=((static_cast<LONG>(visibleWidth)-sw)/2)&~1L, y=((static_cast<LONG>(visibleHeight)-sh)/2)&~1L;
        RECT src{x,y,x+sw,y+sh};
        videoContext_->VideoProcessorSetStreamSourceRect(processor_.Get(),0,TRUE,&src);
        videoContext_->VideoProcessorSetStreamDestRect(processor_.Get(),0,TRUE,&dst);
        videoContext_->VideoProcessorSetOutputTargetRect(processor_.Get(),TRUE,&dst);
    }
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC iv{};
    iv.ViewDimension=D3D11_VPIV_DIMENSION_TEXTURE2D; iv.Texture2D.ArraySlice=subresource;
    ComPtr<ID3D11VideoProcessorInputView> view;
    Check(videoDevice_->CreateVideoProcessorInputView(source.Get(),enumerator_.Get(),&iv,&view),"Create decoded video input view");
    D3D11_VIDEO_PROCESSOR_STREAM stream{}; stream.Enable=TRUE; stream.pInputSurface=view.Get();
    Check(videoContext_->VideoProcessorBlt(processor_.Get(),videoOutput_.Get(),0,1,&stream),"GPU NV12 to BGRA conversion");
    // Submit use of the decoder's sample before it can return to the decoder pool.
    context_->Flush();
}
void Renderer::ClockLayouts() {
    SYSTEMTIME now{}; GetLocalTime(&now); wchar_t time[128]{},date[256]{};
    const auto& c=config_;
    const wchar_t* fmt=c.use24Hour?(c.showSeconds?L"HH':'mm':'ss":L"HH':'mm"):
        (c.showSeconds?L"h':'mm':'ss tt":L"h':'mm tt");
    if (!GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT,0,&now,fmt,time,128))
        throw std::runtime_error("Invalid clock format");
    if (!GetDateFormatEx(LOCALE_NAME_USER_DEFAULT,0,&now,c.dateFormat.c_str(),date,256,nullptr))
        throw std::runtime_error("Invalid date format");
    float width=std::max(1.0f,float(width_)*96/dpi_-c.x);
    if (c.centeredClock) {
        width=d2_->GetSize().width;
        wchar_t weekday[128]{};
        if (!GetDateFormatEx(L"en-US",0,&now,L"dddd",weekday,128,nullptr))
            throw std::runtime_error("Cannot format weekday");
        CharUpperBuffW(weekday,static_cast<DWORD>(wcslen(weekday)));
        CharUpperBuffW(date,static_cast<DWORD>(wcslen(date)));
        if (lastWeekday_!=weekday || !weekdayLayout_) {
            lastWeekday_=weekday;
            Check(write_->CreateTextLayout(weekday,static_cast<UINT32>(wcslen(weekday)),
                weekdayFormat_.Get(),width,c.weekdaySize*1.5f,
                weekdayLayout_.ReleaseAndGetAddressOf()),"Layout weekday");
        }
    }
    if (lastTime_!=time || !timeLayout_) {
        lastTime_=time; timeLayout_.Reset();
        Check(write_->CreateTextLayout(time,static_cast<UINT32>(wcslen(time)),timeFormat_.Get(),width,
            c.fontSize*1.5f,&timeLayout_),"Layout clock");
    }
    if (lastDate_!=date || !dateLayout_) {
        lastDate_=date; dateLayout_.Reset();
        Check(write_->CreateTextLayout(date,static_cast<UINT32>(wcslen(date)),dateFormat_.Get(),width,
            c.dateSize*1.5f,&dateLayout_),"Layout date");
    }
}
void Renderer::Render() {
    ClockLayouts();
    d2_->BeginDraw(); d2_->Clear(D2D1::ColorF(0x101820));
    auto size=d2_->GetSize(); ID2D1Bitmap1* background=video_?video_.Get():image_.Get();
    if (background) {
        auto s=background->GetSize(); float scale=std::max(size.width/s.width,size.height/s.height);
        float w=s.width*scale,h=s.height*scale;
        auto rect=D2D1::RectF((size.width-w)/2,(size.height-h)/2,(size.width+w)/2,(size.height+h)/2);
        d2_->DrawBitmap(background,rect,1,D2D1_INTERPOLATION_MODE_LINEAR);
    }
    auto draw=[&](IDWriteTextLayout* layout,float y) {
        const auto& c=config_;
        float x=c.centeredClock?size.width*(c.clockXPercent-50.0f)/100.0f:c.x;
        if (c.shadowColor.a>0) d2_->DrawTextLayout(D2D1::Point2F(x+c.shadowOffset,y+c.shadowOffset),layout,shadow_.Get());
        d2_->DrawTextLayout(D2D1::Point2F(x,y),layout,foreground_.Get());
    };
    if (config_.centeredClock) {
        DWRITE_TEXT_METRICS weekday{},date{},time{};
        weekdayLayout_->GetMetrics(&weekday);
        dateLayout_->GetMetrics(&date);
        timeLayout_->GetMetrics(&time);
        float top=size.height*config_.clockYPercent/100.0f-(weekday.height+date.height+time.height)*0.5f;
        draw(weekdayLayout_.Get(),top);
        draw(dateLayout_.Get(),top+weekday.height);
        draw(timeLayout_.Get(),top+weekday.height+date.height);
    } else {
        draw(timeLayout_.Get(),config_.y);
        draw(dateLayout_.Get(),config_.y+config_.fontSize*1.35f);
    }
    Check(d2_->EndDraw(),"Draw wallpaper and clock");
    Check(swap_->Present(1,0),"Present wallpaper");
}
