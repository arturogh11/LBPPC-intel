# GPU bugs (worker A, gpu/): running status

Worktree LBPPC-support, branch support-fixes. Measured on the RTX 4090 at 1920x1080 unless noted. Route: Pod, then
the Prologue map, then "The Gates of Stitchem Manor" movie (gas, camera motion) or the Manor level. The route save
is a copy of the main checkout's save (out/savedata-route-copy), swapped in for the runs and swapped back after.
Only numbers were used; the only pictures viewed were public Discord images.

Tools are in out/tools: drive2.py (sequential plans, `until <ref>` compares screens by number), plus my scratch
scripts fgcheck.py (generated frame against its neighbours) and uishare.py (share of pixels the UI step replaces).

| Item | Status | Cause / evidence | Commit | Testers check |
|---|---|---|---|---|
| (a) FSR 3.1 FG: in-between frames are the current frame (only the UI moves) | 4 causes fixed; 1 open | (1) The picture before the UI was taken before FinalComp's second, full-screen draw. 68-78% of pixels counted as UI, so the UI step pasted the whole current frame. Now 0.2-0.3%. (2) The FSR bridge recorded no barrier between compute passes. Scene-change detection read 0.40-0.74 on a still Pod (threshold 0.45), so FI showed the current frame. Now median 0.002. (3) FG depth was read after the game's HTILE clear (1.0 everywhere); it is now taken before the clear (median 0.958). (4) Fix for (3): draws in the frame's tail polluted the next frame's camera, so 151 of 151 frames were reset. Now 0 resets. (5) **Fixed (A3):** the picture before the UI (a byte copy of FinalComp's R8G8B8A8 target, which holds the display's B8G8R8A8 bytes) was viewed in its own channel order: red and blue swapped against the frame, so the UI step counted 44-59% of the pixels as UI and pasted the current frame over 96-99% of the generated one (A's uishare.py swapped the channels itself, so it showed 0.2%). Now 0.2-0.3% in the game too, and the generated frame lies between its neighbours: Manor movie, 8 pairs, gen-prev/gen-next 4.0/3.5 for a 7.5 step, gen-avg 0.9-1.1 (was 4.8). **Open:** with game motion off (default) FI cross-fades moving content (sharpness 0.80-0.83 of the real frames). Game motion (LBPPC_FSR3_GAME_MOTION=1) is still wrong: on the dumped frames the vectors explain the motion best at about 2x their length (residual 8.8 at 1x, 5.6 at 2x, 7.7 at 3x), and letterbox rows have depth 0 with 1500 px vectors; some frames go bad (gen-avg 19). Next: why LbpCamera's motion is half a frame step; treat depth 0 as no data. The inverted-depth context is not needed: LBP3 depth is standard (0 at near 20, far 100000) | 8bf46b7, 3d70573, f1217ef (+71b3d4f diagnostics), a3b8725 | Does FG still switch off at bubbles or speech bubbles? Recording at 0.25x will still show little in-between motion until the open part is fixed |
| (a) FSR 3.1 FG drops out on bubble pickup | not reproduced | Pod, movie and Manor: 150 of 150 frames generated and shown per 5 s; no pause line | - | As above, with the log (BB_FPS_LOG=1 prints why frames had no generated frame) |
| (b) DLSS FG blotchy | inputs fixed; not measurably better | DLSS got the same swapped picture before the UI (a3b8725) and pixel motion vectors with mvecScale 1, which NGX uses to normalize them (vectors 1920x too long); now screen fractions (13e110b, LBPPC_DLSS_FG_MVEC=pixels for the old). Measured on the movie, old inputs vs new: gen-avg 2.37/2.40, sharpness 0.874/0.861, 8x8 blocks off from prev, next and their average 3.7%/3.4% (FSR 3.1: 0.7%). Numbers cannot tell blotches from correct motion; testers must say | a3b8725, 13e110b | Is DLSS FG still blotchy (beta with these)? |
| (c) gas in front of Sackboy | open | Gas front and back passes test depth (LEQUAL, no writes, no stencil, no depth bounds) against the scene's prepass depth 0x1078938000: attached, not cleared, sizes match at 1080p and 4K; all prepass draws recorded. A3: frame order (LBPPC_MARKER_ORDER) is ClearStuffWhileWaitingForMLAA (clearHtileSurface, clearStencilTarget), EarlyClears, WaitGasClouds, DrawGasClouds, clearDepthTarget, CompGasClouds, ... FinalComp. The 960x540 gas pass (ps f790c0f92f865e6d) has no depth target but samples 0x1078938000 as a texture (binding 4) with a 1024x1024 RGBA16F target and three 3D volumes. That depth has no HTILE address and is cleared only by ps 9f99bb04 (clear draw, LBPPC_DEPTH_LOG) after the gas, so the gas reads intact scene depth; an HTILE-keep experiment changed nothing for it and was dropped. Next: read that depth and the gas target by number at f790's draw (texture dump inside DrawGasClouds), and check how f790 turns depth into distance (near/far constants) | 942aee0 (diagnostics) | - |
| (d) #43 wind | open; lead corrected | Wind volume 64x32x16 RGBA8: 16 slice draws write into the 3D image (`1 + attr`, alpha = attr.w), then compute 7ad93aea copies it to a linear volume, downloaded each frame: all zero (the first download was 255/255/255/0). The old "CPU reads it at eboot 0x3d2889" was wrong: that is an interpreter's instruction fetch. LBPPC_WIND_TEST changed only that download, so it was dead | 265e9bf (beta.env) | - |
| (e) GPU tickets | not started | | | |

Switches for the fixes: LBPPC_FG_HUDLESS_AT=draw (old hudless point), LBPPC_FG_DEPTH_AT=display (old depth point),
LBPPC_FSR3_BRIDGE_BARRIERS=0 (no barrier), LBPPC_FG_HUDLESS_ORDER=copy (old channel order), LBPPC_DLSS_FG_MVEC=pixels (old DLSS vectors).

Diagnostics, off by default:
- LBPPC_PASS_LOG=<marker text> with BB_DRAW_PIPE=0: render state of draws in those passes.
- LBPPC_IMAGE_LOG=<program hash>: images that program binds.
- BB_FRAME_DUMP_COUNT=<n>: dumps n frames in a row, including the picture before the UI.
- BB_FPS_LOG=1: FG reasons, resets, camera.
- LBPPC_FSR3_SCD_LOG=1: scene change and optical flow.
- LBPPC_FSR3_FI_DISPATCH_FLAGS=2: FI's reset and scene-change bars.
- LBPPC_FSR3_FI_FLAGS: FI context flags.
