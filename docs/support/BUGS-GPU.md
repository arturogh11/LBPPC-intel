# GPU bugs (worker A, gpu/) - running status

Worktree LBPPC-support, branch support-fixes. Measured on the RTX 4090 (1920x1080 unless noted), route: Pod ->
Prologue map -> "The Gates of Stitchem Manor" movie (gas, camera motion) or the Manor level. Numbers only; no
pictures were looked at except public Discord images.

| Item | Status | Cause | Commit | Testers check |
|---|---|---|---|---|
| (a) FSR 3.1 FG: in-between frames show the current frame (only UI moves) | in progress: 3 causes fixed, 1 open | 1. picture before the UI taken one draw too early (before FinalComp's 2nd, full-screen draw): 68-78% of pixels counted as UI, so the UI step pasted the whole current frame over the generated one (now 0.2-0.3%). 2. FSR bridge recorded no barrier between compute passes: scene-change test read half-written histograms, value 0.40-0.74 on a still Pod (threshold 0.45) -> "new scene" nearly every frame -> current frame shown (now median 0.002). 3. FG depth read after the game's HTILE clear: all 1.0 (now real depth, median 0.958). Open: generated frame still about equal to the current one (mean abs diff 0.01-0.3 vs 7-11 to the previous); optical flow does see motion (mean 2-15 px, 28-57% of blocks) -> next suspect: disocclusion mask (depth convention / camera planes) | - | - |
| (a) FSR 3.1 FG drops out on bubble pickup | not reproduced yet | Pod, movie, Manor: 150/150 generated and shown per 5 s, no pause line | - | - |
| (b) DLSS FG blotchy | not started | | | |
| (c) gas in front of Sackboy | measuring | gas draws: depth test LEQUAL against scene depth 0x1078938000, attached, not cleared, sizes match at 1080p and 4K (LBPPC_RENDER_RES=3840x2160). Composite draws no depth (same as PS4 census) | | |
| (d) #43 wind | lead re-checked | wind volume 64x32x16 RGBA8: 16 slice draws into the 3D image, compute 7ad93aea copies it to a linear volume that is downloaded; all zero. The old "CPU read at eboot 0x3d2889" is an interpreter's instruction fetch, not a wind read. LBPPC_WIND_TEST affects only that download, so it is dead | - | - |

Switches added (diagnostics, off by default): LBPPC_PASS_LOG=<marker text> (render state of draws in that pass,
BB_DRAW_PIPE=0), LBPPC_IMAGE_LOG=<program hash>, BB_FRAME_DUMP_COUNT=<n>, LBPPC_FSR3_SCD_LOG=1, LBPPC_FSR3_FI_FLAGS.
Switches for the fixes: LBPPC_FG_HUDLESS_AT=draw (old hudless point), LBPPC_FG_DEPTH_AT=display (old depth point),
LBPPC_FSR3_BRIDGE_BARRIERS=0 (no barrier).
