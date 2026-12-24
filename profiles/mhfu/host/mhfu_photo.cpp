// The photo key; see mhfu_photo.hpp.
#include "mhfu_photo.hpp"

#include "display_window.hpp"
#include "ge_gpu_backend.hpp"
#include "mhfu_letters.hpp"
#include "mhfu_mods.hpp"
#include "mhfu_overlays.hpp"
#include "mhfu_stage_edit.hpp"
#include "mhfu_village.hpp"
#include "mod_render.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace mhfu {

int photo_number(const std::string &name) {
    int n = 0, used = 0;
    return std::sscanf(name.c_str(), "photo_%d_%n", &n, &used) == 1 && used > 0 && n > 0 ? n : 0;
}

namespace {
constexpr int kTries = 4, kWait = 8;   // vblanks per try; another reader of snapshots may take one
constexpr int kNoticeTime = 150;       // vblanks

const std::filesystem::path &folder() {
    static const std::filesystem::path dir = [] {
        const wchar_t *v = _wgetenv(L"PSPRECOMP_MHFU_PHOTOS_DIR");
        if (v != nullptr && std::wstring(v) == L"0") return std::filesystem::path{};
        return v != nullptr && *v != L'\0' ? std::filesystem::path(v) : executable_folder() / "photos";
    }();
    return dir;
}

bool write_png(const std::filesystem::path &to, const std::vector<std::byte> &rgba, std::uint32_t w, std::uint32_t h) {
    using Microsoft::WRL::ComPtr;
    if (w == 0u || h == 0u || rgba.size() < static_cast<std::size_t>(w) * h * 4u) return false;
    std::vector<BYTE> bgr(static_cast<std::size_t>(w) * h * 3u);
    for (std::size_t i = 0; i < static_cast<std::size_t>(w) * h; ++i)
        for (std::size_t c = 0; c < 3u; ++c) bgr[i * 3u + c] = std::to_integer<BYTE>(rgba[i * 4u + 2u - c]);
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
           SUCCEEDED(factory->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(to.c_str(), GENERIC_WRITE)) &&
           SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
           SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) && SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) &&
           SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(w, h)) && SUCCEEDED(frame->SetPixelFormat(&format)) &&
           IsEqualGUID(format, GUID_WICPixelFormat24bppBGR) && SUCCEEDED(frame->WritePixels(h, w * 3u, static_cast<UINT>(bgr.size()), bgr.data())) &&
           SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

std::string clock_text(const char *format, std::time_t t) {
    std::tm tm{};
    localtime_s(&tm, &t);
    char out[64];
    return std::string(out, std::strftime(out, sizeof out, format, &tm));
}

// What the picture does not say.
std::string about(const psprecomp::GuestMemory &memory, const StageEditView &v, std::uint64_t vblank) {
    char line[256];
    std::string out;
    const auto add = [&](auto... args) { std::snprintf(line, sizeof line, args...); out += line; };
    out += "taken " + clock_text("%Y-%m-%d %H:%M:%S", std::time(nullptr)) + ", vblank " + std::to_string(vblank) + "\n";
    std::error_code ec;
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (WIN32_FILE_ATTRIBUTE_DATA f{}; GetFileAttributesExW(exe, GetFileExInfoStandard, &f)) {
        const std::uint64_t t = static_cast<std::uint64_t>(f.ftLastWriteTime.dwHighDateTime) << 32u | f.ftLastWriteTime.dwLowDateTime;
        out += "game built " + clock_text("%Y-%m-%d %H:%M", static_cast<std::time_t>(t / 10000000ull - 11644473600ull)) + "\n";
    }
    if (v.hunter) add("hunter: area %d at %.0f, %.0f, %.0f\n", v.area, v.hunter_pos[0], v.hunter_pos[1], v.hunter_pos[2]);
    else out += "hunter: none\n";
    if (v.camera)
        add("camera: eye %.0f, %.0f, %.0f looking at %.0f, %.0f, %.0f, turned %.2f from the game's view\n", v.eye[0], v.eye[1], v.eye[2], v.target[0],
            v.target[1], v.target[2], v.view_turn);
    add("loaded: %s, %s, %s, %s; lower lane %s\n", resident_overlay(0), resident_overlay(1), resident_overlay(2), resident_overlay(3), stage_edit_lane_up() ? "up" : "not up");
    out += mods_have_folder() ? "mods:" : "mods (switches set by hand, may differ):";
    const auto list = mod_list();
    for (std::size_t i = 0; i < list.size(); ++i) out += std::string(i == 0 ? " " : ", ") + list[i].name + (mod_works(mods_now(), static_cast<int>(i)) ? " active" : " inactive");
    out += "\n" + (v.hunter ? village_people_note(memory, v.hunter_pos) : std::string{});
    return out;
}

