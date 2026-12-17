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
    busy_release();
    SDL_DestroyTexture(picture_);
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
                               (SDL_getenv("ASTRA_HIDDEN") ? SDL_WINDOW_HIDDEN : 0) | SDL_WINDOW_VULKAN |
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
    SDL_SetWindowFullscreen(window_, fullscreen_);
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
    SDL_SetWindowFullscreenMode(window_, chosen ? &best : nullptr); // none: the desktop's own mode
    if (fullscreen_)
        SDL_SetWindowFullscreen(window_, true);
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
#else
bool SdlDisplay::wait_vblank() {
    return false;
}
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
    const auto* shot = SDL_getenv("ASTRA_SHOT");
    SDL_Texture* capture = nullptr;
    if (shot) {
        capture = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, ow, oh);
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
        if (auto* surface = SDL_RenderReadPixels(renderer_, nullptr)) {
            SDL_SaveBMP(surface, shot);
            SDL_DestroySurface(surface);
        }
        SDL_SetRenderTarget(renderer_, nullptr);
        SDL_RenderTexture(renderer_, capture, nullptr, nullptr);
        SDL_DestroyTexture(capture);
    }
    SDL_RenderPresent(renderer_);
    busy_work();
}

namespace {
constexpr int kBusySide = 2048; // each copy moves 2 x 16 MB
constexpr int kBusyMost = 20;   // copies after a picture: enough to keep an NVIDIA GPU near 1 GHz instead of 250 MHz
} // namespace

void SdlDisplay::set_gpu_busy(bool on) {
    busy_ = on;
    if (!on)
        busy_release();
}

// Before a picture: if the batch of two pictures ago has not finished, the GPU has more work than time and the next
// batch is half as long; otherwise one copy longer, up to the most. (The batch of the last picture can still be running
// at a low clock, which is what the batches are there to raise.)
void SdlDisplay::busy_check() {
    if (busy_fence_[0]) {
        auto* gpu = SDL_GetGPURendererDevice(renderer_);
        if (!SDL_QueryGPUFence(gpu, busy_fence_[0])) {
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
