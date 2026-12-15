// SPDX-License-Identifier: GPL-3.0-or-later
#pragma parameter p_scan "Scanline intensity" 0.35 0 1 0.05
#pragma parameter p_mask "Mask intensity" 0.25 0 1 0.05
#pragma parameter p_curv "Curvature" 0.10 0 0.5 0.01
#pragma parameter p_bright "Brightness" 1.10 0.5 2 0.05
#pragma parameter p_vig "Vignette" 0.35 0 1 0.05
#pragma parameter p_bloom "Bloom" 0.15 0 1 0.05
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
    vec2 q = curve(uv, p_curv * 2.0);
    if (q.x < 0.0 || q.x > 1.0 || q.y < 0.0 || q.y > 1.0) { gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0); return; }
    vec3 c = fetch(q);
    if (p_bloom > 0.0) {
        vec2 o = 1.5 / srcSize;
        vec3 b = (fetch(q + vec2(o.x, 0.0)) + fetch(q - vec2(o.x, 0.0)) + fetch(q + vec2(0.0, o.y)) + fetch(q - vec2(0.0, o.y))) * 0.25;
        c = mix(c, max(c, b), p_bloom * 0.6) + b * p_bloom * 0.15;
    }
    float y = q.y * srcSize.y; float d = fract(y) - 0.5;
    float lum = dot(c, vec3(0.299, 0.587, 0.114));
    float beam = mix(0.55, 1.0, lum);
    float sl = 1.0 - p_scan * pow(clamp(abs(d) * 2.0, 0.0, 1.0), 2.0) * (1.6 - beam);
    float mkz = max(1.0, outSize.y / 1080.0);
    float a0 = (gl_FragCoord.x - 0.5) / mkz, b0 = (gl_FragCoord.x + 0.5) / mkz;
    vec3 ch = vec3(0.0, 1.0, 2.0);
    vec3 ia = floor(vec3(a0 / 3.0)) + clamp(vec3(a0 - 3.0 * floor(a0 / 3.0)) - ch, 0.0, 1.0);
    vec3 ib = floor(vec3(b0 / 3.0)) + clamp(vec3(b0 - 3.0 * floor(b0 / 3.0)) - ch, 0.0, 1.0);
    vec3 mk = mix(vec3(0.35), vec3(1.0), (ib - ia) * mkz);
    vec3 m = mix(vec3(1.0), mk * 1.35, p_mask);
    c = c * sl * m * p_bright;
    vec2 v = q * 2.0 - 1.0; c *= 1.0 - p_vig * dot(v, v) * 0.35;
    gl_FragColor = vec4(c, 1.0);
}
