# GPU bugs (worker A, gpu/): running status

Worktree LBPPC-support, branch support-fixes. Measured on the RTX 4090 at 1920x1080 unless noted. Route: Pod, then
the Prologue map, then "The Gates of Stitchem Manor" movie (gas, camera motion) or the Manor level. The route save
is a copy of the main checkout's save (out/savedata-route-copy), swapped in for the runs and swapped back after.
Only numbers were used; the only pictures viewed were public Discord images.

Tools are in out/tools: drive2.py (sequential plans, `until <ref>` compares screens by number), plus my scratch
scripts fgcheck.py (generated frame against its neighbours) and uishare.py (share of pixels the UI step replaces).

| Item | Status | Cause / evidence | Commit | Testers check |
|---|---|---|---|---|
| (a) FSR 3.1 FG: in-between frames are the current frame (only the UI moves) | 4 causes fixed; 1 open | (1) The picture before the UI was taken before FinalComp's second, full-screen draw. 68-78% of pixels counted as UI, so the UI step pasted the whole current frame. Now 0.2-0.3%. (2) The FSR bridge recorded no barrier between compute passes. Scene-change detection read 0.40-0.74 on a still Pod (threshold 0.45), so FI showed the current frame. Now median 0.002. (3) FG depth was read after the game's HTILE clear (1.0 everywhere); it is now taken before the clear (median 0.958). (4) Fix for (3): draws in the frame's tail polluted the next frame's camera, so 151 of 151 frames were reset. Now 0 resets. **Open:** FI now runs every frame without a reset (debug bars confirm), and the optical flow sees motion (mean 2-15 px, 28-57% of blocks), but the generated frame is still about the current frame (mean abs diff 0.1-0.5 to it, 2-8 to the previous). Turning on game motion (LBPPC_FSR3_GAME_MOTION=1) changes nothing. Next suspect: FI's disocclusion mask (depth to view-space conversion; the inverted-depth context fails to create in the bridge) | 8bf46b7, 3d70573, f1217ef (+71b3d4f diagnostics) | Does FG still switch off at bubbles or speech bubbles? Recording at 0.25x will still show little in-between motion until the open part is fixed |
| (a) FSR 3.1 FG drops out on bubble pickup | not reproduced | Pod, movie and Manor: 150 of 150 frames generated and shown per 5 s; no pause line | - | As above, with the log (BB_FPS_LOG=1 prints why frames had no generated frame) |
| (b) DLSS FG blotchy | not started | | | |
| (c) gas in front of Sackboy | open | Gas front and back passes test depth (LEQUAL, no writes, no stencil, no depth bounds) against the scene's prepass depth 0x1078938000: attached, not cleared, sizes match at 1080p and 4K. All 10-12k draws a second of that prepass are recorded, none skipped. The final gas draw (960x540) and the composite draw have no depth target, as in the PS4 stream census. Next step: compare the gas thickness targets with that depth by number | - | - |
| (d) #43 wind | open; lead corrected | Wind volume 64x32x16 RGBA8: 16 slice draws write into the 3D image (`1 + attr`, alpha = attr.w), then compute 7ad93aea copies it to a linear volume, downloaded each frame: all zero (the first download was 255/255/255/0). The old "CPU reads it at eboot 0x3d2889" was wrong: that is an interpreter's instruction fetch. LBPPC_WIND_TEST changed only that download, so it was dead | 265e9bf (beta.env) | - |
| (e) GPU tickets | not started | | | |

Switches for the fixes: LBPPC_FG_HUDLESS_AT=draw (old hudless point), LBPPC_FG_DEPTH_AT=display (old depth point),
LBPPC_FSR3_BRIDGE_BARRIERS=0 (no barrier).

Diagnostics, off by default:
- LBPPC_PASS_LOG=<marker text> with BB_DRAW_PIPE=0: render state of draws in those passes.
- LBPPC_IMAGE_LOG=<program hash>: images that program binds.
- BB_FRAME_DUMP_COUNT=<n>: dumps n frames in a row, including the picture before the UI.
- BB_FPS_LOG=1: FG reasons, resets, camera.
- LBPPC_FSR3_SCD_LOG=1: scene change and optical flow.
- LBPPC_FSR3_FI_DISPATCH_FLAGS=2: FI's reset and scene-change bars.
- LBPPC_FSR3_FI_FLAGS: FI context flags.
