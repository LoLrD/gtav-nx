# Switch Frame Tap: the game on a computer

[Switch Frame Tap](https://github.com/TomasUribe/switch-frame-tap) (TomasUribe) shows a Switch game on a computer, with its sound, over USB or the
network. A port of this base needs nothing of its own for it: ports 1248, 1249 and port 991 (faults handled with a debugger attached) do
what the tool needs. The work is from nfsmw-nx (StevensND); its
[guide](https://github.com/StevensND/nfsmw-nx/blob/main/docs/switch-frame-tap.md) explains each point for any homebrew program.

The tool attaches to the game as a debugger, looks in its memory map for one piece of GPU memory of exactly the display images' total size, and copies
the finished picture from there. Its own threads run on core 3.

| What went wrong without it | What the base does | Key (all on) |
|---|---|---|
| A black picture, or another image of the game | The display's images are in one memory block of exactly their size, with ordinary memory on both sides | `renut_deko3d_swapchain_one_block` |
| Garbled colours | The display's images are not compressed (since ssasr-nx's present work) | `ssasr_present_uncompressed` |
| The game closes when the stream starts | Handled memory faults go on being handled with a debugger attached | `switch_exceptions_with_debugger` |
| The game closes when it makes its swapchain again (docking) | The presenting thread finishes and gives its image back first (port 145), and the window forgets its old format (port 1110) | - |
| The game or the stream stutters | A heavy game thread on core 3 runs on the other three cores while a tool is attached | `switch_stream_free_core3` (1; 2 always, 0 never) |

## Check it in the log

`deko3d.log`, at each swapchain:

```
swapchain: 3 images of 1280x720 (format 117, not compressed), swap interval 1, in one block of their own
swapchain: block of 11520 KiB; the memory map's entry there: 11520 KiB, 1 device mappings
```

"NOT the block alone" on the second line: something beside the block is mapped for the GPU too, and the tool has to guess. "a block for each" on the
first: there was no room for the block of their own (or the key is off).

On the console the tool writes `sdmc:/config/switch-frame-tap/log.txt`: `swapchain (11796480 B) at ...` with no other `swapchain:` line before it is
the good case.

## Not tried here

The tool itself with this base. nfsmw-nx tried its form of the same work with Switch Frame Tap 0.7.26 over Wi-Fi in handheld mode: four starts out of
four, 6,689 frames and none lost, the same frame rate. It did not try 1080p on a TV or USB.
