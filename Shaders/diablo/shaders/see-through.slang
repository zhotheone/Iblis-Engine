#version 450

/* Iblis Engine: the game's see-through walls, roofs and shadows, whole again.

   Diablo II draws a see-through wall as every other pixel, a checkerboard, which an upscaler takes for detail and
   sharpens into a mesh. Around each pixel this finds how much of the picture alternates with (x + y), and how much of
   all that changes there that is. Where it is a good part, that alternation alone is taken out: what is left is the two
   layers mixed, with their own detail. Elsewhere the pixel is as it was.

   Copyright (C) 2027 the Iblis Engine contributors. GPL-3.0, as the engine. */

layout(push_constant) uniform Push
{
   vec4 SourceSize;
   vec4 OriginalSize;
   vec4 OutputSize;
   uint FrameCount;
   float ST_STRENGTH;
} params;

#pragma parameter ST_STRENGTH "See-through smoothing" 1.0 0.0 1.0 0.05

layout(std140, set = 0, binding = 0) uniform UBO
{
   mat4 MVP;
} global;

#pragma stage vertex
layout(location = 0) in vec4 Position;
layout(location = 1) in vec2 TexCoord;
layout(location = 0) out vec2 vTexCoord;

void main()
{
   gl_Position = global.MVP * Position;
   vTexCoord = TexCoord;
}

#pragma stage fragment
layout(location = 0) in vec2 vTexCoord;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 2) uniform sampler2D Source;

const float kRow[5] = float[5](1.0, 4.0, 6.0, 4.0, 1.0);

void main()
{
   vec2 texel = params.SourceSize.zw;
   vec2 at = (floor(vTexCoord * params.SourceSize.xy) + 0.5) * texel;
   vec3 centre = textureLod(Source, at, 0.0).rgb;
   vec3 mean = vec3(0.0), flip = vec3(0.0), square = vec3(0.0);
   for (int y = -2; y <= 2; ++y)
      for (int x = -2; x <= 2; ++x)
      {
         vec3 c = textureLod(Source, at + vec2(float(x), float(y)) * texel, 0.0).rgb;
         float w = kRow[x + 2] * kRow[y + 2] / 256.0;
         mean += w * c;
         square += w * c * c;
         flip += ((x + y) & 1) == 0 ? w * c : -w * c;
      }
   vec3 spread = max(square - mean * mean, 0.0);
   float changes = dot(spread, vec3(1.0)) + 1e-5;
   float share = dot(flip, flip) / changes;   // 1: nothing but a checkerboard
   float k = smoothstep(0.08, 0.24, share) * params.ST_STRENGTH;
   FragColor = vec4(clamp(centre - k * flip, 0.0, 1.0), 1.0);
}
