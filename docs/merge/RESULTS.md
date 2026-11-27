# Merge A/B results (their default vs ours)

PLAN section 5 stop rule: a their-vs-ours default never changes without its A/B result written here. Numbers come from
log lines and frame-difference scores taken by tools (no picture is looked at by a tool's user); "eyes" items wait for
Ethan. Route = scripted podmovie (pod 40 s, map, the movie) on the RTX 4090 at 1080p unless said; logs in out/runs.

| # | Question | Arms | Result | Default now | Who decided |
|---|---|---|---|---|---|
| A2 / row 15 | Buffer writes over render targets: BufferWriteImageSync alone, or with their fill match (F80/F81) | M-R4 m4-fm, m4-a3 (`LBPPC_FILL_MATCH=1`) vs M-R3 | Fill match on: pod 0.6 / map 1.8-1.9 from the reference (beta 4 0.6 / 1.7; without it 9.8 / 19.0); flare movie orange / black / jump series as beta 4; reload bytes 6x lower; Radeon iGPU +20-25 % FPS; pacing stddev +0.2 ms | fill match on (`LBPPC_FILL_MATCH=0` off) | M-R4 by the numbers |
| (G1) | Their deferred render-target refresh (`LBP3_DEFER_RT_REFRESH`) | M-R4 m4-ndr, m4-b2 | Off fixes the picture alone (0.6 / 1.7-1.9); beta 4 never deferred | off (`=1` on) | M-R4 by the numbers |
| A3 / row 16 | Lights #9/#32: their F44 alone vs with our clamp | M-R1 arm 2 `LBPPC_VIEW_CLAMP=0` | No exit, numbers as arm 1; the lights place needs eyes | ours (clamp on) | open: Ethan's eyes |
| A5 / rows 9-10 | Render size above 1080p: our SPIR-V constants vs their decode-time rescale | M-R1 1440p / 4K, `LBPPC_SHADER_SCALE=theirs`, `LBPPC_RENDER_RES_EXTRA=1` | No exit, sizes applied; theirs compiles ~20 new pipelines per size (ours 4); stripes / SMAA need eyes | ours (theirs behind the switch) | open: Ethan's eyes |
| A1 / row 14 | Readbacks: ours vs their `LBP3_READBACKS=0` | not run (their mode is in their shim) | - | ours | open |
| A4 / row 12 | Pipeline compile policy | not run (their pipeline subsystem not wired) | - | ours | open |
| A6, A7 | Their FSR 3 FG / scene-profile camera | not run (kept inert in G1) | - | ours | open |
| A8 / row 31 | Create mouse: theirs vs our touchpad mouse | hooks install (M-R1); needs the menu, then co-op | - | ours (touchpad) | open: Ethan, co-op |
| A9, A10 | Gyro; low-latency path | not run | - | ours | open |
| E8 | 60 fps (their extra frames) default | F1 (M-R5, below) | works offline (below); latency 5-6x the 30 fps path | off (frame_rate_limit 30) | Ethan (E8), after F2 |
| S2 pacing | 60 fps sessions: their vblank pacing (no present limit) vs LBPPC's low-latency limit at the target (`BB_FPS_LIMIT=<limit>`) | m5-f1-60 vs m5-f1-60L; m5-f1-120 vs m5-f1-120L | 60: latency 61.3 vs 48.5 ms, pacing stddev 1.05 vs 1.43, p99 17.6 vs 18.7 ms; 120: 64.1 vs 62.0 ms, 99 vs 97 FPS. Mixed: no clear winner | theirs (no limit) | open (next pacing look) |

## M-R5 launches (2026-11-26, RTX 4090, 240 Hz display, VSync on, 1080p; podmovie, MATCH=2)

| Run | Env | FPS (flips) median | pacing median / stddev / p99 ms | latency median ms | sim steps/s (60fps line) | map distance |
|---|---|---|---|---|---|---|
| m5-r1, m5-r1b, m5-r1c | none (30, after S2) | 30.0 | 33.33 / 1.35, 1.20, 1.04 / 36.5, 36.3, 35.8 | 10.8, 10.6, 10.5 | - | 1.7, 1.7, 2.0 |
| m5-f1-60 | `LBPPC_FRAME_RATE_LIMIT=60` | 59.8 | 16.64 / 1.05 / 17.6 | 61.3 | 30 (min 19 at loads) | 1.6 |
| m5-f1-120 | `=120` (variable rate, timed flips) | 99.0 | 8.38 / 1.52 / 17.1 | 64.1 | 30 | 1.4 |
| m5-f1-md | `=0` (match display: 240) | 85.1 | 11.15 / 1.94 / 17.1 | 60.2 | 30 | 1.6 |
| m5-f1-un | `=-1` (unlimited, VSync: 240) | 117.8 | 8.28 / 1.42 / 17.1 | 62.5 | 30 | 1.7 |
| m5-f4-fg | `=60` + `BB_FRAME_GEN=fsr3` | 30.0 (FG on top) | 33.33 / 1.56 / 37.8 | 28.8 | - (no extra frames: FG wins) | 1.5 |
| m5-f1-60L / -120L | as 60 / 120 + `BB_FPS_LIMIT=<limit>` | 60.0 / 97.0 | 16.65 / 1.43 / 18.7; 8.34 / 2.14 / 17.2 | 48.5 / 62.0 | 30 | 1.7 / 1.4 |

Radeon iGPU (`BB_GPU_ID=1`, F3 / F5; the iGPU runs this route at ~14 FPS in 30 fps mode, M-R4 m4v-i1g):

| Run | Env | FPS | pacing median / stddev / p99 | latency | sim steps/s median | device loss / 0x17 |
|---|---|---|---|---|---|---|
| m5-f3-60 | limit 60 | 13.6 | 66.8 / 14.4 / 101.1 | 221 | 11.8 | none |
| m5-f5-dxgi | limit 60, `LBPPC_PRESENT=dxgi` | 10.1 | 99.7 / 9.4 / 133.6 | 345 | 5.0 | none |
| m5-f5-gdi | unlimited, `LBPPC_PRESENT=gdi` | 11.9 | 81.6 / 3.8 / 115.7 | 337 | 10.1 | none |

F5 stability passes (presents arrive, no `0x17`, no device loss). But on a PC that cannot hold 30, the extra frames
slow the game itself: 11.8 / 10.1 / 5.0 steps a second against ~14 at 30 fps mode, with their status still "Active"
or "Held back by this PC" (their fallback to single presents did not engage). A slow-PC rule is needed before 60 fps
can be a default anywhere (E8).

No exit, no fault, no device loss in any run; the movie part of 60 fps runs presents once per pass ("30 fps in menus and
loading screens"). Latency in 60 fps sessions is in the GPU command thread and the present wait (frames queue on 60 Hz
vblanks: 22.6 / 13.6 ms of the 61): their port has the same pacing (no low-latency limit).
