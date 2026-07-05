// Image decoding via Windows Imaging Component (WIC): PNG, JPEG, GIF, BMP,
// TIFF, WebP (with the OS extension) — no bundled codec libraries.

#include "win32_util.hpp"

#include "yopp/platform/platform.hpp"

#include <objbase.h>
#include <wincodec.h>

namespace yopp::platform {

namespace {

template <typename T>
struct ComPtr {
    T* p = nullptr;
    ~ComPtr() {
        if (p) p->Release();
    }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

IWICImagingFactory* factory() {
    static IWICImagingFactory* instance = [] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // ok if already initialized
        IWICImagingFactory* f = nullptr;
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                         IID_PPV_ARGS(&f));
        return f;
    }();
    return instance;
}

std::optional<Bitmap> fromFrame(IWICBitmapSource* source) {
    ComPtr<IWICBitmapSource> converted;
    if (FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA, source, &converted))) {
        return std::nullopt;
    }
    UINT w = 0, h = 0;
    if (FAILED(converted->GetSize(&w, &h)) || w == 0 || h == 0) return std::nullopt;
    Bitmap bmp{int(w), int(h)};
    // 32bppBGRA bytes (B,G,R,A) read as little-endian uint32 = 0xAARRGGBB.
    if (FAILED(converted->CopyPixels(nullptr, w * 4, w * h * 4,
                                     reinterpret_cast<BYTE*>(bmp.data())))) {
        return std::nullopt;
    }
    return bmp;
}

} // namespace

std::optional<Bitmap> loadImage(const std::string& utf8Path) {
    if (!factory()) return std::nullopt;
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory()->CreateDecoderFromFilename(win32::widen(utf8Path).c_str(), nullptr,
                                                    GENERIC_READ,
                                                    WICDecodeMetadataCacheOnDemand,
                                                    &decoder))) {
        return std::nullopt;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return std::nullopt;
    return fromFrame(frame.p);
}

std::optional<Bitmap> decodeImage(const void* data, std::size_t size) {
    if (!factory() || !data || size == 0) return std::nullopt;
    ComPtr<IWICStream> stream;
    if (FAILED(factory()->CreateStream(&stream))) return std::nullopt;
    if (FAILED(stream->InitializeFromMemory(
            const_cast<BYTE*>(static_cast<const BYTE*>(data)), DWORD(size)))) {
        return std::nullopt;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory()->CreateDecoderFromStream(stream.p, nullptr,
                                                  WICDecodeMetadataCacheOnDemand, &decoder))) {
        return std::nullopt;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return std::nullopt;
    return fromFrame(frame.p);
}

} // namespace yopp::platform
