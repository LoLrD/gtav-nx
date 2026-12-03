# Third-party notices

| Project | Used for | License |
|---|---|---|
| [gtav-recomp](https://github.com/andrewnakas/gtav-recomp) by Andrew Nakas | `gtav/` (game hooks, manifest, the native renderer in `gtav/src/native/`), `tools/release/`, `tools/game_dll/`, `tools/scripttools/` | GPL-3.0 |
| [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) v0.10.0 by Tom Clay, with portions from [Xenia](https://xenia.jp) | `sdk/` | BSD-3-Clause (`sdk/LICENSE`) |
| [masseffect-nx](https://github.com/nebadasSwifty/masseffect-nx) by NebadasSwifty | the Switch fork of the SDK in `sdk/` (see `sdk/UPSTREAM.md`), `tools/console-test/` | GPL-3.0; SDK changes under the SDK's BSD-3-Clause |
| [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) by ChanseyIsTheBest | the decoded XMA frame cache in `sdk/src/audio/xma_context.cpp`, from its `sdk/` | BSD-3-Clause |
| plume's deko3d back end from [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) (banjo-nx) by ChanseyIsTheBest | `thirdparty/plume/plume_deko3d*`, `thirdparty/plume/uam_api.h` | MIT, as plume |
| The deko3d GLSL converter from [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) by ChanseyIsTheBest | `tools/switch/deko3d_glsl.py` | GPL-3.0 |
| The control flow structurizer of the XenosRecomp in [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) by ChanseyIsTheBest | if/else and do-while emission in `thirdparty/XenosRecomp/XenosRecomp/shader_recompiler.cpp` | GPL-3.0 |
| The atomic update of an XMA context's loop fields from Ridge Racer 6 Recomp (`src/xma_loop_fix.cpp`) by Sirhalo23, through [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) (port 463) | `SetContextLoopFields` in `sdk/include/rex/audio/xma/context.h` | BSD-3-Clause |
| [deko3d](https://github.com/devkitPro/deko3d) by fincs (devkitPro) | linked into the NRO | zlib |
| [nx-hbloader](https://github.com/switchbrew/nx-hbloader) v2.4.5 by the nx-hbloader authors | fetched and built by `tools/switch/build_forwarder.sh` as the loader of the HOME menu forwarder (the path of the NRO and the exit after it are edited) | ISC |
| [nier-nx](https://github.com/LoLrD/nier-nx) | the NSP packer of `tools/switch/build_forwarder.py`, from its `tools/build_nsp.py` | GPL-3.0 |
| Horizon (Switch) layer of the SDK by [StevensND](https://github.com/StevensND) | `sdk/src/**/*_switch.*`, `sdk/src/ui/switch_*.cpp`, `sdk/cmake/rexglue_switch.cmake` | BSD-3-Clause |
| Scripts by [StevensND](https://github.com/StevensND) | `tools/fetch_thirdparty.py` | GPL-3.0 |
| [plume](https://github.com/renderbag/plume) | `thirdparty/plume/` | MIT |
| [XenosRecomp](https://github.com/hedge-dev/XenosRecomp) by hedge-dev | `thirdparty/XenosRecomp/` | MIT |
| [UnleashedRecomp-NX](https://github.com/ChanseyIsTheBest/UnleashedRecomp-NX) | shader translator optimizations in `thirdparty/XenosRecomp/` (constants from uniform buffers, plain moves, texture sizes from constants, colour channel masks, blend skip) | GPL-3.0 |

Everything outside `sdk/` and `thirdparty/` is GPL-3.0 (`LICENSE`).
