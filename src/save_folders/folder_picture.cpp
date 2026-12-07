#include "folder_picture.h"
#include "tint.h"

#include "log.h"

#include <windows.h>
#include <shlobj.h>
#include <wincodec.h>
#include <filesystem>
#include <system_error>
#include <vector>

namespace save_folders {
namespace {
namespace fs = std::filesystem;

template <class T> struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** put() { return &p; }
    void reset() {
        if (p) p->Release();
        p = nullptr;
    }
    T* operator->() const { return p; }
};

std::wstring widen(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring out(size_t(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
    return out;
}
std::string narrow(const std::wstring& s) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

fs::path data_root() {
    PWSTR roaming = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) out = fs::path(roaming) / L"Stormworks";
    if (roaming) CoTaskMemFree(roaming);
    return out;
}

// Decode a PNG to 32-bit BGRA, recolour its chevrons, encode it again. The size stays (the menus load 512 x 512).
bool write_tinted(const fs::path& src, const fs::path& dst) {
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool own = SUCCEEDED(init); // RPC_E_CHANGED_MODE: COM is already up on this thread, in another mode
    bool ok = false;
    {
        Com<IWICImagingFactory> factory;
        Com<IWICBitmapDecoder> decoder;
        Com<IWICBitmapFrameDecode> frame;
        Com<IWICFormatConverter> converter;
        UINT w = 0, h = 0;
        std::vector<BYTE> pixels;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(factory.put()))) &&
            SUCCEEDED(factory->CreateDecoderFromFilename(src.c_str(), nullptr, GENERIC_READ,
                                                         WICDecodeMetadataCacheOnDemand, decoder.put())) &&
            SUCCEEDED(decoder->GetFrame(0, frame.put())) && SUCCEEDED(factory->CreateFormatConverter(converter.put())) &&
            SUCCEEDED(converter->Initialize(frame.p, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                            WICBitmapPaletteTypeCustom)) &&
            SUCCEEDED(converter->GetSize(&w, &h)) && w > 0 && h > 0 && w <= 4096 && h <= 4096) {
            pixels.resize(size_t(w) * h * 4);
            if (SUCCEEDED(converter->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data()))) {
                tint_chevrons(pixels.data(), size_t(w) * h);
                const fs::path temp = dst.wstring() + L".tmp";
                Com<IWICStream> stream;
                Com<IWICBitmapEncoder> encoder;
                Com<IWICBitmapFrameEncode> out;
                WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
                if (SUCCEEDED(factory->CreateStream(stream.put())) &&
                    SUCCEEDED(stream->InitializeFromFilename(temp.c_str(), GENERIC_WRITE)) &&
                    SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) &&
                    SUCCEEDED(encoder->Initialize(stream.p, WICBitmapEncoderNoCache)) &&
                    SUCCEEDED(encoder->CreateNewFrame(out.put(), nullptr)) && SUCCEEDED(out->Initialize(nullptr)) &&
                    SUCCEEDED(out->SetSize(w, h)) && SUCCEEDED(out->SetPixelFormat(&format)) &&
                    format == GUID_WICPixelFormat32bppBGRA &&
                    SUCCEEDED(out->WritePixels(h, w * 4, UINT(pixels.size()), pixels.data())) &&
                    SUCCEEDED(out->Commit()) && SUCCEEDED(encoder->Commit())) {
                    // Close the file before it's moved into place: the frame and encoder hold the stream too.
                    out.reset();
                    encoder.reset();
                    stream.reset();
                    ok = MoveFileExW(temp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
                }
                if (!ok) DeleteFileW(temp.c_str());
            }
        }
    }
    if (own) CoUninitialize();
    return ok;
}
} // namespace

std::string folder_picture(const std::string& png) {
    static int reports = 0;
    if (png.rfind("data/", 0) != 0 || png.find("..") != std::string::npos) return png;
    const fs::path root = data_root();
    if (root.empty()) return png;
    const fs::path src = root / fs::path(widen(png));
    const std::string name = narrow(fs::path(widen(png)).filename().wstring());
    const std::string rel = "data/editor_qol/folder_thumbs/" + name;
    const fs::path dst = root / fs::path(widen(rel));
    std::error_code ec;
    const auto src_time = fs::last_write_time(src, ec);
    if (ec) return png;
    const auto dst_time = fs::last_write_time(dst, ec);
    if (!ec && dst_time >= src_time) return rel; // up to date
    fs::create_directories(dst.parent_path(), ec);
    if (!write_tinted(src, dst)) {
        if (reports++ < 3) swlog("save folders: couldn't make the folder picture for %s", png.c_str());
        return png;
    }
    return rel;
}
} // namespace save_folders
