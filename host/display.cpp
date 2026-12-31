// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "gfx/sdl_display.h"
#include "modern/present.h"

#include <algorithm>
#include <cstdio>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <cstring>
#ifdef __APPLE__
#include <ApplicationServices/ApplicationServices.h>
#include <CoreVideo/CoreVideo.h>
#include <chrono>
#include <condition_variable>
#include <mutex>
#elif defined(__linux__)
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace x2 {
namespace {
// The picture as large as it fits, centred.
SDL_FRect view_rect(int aw, int ah, int ow, int oh) {
    const float scale = std::min(float(ow) / aw, float(oh) / ah);
    const float dw = aw * scale, dh = ah * scale;
    return {(ow - dw) / 2, (oh - dh) / 2, dw, dh};
}
} // namespace

SdlDisplay::~SdlDisplay() {
#ifndef _WIN32
    vblank_release();
#endif
    busy_release();
    SDL_DestroyTexture(picture_);
    SDL_DestroyTexture(readable_tex_);
    shader_.release();
    if (renderer_)
        SDL_DestroyRenderer(renderer_);
    if (window_)
        SDL_DestroyWindow(window_);
}

bool SdlDisplay::open(const std::string& title, int width, int height, bool fullscreen, std::string& error,
                      const std::string& resolution) {
    w_ = width;
    h_ = height;
    int ww = width * 3, wh = height * 3;
    if (!SDL_HideCursor()) {
        error = SDL_GetError();
        return false;
    }
    window_ = SDL_CreateWindow(title.c_str(), ww, wh,
                               (SDL_getenv("X2_HIDDEN") ? SDL_WINDOW_HIDDEN : 0) | X2_GPU_WINDOW |
                                   SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window_) {
        error = SDL_GetError();
        return false;
    }
    renderer_ = vulkan_renderer(window_);
    if (!renderer_) {
        error = SDL_GetError();
        return false;
    }
    vsync_ = SDL_SetRenderVSync(renderer_, 1);
    if (!shader_.init(renderer_, error))
        return false;
    set_resolution(resolution);
    if (fullscreen)
        toggle_fullscreen();
    return true;
}

void SdlDisplay::toggle_fullscreen() {
    fullscreen_ = !fullscreen_;
    before_mode_change();
    SDL_SetWindowFullscreen(window_, fullscreen_);
    after_mode_change();
}

void SdlDisplay::before_mode_change() {
    if (auto* gpu = renderer_ ? SDL_GetGPURendererDevice(renderer_) : nullptr)
        SDL_WaitForGPUIdle(gpu);
}

void SdlDisplay::after_mode_change() {
    SDL_SyncWindow(window_);
    vblank_checked_ = 0;
    vblank_after_ = SDL_GetTicksNS() + 500'000'000;
}

std::vector<std::string> SdlDisplay::resolutions() const {
    std::vector<std::pair<int, int>> found;
    int count = 0;
    if (SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(window_), &count)) {
        for (int i = 0; i < count; ++i) {
            const SDL_DisplayMode& m = *modes[i];
            if (m.w * 9 != m.h * 16 || m.refresh_rate < 59.5f || m.refresh_rate > 60.5f)
                continue;
            if (std::find(found.begin(), found.end(), std::make_pair(m.w, m.h)) == found.end())
                found.emplace_back(m.w, m.h);
        }
        SDL_free(modes);
    }
    std::sort(found.begin(), found.end());
    std::vector<std::string> out;
    for (const auto& f : found)
        out.push_back(std::to_string(f.first) + "x" + std::to_string(f.second));
    return out;
}

void SdlDisplay::set_resolution(const std::string& resolution) {
    if (!window_ || resolution == resolution_)
        return;
    resolution_ = resolution;
    int w = 0, h = 0;
    SDL_DisplayMode best{};
    const bool chosen =
        std::sscanf(resolution.c_str(), "%dx%d", &w, &h) == 2 && w > 0 && h > 0 &&
        SDL_GetClosestFullscreenDisplayMode(SDL_GetDisplayForWindow(window_), w, h, 60.0f, false, &best);
    std::printf("display: full screen mode %s\n",
                chosen ? (std::to_string(best.w) + "x" + std::to_string(best.h)).c_str() : "of the desktop");
    // Straight from one full screen mode to a larger one hung on Windows: the window leaves full screen, the mode is
    // changed, and then it comes back, each step finished before the next.
    before_mode_change();
    if (fullscreen_) {
        SDL_SetWindowFullscreen(window_, false);
        SDL_SyncWindow(window_);
    }
    SDL_SetWindowFullscreenMode(window_, chosen ? &best : nullptr); // none: the desktop's own mode
    if (fullscreen_)
        SDL_SetWindowFullscreen(window_, true);
    after_mode_change();
}

