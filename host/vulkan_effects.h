// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "settings.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <string>
#include <vector>
#include <array>

namespace x2 {
// How the picture is drawn: through an output shader (host/video.cpp), or as it is.
struct View {
    ShaderEffect shader = ShaderEffect::Off;
    const std::string* shader_settings = nullptr;
};
struct ShaderParameter {
    std::string key, label;
    float initial, min, max, step;
    float get(const std::string& settings) const;
    void set(std::string& settings, float value) const;
};
const std::vector<ShaderParameter>& shader_parameters(ShaderEffect);

class VulkanEffects {
    struct Pass {
        SDL_GPUShader* fs{};
        SDL_GPURenderState* state{};
    };
    std::array<Pass, int(ShaderEffect::kCount)> passes_{};
    SDL_GPUDevice* gpu_{};
    SDL_Renderer* renderer_{};
    int frame_{};
    ShaderEffect last_effect_ = ShaderEffect::Off;
    std::string last_values_;
    std::array<float, 32> values_{};

public:
    bool init(SDL_Renderer*, std::string&);
    bool draw(ShaderEffect, SDL_Texture*, const SDL_FRect&, int w, int h, const std::string* settings);
    void release();
};
SDL_Renderer* vulkan_renderer(SDL_Window*);
// The window flag of the GPU the renderer draws with: Metal on a Mac, Vulkan everywhere else.
#ifdef __APPLE__
#define X2_GPU_WINDOW SDL_WINDOW_METAL
#else
#define X2_GPU_WINDOW SDL_WINDOW_VULKAN
#endif
} // namespace x2
