FidelityFX Super Resolution 1.0
===============================

`ffx_fsr1.hlsli`: the two passes of AMD's FidelityFX Super Resolution 1.0 (EASU, edge-adaptive spatial upsampling, and
RCAS, robust contrast-adaptive sharpening) written for this repository's host shaders in plain 32-bit HLSL: texel loads
instead of gathers, no half precision. The math, its constants and the approximate reciprocals follow AMD's `ffx_fsr1.h`
(github.com/GPUOpen-Effects/FidelityFX-FSR), MIT license (`LICENSE.txt`).
