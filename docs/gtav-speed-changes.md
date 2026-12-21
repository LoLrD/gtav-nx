# The speed changes on the `claude/adaptive-quality` branch

What this branch changes in the port to hold the frame rate at stock clocks, and what is known about each change.
None of it has been built for the Switch or measured on a console yet: no change here has a frame rate of its own.

## The same result with less work

These change no picture, no sound and no setting. The counts come from the call counts in the profile the repository
ships (`pgo-inplace/`, about 11,600 frames by its draw count).

| Change | Where | Before | Now |
| --- | --- | --- | --- |
| Shader constants stored only when they change | `app/src/gtav/gtav_changed_vectors.h`, used by `gtav_native_rewrites.cpp` | Each block was loaded into vector registers, written to the stack and read back into sixteen general registers to be compared. 89 million 64-byte blocks and 46 million single vectors in the profile. | Compared and stored in vector registers; nothing goes through the stack. |
| Packed vertices (8_8_8_8, 2_10_10_10, 10_11_11, 11_11_10) to floats | `app/src/renut_engine/gpu/render/packed_vertex.h`, used by `vertex_format.cpp` | The four floats went to the stack and were copied out from there, and another component order picked each float by index. Two of these loops alone ran over 1.3 billion vertices in the profile. | Each float is stored in the vertex at once; the component order is worked out once per draw element, not per vertex. |
| Byte swap of a vertex word | `vertex_format.cpp` (`SwapDword`, `LoadGuestWord`) | A function call per word in some loops. | Always inline. |
| The audio mixer's plan | `gtav_native_rewrites.cpp` (`PlanMix`) | Every voice built a list of memory regions on the heap, about 360 times a frame, for a check that rarely runs. | The list is built only when the check runs. |

An estimate of the packed vertex loops for the Cortex-A57 (`llvm-mca`, GCC 13; a model, not a measurement):

| Loop | Before | Now |
| --- | --- | --- |
| Components in order | 7-8 cycles a vertex | 6-7 |
| Any other order | 12-21 | 8 |

## Less optional work while the game is too slow

| Change | Default | What it does |
| --- | --- | --- |
| `gtav_adaptive` | 3 (0 = off) | While the game misses 30 fps, up to three steps: the far shadows and the reflections update less often, fewer distant people and cars get full updates, then the draw distance and the density go down. All of it comes back once the game holds 30. A setting at the Xbox 360's own value is not touched. |
| `gtav_adaptive_fps` | 30 | The frame rate `gtav_adaptive` holds. |
| `gtav_dynamic_resolution` | false | Handheld: the 3D picture goes down while the GPU is too slow, and back up. Needs a restart. |
| `gtav_dynamic_resolution_low` | 432 | The lowest height it goes to. |

## What was checked

- `tools/tests/packed_vertex_test.cpp`: all 4,096 component orders of the four layouts against a component by component
  decode, 633,062 vertices, no difference, on x86 and AArch64 (qemu), also with the address and undefined behaviour
  sanitizers.
- The whole of `ConvertVertices` before and after, AArch64 (qemu), 13 formats and every endian mode: 1,793,450 vertices,
  no difference.
- `tools/tests/gtav_changed_vectors_test.cpp`: every single changed bit is seen and stored, nothing outside is written;
  x86 and AArch64 (qemu).
- `tools/tests/gtav_adaptive_rule_test.cpp`: when the steps go up and down (simulated frame times).
- The changed files compile for AArch64 with GCC 13. The Switch toolchain was not available.

## Still to do

- A full Switch build. The functions changed here lose their entries in the shipped profile until it is recorded again.
- A console run against the build before: `tools/mac/console/adaptive_pairs.txt` compares `gtav_adaptive` on and off;
  the changes of the first table need two builds.
