// SPDX-License-Identifier: GPL-3.0-or-later
#include "vulkan_effects.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>

namespace x2 {
namespace {
constexpr const char* names[] = {
    "", "scanlines", "soft", "full", "crt-pi", "crt-nes-mini", "fake-CRT-Geom", "fakelottes", "fakelottes-geom"};
static_assert(std::size(names) == int(ShaderEffect::kCount));
} // namespace

float ShaderParameter::get(const std::string& settings) const {
    const auto at = settings.find(";" + key + "=");
    if (at == settings.npos)
        return initial;
    std::istringstream input(settings.substr(at + key.size() + 2));
    input.imbue(std::locale::classic());
    float value;
    if (!(input >> value) || !std::isfinite(value))
        return initial;
    return std::clamp(value, min, max);
}

void ShaderParameter::set(std::string& settings, float value) const {
    const auto at = settings.find(";" + key + "=");
    if (at != settings.npos) {
        const auto end = settings.find(';', at + 1);
        settings.erase(at, end == settings.npos ? settings.npos : end - at);
    }
    if (std::abs(value - initial) < step / 20)
        return;
    std::ostringstream number;
    number.imbue(std::locale::classic());
    number << std::setprecision(7) << std::clamp(value, min, max);
    settings += ";" + key + "=" + number.str();
}

const std::vector<ShaderParameter>& shader_parameters(ShaderEffect effect) {
    static const auto parameters = [] {
        std::array<std::vector<ShaderParameter>, int(ShaderEffect::kCount)> all;
        const std::string base = std::string(SDL_GetBasePath()) + "shaders/";
        for (size_t i = 1; i < all.size(); ++i) {
            std::ifstream file(base + names[i] + ".glsl");
            for (std::string line; std::getline(file, line) && all[i].size() < 32;) {
                constexpr std::string_view prefix = "#pragma parameter ";
                if (!line.starts_with(prefix))
                    continue;
                std::istringstream row(line.substr(prefix.size()));
                row.imbue(std::locale::classic());
                ShaderParameter p{};
                if (row >> p.key >> std::quoted(p.label) >> p.initial >> p.min >> p.max >> p.step) {
                    p.min = std::min(p.min, p.initial);
                    p.max = std::max(p.max, p.initial);
                    p.step = std::max(p.step, 0.001f);
                    p.key = std::string(names[i]) + "." + p.key;
                    all[i].push_back(std::move(p));
                }
            }
        }
        return all;
    }();
    return parameters[size_t(effect)];
}

SDL_Renderer* vulkan_renderer(SDL_Window* window) {
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, "gpu");
#ifdef __APPLE__
    // A Mac has no Vulkan: the same renderer draws with Metal, and the shaders are their Metal translation.
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "metal");
    SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_MSL_BOOLEAN, true);
#else
    SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
    SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_SPIRV_BOOLEAN, true);
#endif
    SDL_SetNumberProperty(props, SDL_PROP_RENDERER_CREATE_PRESENT_VSYNC_NUMBER, 1);
    auto* r = SDL_CreateRendererWithProperties(props);
    SDL_DestroyProperties(props);
    return r;
}

