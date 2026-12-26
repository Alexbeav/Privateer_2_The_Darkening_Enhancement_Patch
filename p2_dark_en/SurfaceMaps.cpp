#include "SurfaceMaps.h"

#include <wincodec.h>
#include <process.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

//____________________________________________________________________________________
static bool Read_Picture(IWICImagingFactory* factory, const std::wstring& path, SURFACE_PICTURE& picture) {

    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapSource> pixels;
    std::vector<BYTE> data;
    UINT width = 0, height = 0;
    bool ok = SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) &&
        SUCCEEDED(WICConvertBitmapSource(GUID_WICPixelFormat32bppRGBA, frame.Get(), &pixels)) &&
        SUCCEEDED(pixels->GetSize(&width, &height)) &&
        width && height && width <= SURFACE_MAX_SIZE && height <= SURFACE_MAX_SIZE;
    if (ok) {
        data.resize((size_t)width * height * 4);
        ok = SUCCEEDED(pixels->CopyPixels(nullptr, width * 4, (UINT)data.size(), data.data()));
    }
    if (!ok)
        return false;

    picture.width = width;
    picture.height = height;
    picture.sizes.push_back(std::move(data));
    while (width > 1 || height > 1) {
        const std::vector<BYTE>& from = picture.sizes.back();
        const UINT w = width > 1 ? width / 2 : 1, h = height > 1 ? height / 2 : 1;
        const UINT right = width > 1 ? 4 : 0, below = height > 1 ? width * 4 : 0;
        std::vector<BYTE> to((size_t)w * h * 4);
        for (UINT y = 0; y < h; y++)
            for (UINT x = 0; x < w; x++) {
                const BYTE* p = &from[((size_t)(below ? y * 2 : 0) * width + (right ? x * 2 : 0)) * 4];
                for (int k = 0; k < 4; k++)
                    to[((size_t)y * w + x) * 4 + k] = (BYTE)((p[k] + p[k + right] + p[k + below] + p[k + right + below] + 2) / 4);
            }
        width = w;
        height = h;
        picture.sizes.push_back(std::move(to));
    }
    return true;
}


//____________________________________________________________________________________
static unsigned __stdcall Read_All(void* data) {

    std::unique_ptr<std::vector<std::shared_ptr<SURFACE_FILES>>> all((std::vector<std::shared_ptr<SURFACE_FILES>>*)data);
    const bool has_com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        factory = nullptr;
    // Whatever happens, "is_read" is set. Without pictures the game's own texture stays.
    for (auto& files : *all) {
        try {
            for (int i = 0; factory && i < SURFACE_MAPS; i++)
                if (!files->path[i].empty())
                    Read_Picture(factory, files->path[i], files->picture[i]);
        }
        catch (const std::exception&) {
            for (SURFACE_PICTURE& picture : files->picture)
                picture = {};
        }
        files->is_read.store(true, std::memory_order_release);
    }
    if (factory)
        factory->Release();
    if (has_com)
        CoUninitialize();
    return 0;
}


//____________________________________________________________________________________
void SurfaceMaps_Read(std::vector<std::shared_ptr<SURFACE_FILES>> files) {

    auto all = std::make_unique<std::vector<std::shared_ptr<SURFACE_FILES>>>(std::move(files));
    const HANDLE thread = (HANDLE)_beginthreadex(nullptr, 0, Read_All, all.get(), 0, nullptr);
    if (thread) {
        all.release();      // the thread's now
        CloseHandle(thread);
        return;
    }
    for (auto& one : *all)
        one->is_read.store(true, std::memory_order_release);
}
