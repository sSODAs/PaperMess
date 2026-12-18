
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <Windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>
#include <cstdint>
#include <cstring>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace PaperImage
{
    namespace fs = std::filesystem;
    using Microsoft::WRL::ComPtr;

    inline void Check(HRESULT hr)
    {
        if (FAILED(hr))
            throw std::runtime_error("Image operation failed");
    }

    struct ComScope
    {
        HRESULT result = CoInitializeEx(
            nullptr, COINIT_APARTMENTTHREADED);

        ComScope()
        {
            if (FAILED(result) &&
                result != RPC_E_CHANGED_MODE)
                Check(result);
        }

        ~ComScope()
        {
            if (SUCCEEDED(result))
                CoUninitialize();
        }
    };

    struct ImageData
    {
        UINT width = 0;
        UINT height = 0;

        std::vector<unsigned char> pixels;
    };

    inline ComPtr<IWICImagingFactory> CreateFactory()
    {
        ComPtr<IWICImagingFactory> factory;

        Check(CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(factory.GetAddressOf())));

        return factory;
    }

    inline ImageData Load(
        const fs::path &path,
        UINT maxSize = 512)
    {
        ComScope com;
        auto factory = CreateFactory();

        maxSize = std::clamp(maxSize, 1u, 1024u);

        ComPtr<IWICBitmapDecoder> decoder;

        Check(factory->CreateDecoderFromFilename(
            path.c_str(),
            nullptr,
            GENERIC_READ,
            WICDecodeMetadataCacheOnDemand,
            decoder.GetAddressOf()));

        ComPtr<IWICBitmapFrameDecode> frame;

        Check(decoder->GetFrame(
            0, frame.GetAddressOf()));

        UINT width = 0;
        UINT height = 0;

        Check(frame->GetSize(&width, &height));

        if (!width || !height ||
            uint64_t(width) * height > 64000000ULL)
        {
            throw std::runtime_error(
                "Unsupported image dimensions");
        }

        const float scale = std::min(
            1.0f,
            float(maxSize) /
                float(std::max(width, height)));

        UINT newWidth = std::max(
            1u, UINT(std::round(width * scale)));

        UINT newHeight = std::max(
            1u, UINT(std::round(height * scale)));

        ComPtr<IWICBitmapScaler> scaler;
        IWICBitmapSource *source = frame.Get();

        if (newWidth != width ||
            newHeight != height)
        {
            Check(factory->CreateBitmapScaler(
                scaler.GetAddressOf()));

            Check(scaler->Initialize(
                frame.Get(),
                newWidth,
                newHeight,
                WICBitmapInterpolationModeFant));

            source = scaler.Get();
        }

        ComPtr<IWICFormatConverter> converter;

        Check(factory->CreateFormatConverter(
            converter.GetAddressOf()));

        Check(converter->Initialize(
            source,
            GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom));

        ImageData result;

        result.width = newWidth;
        result.height = newHeight;

        const UINT stride = newWidth * 4;
        const UINT bytes = stride * newHeight;

        result.pixels.resize(bytes);

        Check(converter->CopyPixels(
            nullptr,
            stride,
            bytes,
            result.pixels.data()));

        return result;
    }

    inline fs::path NewImagePath(
        const fs::path &directory,
        const std::wstring &extension)
    {
        fs::create_directories(directory);

        GUID id{};
        Check(CoCreateGuid(&id));

        wchar_t name[40]{};
        StringFromGUID2(id, name, 40);

        return directory /
               (std::wstring(name) + extension);
    }

    inline fs::path ImportFile(
        const fs::path &source,
        const fs::path &directory)
    {
        // The caller validates the copied asset before committing NoteData.
        if (fs::file_size(source) > 128ULL * 1024 * 1024)
            throw std::runtime_error("Image file too large");
        auto ext = source.extension().wstring();
        if (ext.empty() || ext.size() > 10 ||
            std::any_of(ext.begin()+1, ext.end(), [](wchar_t c) {
                return !(c >= L'0' && c <= L'9') &&
                       !(c >= L'a' && c <= L'z') &&
                       !(c >= L'A' && c <= L'Z');
            }))
            ext = L".img";
        auto destination = NewImagePath(directory, ext);

        fs::copy_file(source, destination);

        return destination;
    }

    inline fs::path ImportClipboard(
        HWND owner,
        const fs::path &directory)
    {
        ComScope com;
        auto factory = CreateFactory();

        if (!OpenClipboard(owner))
            return {};

        struct ClipboardGuard
        {
            ~ClipboardGuard()
            {
                CloseClipboard();
            }
        } guard;

        // Prefer native PNG to preserve transparency.
        UINT pngFormat =
            RegisterClipboardFormatW(L"PNG");

        if (pngFormat &&
            IsClipboardFormatAvailable(pngFormat))
        {
            HGLOBAL handle = static_cast<HGLOBAL>(
                GetClipboardData(pngFormat));

            if (handle)
            {
                const SIZE_T size = GlobalSize(handle);

                if (size > 0 &&
                    size <= 64 * 1024 * 1024)
                {
                    std::vector<char> bytes(size);

                    if (void *data = GlobalLock(handle))
                    {
                        memcpy(bytes.data(), data, size);
                        GlobalUnlock(handle);

                        auto path = NewImagePath(
                            directory, L".png");

                        std::ofstream file(
                            path, std::ios::binary);

                        file.write(
                            bytes.data(), bytes.size());

                        file.close();

                        if (file)
                            return path;

                        fs::remove(path);
                    }
                }
            }
        }

        // Fallback for bitmap screenshots.
        HBITMAP bitmap = static_cast<HBITMAP>(
            GetClipboardData(CF_BITMAP));

        if (!bitmap)
            return {};

        BITMAP info{};

        if (!GetObjectW(bitmap, sizeof(info), &info) ||
            info.bmWidth <= 0 ||
            info.bmHeight <= 0 ||
            uint64_t(info.bmWidth) * info.bmHeight > 64000000ULL)
        {
            return {};
        }

        ComPtr<IWICBitmap> wicBitmap;

        Check(factory->CreateBitmapFromHBITMAP(
            bitmap,
            nullptr,
            WICBitmapIgnoreAlpha,
            wicBitmap.GetAddressOf()));

        auto path = NewImagePath(
            directory, L".png");

        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> encoder;
        ComPtr<IWICBitmapFrameEncode> frame;

        Check(factory->CreateStream(
            stream.GetAddressOf()));

        Check(stream->InitializeFromFilename(
            path.c_str(), GENERIC_WRITE));

        Check(factory->CreateEncoder(
            GUID_ContainerFormatPng,
            nullptr,
            encoder.GetAddressOf()));

        Check(encoder->Initialize(
            stream.Get(),
            WICBitmapEncoderNoCache));

        Check(encoder->CreateNewFrame(
            frame.GetAddressOf(), nullptr));

        Check(frame->Initialize(nullptr));

        Check(frame->SetSize(
            info.bmWidth, info.bmHeight));

        WICPixelFormatGUID format =
            GUID_WICPixelFormat32bppBGRA;

        Check(frame->SetPixelFormat(&format));

        Check(frame->WriteSource(
            wicBitmap.Get(), nullptr));

        Check(frame->Commit());
        Check(encoder->Commit());

        return path;
    }
}