bool VulkanEffects::init(SDL_Renderer* r, std::string& err) {
    renderer_ = r;
    gpu_ = static_cast<SDL_GPUDevice*>(
        SDL_GetPointerProperty(SDL_GetRendererProperties(r), SDL_PROP_RENDERER_GPU_DEVICE_POINTER, nullptr));
#ifdef __APPLE__
    if (!gpu_ || strcmp(SDL_GetGPUDeviceDriver(gpu_), "metal")) {
        err = "A Metal GPU is required.";
        return false;
    }
#else
    if (!gpu_ || strcmp(SDL_GetGPUDeviceDriver(gpu_), "vulkan")) {
        err = "A Vulkan GPU and compatible drivers are required.";
        return false;
    }
#endif
    for (size_t i = 1; i < passes_.size(); ++i) {
#ifdef __APPLE__
        const auto path = std::string(SDL_GetBasePath()) + "shaders/" + names[i] + ".msl";
#else
        const auto path = std::string(SDL_GetBasePath()) + "shaders/" + names[i] + ".spv";
#endif
        SDL_GPUShaderCreateInfo info{};
        void* data = SDL_LoadFile(path.c_str(), &info.code_size);
        if (!data) {
            err = path + " - " + SDL_GetError();
            return false;
        }
        info.code = static_cast<Uint8*>(data);
#ifdef __APPLE__
        info.format = SDL_GPU_SHADERFORMAT_MSL; // translated by SPIRV-Cross, which names the entry point main0
        info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        info.entrypoint = "main0";
#else
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        info.entrypoint = "main";
#endif
        info.num_samplers = 1;
        info.num_uniform_buffers = 1;
        auto& p = passes_[i];
        p.fs = SDL_CreateGPUShader(gpu_, &info);
        SDL_free(data);
        SDL_GPURenderStateCreateInfo state{};
        state.fragment_shader = p.fs;
        if (!p.fs || !(p.state = SDL_CreateGPURenderState(r, &state))) {
            err = path + " - " + SDL_GetError();
            return false;
        }
    }
#ifdef __APPLE__
    SDL_Log("Metal / %s / 8 MSL shaders", SDL_GetGPUDeviceDriver(gpu_));
#else
    SDL_Log("Vulkan / %s / 8 SPIR-V shaders", SDL_GetGPUDeviceDriver(gpu_));
#endif
    // The GPU and its driver, for the logs (an old driver is a usual cause of trouble).
    const SDL_PropertiesID gp = SDL_GetGPUDeviceProperties(gpu_);
    auto prop = [gp](const char* name) { return SDL_GetStringProperty(gp, name, "?"); };
    SDL_Log("GPU: %s; driver %s %s (%s)", prop(SDL_PROP_GPU_DEVICE_NAME_STRING),
            prop(SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING), prop(SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING),
            prop(SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING));
    return true;
}

bool VulkanEffects::draw(ShaderEffect effect, SDL_Texture* t, const SDL_FRect& dst, int w, int h,
                         const std::string* settings) {
    if (!t || effect == ShaderEffect::Off)
        return false;
    // Keep the high-resolution canvas as the sampler input. The external
    // CRT shaders still use Amiga pixel spacing for their masks and kernels.
    const bool native_grid = effect >= ShaderEffect::CrtPi;
    auto* state = passes_[size_t(effect)].state;
    static const std::string defaults;
    const auto& custom = settings ? *settings : defaults;
    if (effect != last_effect_ || custom != last_values_) {
        last_effect_ = effect;
        last_values_ = custom;
        const auto& parameters = shader_parameters(effect);
        for (size_t i = 0; i < parameters.size(); ++i)
            values_[i] = parameters[i].get(custom);
    }
    struct Sizes {
        float tw, th, dw, dh, aw, ah;
        int frame, direction;
        std::array<float, 32> parameters;
    };
    const Sizes sizes{float(native_grid ? w : t->w),
                      float(native_grid ? h : t->h),
                      dst.w,
                      dst.h,
                      float(w),
                      float(h),
                      frame_++,
                      1,
                      values_};
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
    if (!SDL_SetGPURenderStateFragmentUniforms(state, 0, &sizes, sizeof sizes) ||
        !SDL_SetGPURenderState(renderer_, state))
        return false;
    const bool ok = SDL_RenderTexture(renderer_, t, nullptr, &dst);
    SDL_SetGPURenderState(renderer_, nullptr);
    return ok;
}
void VulkanEffects::release() {
    for (auto& p : passes_) {
        if (p.state)
            SDL_DestroyGPURenderState(p.state);
        if (p.fs)
            SDL_ReleaseGPUShader(gpu_, p.fs);
    }
}
} // namespace x2