void SdlDisplay::resize_for_picture() {
    if (fullscreen_)
        return;
    SDL_SetWindowSize(window_, w_ * 3, h_ * 3);
}

void SdlDisplay::set_title(const std::string& title) {
    SDL_SetWindowTitle(window_, title.c_str());
}

float SdlDisplay::refresh_hz() const {
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window_));
    return mode ? mode->refresh_rate : 0.0f;
}

#ifdef _WIN32
namespace {
// The kernel's wait for a display's vertical blank (d3dkmthk.h), loaded from gdi32.
struct KmtOpen {
    wchar_t device[32];
    unsigned adapter;
    LUID luid;
    unsigned source;
};
struct KmtWait {
    unsigned adapter, device, source;
};
struct KmtClose {
    unsigned adapter;
};
template <class T>
long kmt(const char* name, T* arg) {
    using Fn = long(APIENTRY*)(T*);
    static HMODULE gdi = LoadLibraryW(L"gdi32.dll");
    const auto fn = gdi ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(gdi, name))) : nullptr;
    return fn ? fn(arg) : -1;
}
} // namespace

bool SdlDisplay::wait_vblank() {
    const uint64_t now = SDL_GetTicksNS();
    if (now < vblank_after_)
        return false;
    if (!vblank_checked_ || now - vblank_checked_ > 1'000'000'000) { // the window can move to another display
        vblank_checked_ = now;
        if (vblank_adapter_) {
            KmtClose close{vblank_adapter_};
            kmt("D3DKMTCloseAdapter", &close);
            vblank_adapter_ = 0;
        }
        const auto hwnd = static_cast<HWND>(
            SDL_GetPointerProperty(SDL_GetWindowProperties(window_), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
        MONITORINFOEXW info{};
        info.cbSize = sizeof info;
        if (hwnd && GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info)) {
            KmtOpen open{};
            std::memcpy(open.device, info.szDevice, sizeof open.device);
            if (kmt("D3DKMTOpenAdapterFromGdiDisplayName", &open) == 0) {
                vblank_adapter_ = open.adapter;
                vblank_source_ = open.source;
            }
        }
    }
    if (!vblank_adapter_)
        return false;
    KmtWait wait{vblank_adapter_, 0, vblank_source_};
    return kmt("D3DKMTWaitForVerticalBlankEvent", &wait) == 0;
}
#elif defined(__APPLE__)
namespace {
// The system calls on_vblank at every refresh of the display it follows; wait_vblank waits for the next call.
struct MacVblank {
    CVDisplayLinkRef link{};
    CGDirectDisplayID display{};
    std::mutex m;
    std::condition_variable cv;
    uint64_t count = 0;
};
CVReturn on_vblank(CVDisplayLinkRef, const CVTimeStamp*, const CVTimeStamp*, CVOptionFlags, CVOptionFlags*, void* p) {
    auto* v = static_cast<MacVblank*>(p);
    {
        std::lock_guard<std::mutex> lock(v->m);
        ++v->count;
    }
    v->cv.notify_all();
    return kCVReturnSuccess;
}
} // namespace

bool SdlDisplay::wait_vblank() {
    if (!vblank_)
        vblank_ = new MacVblank;
    auto* v = static_cast<MacVblank*>(vblank_);
    const uint64_t now = SDL_GetTicksNS();
    if (now < vblank_after_)
        return false;
    if (!vblank_checked_ || now - vblank_checked_ > 1'000'000'000) { // the window can move to another display
        vblank_checked_ = now;
        int x = 0, y = 0, w = 0, h = 0;
        SDL_GetWindowPosition(window_, &x, &y);
        SDL_GetWindowSize(window_, &w, &h);
        CGDirectDisplayID id = 0;
        uint32_t found = 0;
        if (CGGetDisplaysWithPoint(CGPointMake(x + w / 2.0, y + h / 2.0), 1, &id, &found) != kCGErrorSuccess || !found)
            id = CGMainDisplayID();
        if (!v->link) {
            if (CVDisplayLinkCreateWithCGDisplay(id, &v->link) != kCVReturnSuccess) {
                v->link = nullptr;
                return false;
            }
            CVDisplayLinkSetOutputCallback(v->link, on_vblank, v);
            CVDisplayLinkStart(v->link);
            v->display = id;
        } else if (id != v->display && CVDisplayLinkSetCurrentCGDisplay(v->link, id) == kCVReturnSuccess) {
            v->display = id;
        }
    }
    if (!v->link)
        return false;
    std::unique_lock<std::mutex> lock(v->m);
    const uint64_t seen = v->count;
    return v->cv.wait_for(lock, std::chrono::milliseconds(100), [&] { return v->count != seen; });
}

void SdlDisplay::vblank_release() {
    auto* v = static_cast<MacVblank*>(vblank_);
    if (v && v->link) {
        CVDisplayLinkStop(v->link);
        CVDisplayLinkRelease(v->link);
    }
    delete v;
    vblank_ = nullptr;
}
#elif defined(__linux__)
namespace {
// The kernel's wait for a vertical blank (DRM_IOCTL_WAIT_VBLANK, drm.h), on a display controller (CRTC) of a card.
struct DrmVblank {
    uint32_t type, sequence;
    int64_t seconds, microseconds;
};
constexpr unsigned long kDrmWaitVblank = _IOWR('d', 0x3a, DrmVblank);
constexpr uint32_t kRelative = 0x1;
struct LinuxVblank {
    int fd = -1;
    uint32_t type = 0;
};
bool drm_wait(int fd, uint32_t type) {
    DrmVblank w{type, 1, 0, 0};
    int r;
    do
        r = ioctl(fd, kDrmWaitVblank, &w);
    while (r == -1 && (errno == EINTR || errno == EAGAIN));
    return r == 0;
}
} // namespace

bool SdlDisplay::wait_vblank() {
    if (!vblank_)
        vblank_ = new LinuxVblank;
    auto* v = static_cast<LinuxVblank*>(vblank_);
    if (SDL_GetTicksNS() < vblank_after_)
        return false;
    if (v->fd >= 0) {
        if (drm_wait(v->fd, v->type))
            return true;
        ::close(v->fd); // the display went away: look again a second from now
        v->fd = -1;
        vblank_checked_ = SDL_GetTicksNS();
        return false;
    }
    const uint64_t now = SDL_GetTicksNS();
    if (vblank_checked_ && now - vblank_checked_ < 1'000'000'000)
        return false;
    vblank_checked_ = now;
    // A controller whose blanks come at the window's refresh rate is taken: none on a system that forbids it (a
    // sandbox, a remote session), and the program's own clock goes on pacing the pictures.
    const float hz = refresh_hz();
    if (hz < 20.0f)
        return false;
    const double period = 1e9 / hz;
    for (int card = 0; card < 4 && v->fd < 0; ++card) {
        const int fd = ::open(("/dev/dri/card" + std::to_string(card)).c_str(), O_RDWR | O_CLOEXEC);
        if (fd < 0)
            continue;
        for (uint32_t crtc = 0; crtc < 8 && v->fd < 0; ++crtc) {
            const uint32_t type = kRelative | ((crtc << 1) & 0x3e);
            if (!drm_wait(fd, type))
                continue;
            const uint64_t start = SDL_GetTicksNS();
            bool ok = true;
            for (int i = 0; i < 4 && ok; ++i)
                ok = drm_wait(fd, type);
            const double measured = double(SDL_GetTicksNS() - start) / 4;
            if (ok && measured > period * 0.9 && measured < period * 1.1) {
                v->fd = fd;
                v->type = type;
            }
        }
        if (v->fd != fd)
            ::close(fd);
    }
    return v->fd >= 0 && drm_wait(v->fd, v->type);
}

void SdlDisplay::vblank_release() {
    auto* v = static_cast<LinuxVblank*>(vblank_);
    if (v && v->fd >= 0)
        ::close(v->fd);
    delete v;
    vblank_ = nullptr;
}
#else
bool SdlDisplay::wait_vblank() {
    return false;
}

void SdlDisplay::vblank_release() {}
#endif

void SdlDisplay::present(const uint8_t* rgba, int w, int h, int scale, const View& v, bool whole) {
    if (upload(rgba, w, h, scale, whole))
        redraw(v);
}

bool SdlDisplay::upload(const uint8_t* rgba, int w, int h, int scale, bool whole) {
    if (!whole && h == modern::kFrameHeight * scale) {
        rgba += size_t(modern::kFrameTop * scale) * w * 4;
        h = modern::kLines * scale;
    }
    if (!picture_ || w != picture_w_ || h != picture_h_) {
        SDL_DestroyTexture(picture_);
        picture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, w, h);
        if (!picture_)
            return false;
        SDL_SetTextureScaleMode(picture_, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(picture_, SDL_BLENDMODE_NONE);
        picture_w_ = w;
        picture_h_ = h;
    }
    if (!SDL_UpdateTexture(picture_, nullptr, rgba, w * 4))
        return false;
    pic_w_ = w / std::max(1, scale);
    pic_h_ = h / std::max(1, scale);
    return true;
}

void SdlDisplay::redraw(const View& v) {
    int ow = 0, oh = 0;
    SDL_GetRenderOutputSize(renderer_, &ow, &oh);
    if (ow <= 0 || oh <= 0)
        return;
    busy_check();
    const auto* shot = SDL_getenv("X2_SHOT");
    SDL_Texture* capture = nullptr;
    if (shot || readable_) {
        if (!readable_tex_ || readable_w_ != ow || readable_h_ != oh) {
            SDL_DestroyTexture(readable_tex_);
            readable_tex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, ow, oh);
            readable_w_ = ow, readable_h_ = oh;
            if (readable_tex_) {
                SDL_SetTextureBlendMode(readable_tex_, SDL_BLENDMODE_NONE);
                SDL_SetTextureScaleMode(readable_tex_, SDL_SCALEMODE_LINEAR);
            }
        }
        capture = readable_tex_;
        if (capture)
            SDL_SetRenderTarget(renderer_, capture);
    }
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    if (picture_ && pic_w_ > 0 && pic_h_ > 0) {
        const SDL_FRect dst = view_rect(pic_w_, pic_h_, ow, oh);
        if (v.shader == ShaderEffect::Off || !shader_.draw(v.shader, picture_, dst, pic_w_, pic_h_, v.shader_settings))
            SDL_RenderTexture(renderer_, picture_, nullptr, &dst);
    }
    if (overlay_)
        overlay_(renderer_, ow, oh);
    if (capture) {
        if (shot)
            if (auto* surface = SDL_RenderReadPixels(renderer_, nullptr)) {
                SDL_SaveBMP(surface, shot);
                SDL_DestroySurface(surface);
            }
        SDL_SetRenderTarget(renderer_, nullptr);
        SDL_RenderTexture(renderer_, capture, nullptr, nullptr);
    }
    SDL_RenderPresent(renderer_);
    busy_work();
}

namespace {
constexpr int kBusySide = 2048; // each copy moves 2 x 16 MB
constexpr int kBusyMost = 20;   // copies after a picture: enough to keep an NVIDIA GPU near 1 GHz instead of 250 MHz
} // namespace

void SdlDisplay::set_readable(bool on) {
    readable_ = on;
    if (!on) {
        SDL_DestroyTexture(readable_tex_);
        readable_tex_ = nullptr;
        readable_w_ = readable_h_ = 0;
    }
}

void SdlDisplay::set_gpu_busy(bool on) {
    busy_ = on;
    if (!on)
        busy_release();
}

// Before a picture: if the batch of two pictures ago has not finished, the GPU has more work than time and the next
// batch is half as long; otherwise one copy longer, up to the most. (The batch of the last picture can still be running
// at a low clock, which is what the batches are there to raise.)
void SdlDisplay::busy_check() {
    busy_late_ = false;
    if (busy_fence_[0]) {
        auto* gpu = SDL_GetGPURendererDevice(renderer_);
        if (!SDL_QueryGPUFence(gpu, busy_fence_[0])) {
            busy_late_ = true;
            busy_copies_ = std::max(1, busy_copies_ / 2);
        } else if (busy_copies_ < kBusyMost)
            ++busy_copies_;
        SDL_ReleaseGPUFence(gpu, busy_fence_[0]);
    }
    busy_fence_[0] = busy_fence_[1];
    busy_fence_[1] = nullptr;
}

void SdlDisplay::busy_work() {
    auto* gpu = busy_ ? SDL_GetGPURendererDevice(renderer_) : nullptr;
    if (!gpu)
        return;
    for (auto*& t : busy_tex_)
        if (!t) {
            SDL_GPUTextureCreateInfo ti{};
            ti.type = SDL_GPU_TEXTURETYPE_2D;
            ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            ti.width = ti.height = kBusySide;
            ti.layer_count_or_depth = ti.num_levels = 1;
            if (!(t = SDL_CreateGPUTexture(gpu, &ti))) {
                busy_ = false; // no memory for it: go without
                busy_release();
                return;
            }
        }
    SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBuffer(gpu);
    if (!cb)
        return;
    for (int i = 0; i < busy_copies_; ++i) {
        SDL_GPUBlitInfo b{};
        b.source.texture = busy_tex_[i & 1];
        b.destination.texture = busy_tex_[~i & 1];
        b.source.w = b.source.h = b.destination.w = b.destination.h = kBusySide;
        b.load_op = SDL_GPU_LOADOP_DONT_CARE;
        b.filter = SDL_GPU_FILTER_LINEAR;
        SDL_BlitGPUTexture(cb, &b);
    }
    busy_fence_[1] = SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
}

void SdlDisplay::busy_release() {
    auto* gpu = renderer_ ? SDL_GetGPURendererDevice(renderer_) : nullptr;
    if (!gpu)
        return;
    for (auto*& f : busy_fence_) {
        if (f) {
            SDL_WaitForGPUFences(gpu, true, &f, 1);
            SDL_ReleaseGPUFence(gpu, f);
        }
        f = nullptr;
    }
    for (auto*& t : busy_tex_) {
        if (t)
            SDL_ReleaseGPUTexture(gpu, t);
        t = nullptr;
    }
    busy_copies_ = 1;
    busy_late_ = false;
}

const char* SdlDisplay::renderer_name() const {
    return "Vulkan";
}

bool SdlDisplay::set_gpu_wait(bool on) {
    auto* gpu = static_cast<SDL_GPUDevice*>(
        SDL_GetPointerProperty(SDL_GetRendererProperties(renderer_), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, nullptr));
    return gpu && SDL_SetGPUAllowedFramesInFlight(gpu, on ? 1 : 2) && on;
}

void SdlDisplay::present_text(const std::vector<TextLine>& lines) {
    int ow = 0, oh = 0;
    SDL_GetRenderOutputSize(renderer_, &ow, &oh);
    const int ch = SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
    int s = std::max(1, ow / (ch * 80));
    size_t cols = size_t(std::max(20, ow / (ch * s) - 2));
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);
    SDL_SetRenderScale(renderer_, float(s), float(s));
    float y = float(ch);
    for (const TextLine& l : lines) {
        SDL_SetRenderDrawColor(renderer_, Uint8(l.rgb >> 16), Uint8(l.rgb >> 8), Uint8(l.rgb), 255);
        std::string rest = l.text;
        do { // wrap at the last space that fits, continuation lines indented
            size_t n = rest.size();
            if (n > cols) {
                size_t sp = rest.rfind(' ', cols);
                n = sp != std::string::npos && sp > cols / 3 ? sp : cols;
            }
            SDL_RenderDebugText(renderer_, float(ch), y, rest.substr(0, n).c_str());
            y += ch * 1.25f;
            rest = rest.size() > n ? "  " + rest.substr(rest[n] == ' ' ? n + 1 : n) : "";
        } while (!rest.empty());
    }
    SDL_SetRenderScale(renderer_, 1.0f, 1.0f);
    SDL_RenderPresent(renderer_);
}

} // namespace x2
