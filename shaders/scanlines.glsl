// SPDX-License-Identifier: GPL-3.0-or-later
#pragma parameter p_scan "Scanline intensity" 0.45 0 1 0.05
#pragma parameter p_bright "Brightness" 1.08 0.5 2 0.05
uniform sampler2D tex;
uniform vec2 srcSize;
uniform vec2 texSize;
uniform vec2 outSize;
uniform float p_scan, p_mask, p_curv, p_bright, p_vig, p_bloom;
varying vec2 uv;
vec3 fetch(vec2 c) {
    vec2 t = c * texSize - 0.5, f = fract(t);
    float k = max(1.0, 3.0 * srcSize.x / texSize.x);
    f = clamp((f - 0.5) * k + 0.5, 0.0, 1.0);
    return texture2D(tex, (floor(t) + f + 0.5) / texSize).rgb;
}
vec2 curve(vec2 c, float k) {
    c = c * 2.0 - 1.0; vec2 o = abs(c.yx) * k * 0.25; c = c + c * o * o * 2.0; return c * 0.5 + 0.5;
}
void main() {
    vec3 c = fetch(uv);
    float y = uv.y * srcSize.y; float d = fract(y) - 0.5;
    float w = 1.0 - p_scan * smoothstep(0.0, 0.5, abs(d)) * (0.35 + 0.65 * (1.0 - dot(c, vec3(0.299, 0.587, 0.114))));
    gl_FragColor = vec4(c * w * p_bright, 1.0);
}