struct Shot {
    bool wanted = false;
    int wait = 0, tries = 0;
    std::string text;
};
// The thread that writes. Waited for at the end of the game: the last photo is
// whole then, and a std::thread still joinable ends the program with an error.
struct Writer {
    std::thread thread;
    void wait() { if (thread.joinable()) thread.join(); }
    ~Writer() { wait(); }
};
// 0 nothing, 1 being written, 2 saved, 3 not saved.
std::atomic<int> g_written{0};
}  // namespace

void photo_vblank(const psprecomp::GuestMemory &memory, const StageEditView &view) {
    if (folder().empty()) return;
    static std::uint64_t vblank = 0u;
    static bool was_down = false;
    static Shot shot;
    static std::string notice;
    static int notice_left = 0, number = 0;
    static Writer writer;
    ++vblank;
    if (vblank == 1u) vcs::display_window_reserve_key('P');
    const bool down = vcs::display_window_reserved_key_down(), pressed = down && !was_down;
    was_down = down;
    if (pressed && !shot.wanted && g_written.load() != 1) {
        shot = {true, 0, 1, about(memory, view, vblank)};
        notice_left = 0;   // the last one's words are not in this picture
        vcs::ge_gpu_backend_request_snapshot();
    }
    if (shot.wanted) {
        std::vector<std::byte> rgba;
        std::uint32_t w = 0u, h = 0u;
        if (vcs::ge_gpu_backend_take_snapshot(rgba, w, h)) {
            shot.wanted = false;
            std::error_code ec;
            std::filesystem::create_directories(folder(), ec);
            number = 0;
            for (const auto &e : std::filesystem::directory_iterator(folder(), ec)) number = std::max(number, photo_number(e.path().filename().string()));
            ++number;
            char head[32];
            std::snprintf(head, sizeof head, "photo_%03d_", number);
            const std::string name = head + clock_text("%Y-%m-%d_%H%M%S", std::time(nullptr));
            std::fprintf(stderr, "[photo] %s, %ux%u\n%s", name.c_str(), w, h, shot.text.c_str());
            writer.wait();
            g_written = 1;
            writer.thread = std::thread([name, w, h, rgba = std::move(rgba), text = std::move(shot.text)] {
                const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                // Under another name until it is whole.
                const std::filesystem::path png = folder() / (name + ".png"), part = folder() / (name + ".part");
                bool ok = write_png(part, rgba, w, h);
                std::error_code e;
                if (ok) std::filesystem::rename(part, png, e);
                else std::filesystem::remove(part, e);
                ok = ok && !e;
                if (ok) std::ofstream(folder() / (name + ".txt")) << text;
                if (SUCCEEDED(com)) CoUninitialize();
                g_written = ok ? 2 : 3;
            });
        } else if (++shot.wait >= kWait) {
            shot.wait = 0;
            if (++shot.tries > kTries) {
                shot.wanted = false;
                g_written = 3;
            } else vcs::ge_gpu_backend_request_snapshot();
        }
    }
    if (const int done = g_written.load(); done >= 2) {
        g_written = 0;
        notice = done == 2 ? "Photo " + std::to_string(number) + " saved" : "No photo: the picture could not be saved";
        std::fprintf(stderr, "[photo] %s\n", done == 2 ? "written" : "NOT written");
        notice_left = kNoticeTime;
    }
    if (notice_left > 0) {
        --notice_left;
        letters_ready();
        letters(240.0f, 250.0f, notice, vcs::mod::pack_rgba(1.0f, 1.0f, 1.0f, 1.0f), 1, kLetters, std::min(1.0f, static_cast<float>(notice_left) / 30.0f));
    }
}

}  // namespace mhfu
