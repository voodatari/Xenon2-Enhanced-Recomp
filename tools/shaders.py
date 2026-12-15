"""Build the SDL_GPU Vulkan fragment stages. Run when changing a shader."""
import os, re, subprocess, sys
from pathlib import Path
root = Path(__file__).resolve().parents[1]
src = root/'shaders'
base = '''#version 450
layout(location=0) in vec4 tint;
layout(location=1) in vec2 uv;
layout(location=0) out vec4 FragColor;
layout(set=2,binding=0) uniform sampler2D Texture;
layout(set=3,binding=0,std140) uniform Sizes {
    vec2 TextureSize;
    vec2 OutputSize;
    vec2 srcSize;
    int FrameCount;
    int FrameDirection;
    vec4 Parameters[8];
};
#define InputSize TextureSize
#define tex Texture
#define texSize TextureSize
#define outSize OutputSize
#define FRAGMENT
#define PARAMETER_UNIFORM
'''
for path in sorted(src.glob('*.glsl')):
    text = path.read_text(encoding='utf-8-sig')
    params = re.findall(r'#pragma parameter (\w+) "[^"]*"',text)
    if len(params) > 32:
        raise ValueError(f"{path}: up to 32 parameters per shader")
    code = base + ''.join(f'#define {name} (Parameters[{i // 4}][{i % 4}])\n' for i,name in enumerate(params))
    code += '#define TEX0 (uv*1.0001)\n' if path.stem in ('crt-pi','fake-CRT-Geom') else '#define TEX0 uv\n'
    code += '''#define ps (1.0/TextureSize)
#define maskpos (TEX0.x*OutputSize.x/(a_MSIZE*max(1.0,OutputSize.y/1080.0))*scale.x*pi)
#define filterWidth ((TextureSize.y/OutputSize.y)/3.0)
'''
    text = re.sub(r'(?m)^[ \t]*(?:#version|#pragma parameter|uniform |varying |COMPAT_VARYING |out (?:COMPAT_PRECISION )?vec4 FragColor).*$', '', text)
    code += text.replace('FragColor.rgb = res;', 'FragColor = vec4(res, 1.0);').replace('gl_FragColor','FragColor').replace('texture2D(', 'texture(')
    subprocess.run([sys.argv[1] if len(sys.argv)>1 else os.getenv('GLSLANG','glslangValidator'),
                    '--stdin','-S','frag','-V','--target-env','vulkan1.1','-o',str(path.with_suffix('.spv'))],
                   text=True,input=code,check=True)
