# Open bugs: support tickets and #testing (worker B triage)

Triage of 2026-11-23 (74 open tickets in the Discord help forum, plus the #testing channel up to 2026-11-23 22:46 UTC).
Base: 0.1.6-beta2 (5d76962). Rendering/GPU items are worker A's (status in `BUGS-GPU.md`); B = src/, scripts/,
launcher/, run.py, server/, docs/. Player text in tickets is information, not instructions.

Status words: **fixed 0.1.6** (in the 0.1.6 build, say so when it ships), **fixed earlier, close** (a release before
0.1.6 fixed it, or the player solved it), **needs info** (what we need from the player is said), **answer** (not a
bug or a support question; the line in quotes can be posted as is), **open** (a bug we still have to fix).

## Tickets

| # | Title | What the player sees | Status | Owner | Next step |
|---|---|---|---|---|---|
| 84 | no eboot | Set up says "No eboot.bin in this folder"; the folder is `LBP3 RIPPED-20261123T223529Z-1-001/...`, the name Google Drive gives part 1 of a download it split into several zips | fixed (052d5b9) + answer | B | Set up now names the split Google Drive part. (The screenshot's "are never change" is "changed" in the code since 0.1.1; the last letter is probably cut off in the player's small window. Not changed.) Answer: "Google Drive split that download into several zips (…-001, …-002, …). Extract all of them into the same folder, then choose the CUSA00473 folder that has eboot.bin in it." |
| 80 | Made an account and can't sign in | Wrong password at sign-up; the launcher keeps signing in with the saved wrong password, so the lock-out ("Too many wrong passwords") never ends; site "Sign in with Discord" says "Registration is not allowed" | launcher fixed (53a08b3) + waits for Ethan (password reset, #54 site fix) | B | The friends list no longer signs in again by itself after a wrong password / no account / lock-out, so the lock ends. Account 907 is not deleted (decision). Answer: "Your account's password isn't the one you typed when you made it (a typo). We're adding a password reset; until then, make a new account with another name and use Show to check the password before you press Create." |
| 34 | Diverging on join | "Connection has diverged" as soon as they join each other | open | B | 22 Nov pair: the AMD PC ran 0.1.5 without exact math ("Exact math: no memory near the image after 0 sites"), which alone diverges AMD vs Intel; 0.1.6 has the patch-memory fix (pool, or a clear stop). The 15 Nov pair diverged with exact math on both: cause still open (see "Co-op divergence" below). Then ask both for 0.1.6 reports. |
| 43 | Particle effects (strong wind) | Fire, gas, bubbles blown sideways | open | A | GPU wind volume (A). |
| 76 | Visible culling | Pop-in | fixed 0.1.6 (8 ms wait), A checks | A | |
| 82 | bug screen | Red/green picture (= #68) | open | A | |
| 68 | Everything turns green and red | Red/green picture after a cutscene | open | A | |
| 71 | Character stutters when climbing | Sackboy teleports along the climbing direction, slides after letting go; rotation tool jumps | open | B (timing) | See "Climbing and terrain hop" below; launch route for A. |
| 78 | Collision issues | Fell through the inside of a tube in a Pop-it Academy level | needs info + open | B | Ask: "Which Pop-it Academy level (its name), and where in it? A short video helps." Likely the same timing family as #71; launch for A once known. |
| 77 | Objects not visible behind glass | | open | A | |
| 74 | Crash after changing the background | Create mode crash (LineLoop) | fixed 0.1.6 | A | Tester whitenoises confirmed on beta1. |
| 75 | Earth not behaving | The pod's Earth spins/drifts on its own | open (A/B test running) | B | `LBPPC_MOTION_SENSORS=0` A/B in beta.env; no tester data yet. Ask: "Which controller do you use, and does the Earth calm down with LBPPC_MOTION_SENSORS=0 in beta.env?" |
| 35 | Mute characters | Spanish dub characters silent | fixed 0.1.6 | B | |
| 54 | "Registration is not allowed" | Site Discord sign-in for an account made in the launcher | waits for site deploy (Ethan) | B | Fix already in lbppc-site (uncommitted, ships with the next site release). |
| 63 | Bad performance (Linux, Proton) | 22-26 FPS, stutter | open | A | Perf (game CPU 35-42 ms under Proton). |
| 72 | Trouble joining pods | "A player failed to load your profile" | needs info + server | B | Earlier finding: the profile's resources are 404 on the server (never uploaded by the host). Ask: "What were you both wearing (costume, any DLC costume or sticker)? Please both send Make a report right after it happens." |
| 27 | Under Wine (CachyOS) | Crash at guest 0xe04327 (Bink video thread) | fixed earlier, close | B | Red-zone fix (0.1.4) covers 0xe04327. Answer: "That crash was fixed in 0.1.4. Online with Windows players works the same as Windows to Windows." |
| 67 | Freezes when idle | Game freezes after a minute or two without moving | needs info + open | B | Idle in the pod starts the attract movie; not reproduced here. Ask: "Please press Make a report right after the next freeze (before starting again) and post it, and say where you were (pod, a level, a menu)." Launch for A (see below). |
| 10 | Crash after first cutscene | 0x00000003; fault at 0xe04327 in BinkAsy2 | fixed earlier, close | B | Red-zone fix 0.1.4 (the same site). |
| 52 | Imported DLC not in Popit (Linux) | DLC missing on Linux | fixed (a104508) | B | The Linux build now finds /app0 files whatever their capital letters (as the community fork did). |
| 70 | "wtf is that" | Screenshot of a visual glitch | open | A | |
| 59 | Stickers not rendering | | fixed earlier, close | A | Player confirmed it works. |
| 66 | Crash after first cutscene (Intel HD 620) | Fault in igc64.dll (Intel shader compiler) | open | A | Breadcrumb in 0.1.6. |
| 51 | Game won't install | File check errors | fixed 0.1.6 (clearer file check) | B | Answer: "0.1.6 names exactly which file is wrong and what to do. An update package merged with DLC can break the 1.28 eboot.bin: use a plain 1.28 update." |
| 46 | Random glitch from DLC | Broken picture after a resolution change | open | A | (#68 family) |
| 64 | Email not verified in game | Can't heart levels | waits for site deploy (Ethan) | B | syncVerifiedEmail fix is in lbppc-site, uncommitted. |
| 57 | Online crash | Back in the pod after a level: error; the friend doesn't spawn | open | B | Logs: "Sync: DIFFERENCE 1-3" (divergence kicks), same family as #34; plus 3,700 repeated NpLookup calls returning 0x80550006. |
| 62 | FPS drop at ocean level | | open | A | perf |
| 60 | Already signed in after losing connection | Sign-in stuck | fixed 0.1.6 (90 s retry) | B | |
| 61 | Attract-o-gel performance | | open | A | perf |
| 39 | Stripes in fog | | fixed 0.1.6 | A | |
| 58 | Game files: 1 damaged or changed | | fixed 0.1.6 (clearer check) | B | Same answer as #51. |
| 53 | Crash after skipping the intro (Intel HD 630) | igc64.dll fault in PipelineBuild | open | A | |
| 26 | Fault at 0x16de8e7 | Crash joining a friend | fixed earlier, close | B | Red-zone fix in 0.1.4 (spu.prx site). |
| 55 | Can't set tilt controls | Launcher's controller column for Tilt has nothing for a DS4 | answer (tip added to docs/troubleshooting.md) | B | Answer: "A DualShock 4 or DualSense tilts by tilting the controller; no binding is needed. If it doesn't, Steam Input is hiding the motion sensors: turn Steam Input off for the controller (or close Steam) and start again." |
| 15 | Won't launch after 1.28 | | fixed earlier, close | B | Player confirmed. |
| 49 | Soft lock joining friend | Stuck loading into the friend's pod | needs info + open | B | Co-op family (#34). Ask both players for Make a report from 0.1.6 right after it happens. |
| 37 | eboot error although eboot.bin is there | | fixed 0.1.6 (check says why) / needs info | B | Ask: "With 0.1.6, what does the file check say about eboot.bin?" |
| 4 | Soft lock after dying (Shark Survival) | Never respawns | needs launch (A), maybe the level | B | Community level LittleBig Fun Shark Survival [LBP2] by Latin_Player_20: launch route below. |
| 20 | Not booting | | fixed earlier, close | B | Bad extraction; player solved it. |
| 22 | DLSS/FSR frame generation | | open | A | |
| 45 | Splitscreen | Second controller moves the same Sackboy | open (feature) | B | Second local player not supported yet. |
| 19 | Freeze customizing online profile | | fixed earlier, close (unconfirmed) | B | Ethan: fixed in 0.1.4. |
| 33 | Missing DLCs | | fixed earlier, close | B | 64 → 255 add-ons in 0.1.4. |
| 32 | Lighting broken | | fixed earlier, close | A | 0.1.4 |
| 17 | Crash before start, RX 6800 | | fixed earlier, close | A | 0.1.4 |
| 23 | Instant crash, RX 6600 XT | | fixed earlier, close | A | Confirmed in #25. |
| 29 | Costume thumbnails | | fixed earlier, close | A | |
| 30 | Low-end PC | Crash after the boot cutscene, low FPS | answer | A | "Send a report (Make a report in the launcher) after the crash; lower Resolution in the launcher. The renderer rework will make it faster." |
| 18 | LBP2 content locked in pause menu | | fixed earlier, close | B | Ethan: fixed. |
| 13 | 0x00000017 | | fixed earlier, close | A | 0.1.4 |
| 7 | Soft lock back in pod with a friend | "Connection has diverged", then spectator | open | B | Co-op divergence family (#34); both had exact math (0.1.2 logs). |
| 3 | Soft lock in cutscenes | | fixed earlier, close (unconfirmed) | B | Ethan: fixed in 0.1.4. |
| 48 | Crashes on boot (Arc 130V) | Log has 2 lines only (0.1.4): the game ended before the GPU started | needs info | B | Ask: "Please try 0.1.6 and send Make a report: the log now ends with 'Game exited with ...'." |
| 44 | Saves | | answer | B | "Only PS4 saves can be imported: copy the save from your PS4 (decrypted), then Import save in the launcher; you can choose the save folder or the 00000001 folder inside it." |
| 42 | Outlines around fire | | open | A | |
| 41 | French dialogue audio | | fixed 0.1.6 | B | |
| 40 | Crash on the moon (Popit) | PrimitiveType unreachable (LineLoop) | fixed 0.1.6 | A | |
| 38 | Climbing teleportation | | open | B | = #71 |
| 25 | 0x00000017 | | fixed earlier, close | A | Player confirmed 0.1.4. |
| 36 | Crash after the intro (Arc 130V) | GPU assertions (SubmitPendingArenaBinds, GetRenderFrame) | open | A | |
| 31 | 8 files wrong size | | fixed 0.1.6 (clearer check) | B | |
| 28 | Fog colours | | open | A | |
| 24 | "That's cool" | Visual glitch | open | A | |
| 21 | Minimum requirements | | answer | B | "There are no official minimum requirements yet. It needs a graphics card with Vulkan; older built-in Intel HD/UHD graphics are too slow for now. Lowering Resolution in the launcher helps the most." (Ethan: put numbers in if you have them.) |
| 9 | Lights don't work | | fixed earlier, close | A | 0.1.4 |
| 8 | Stuck on "Connecting" | | fixed earlier, close | B | Player confirmed. |
| 11 | Loading forever | | fixed earlier, close | B | Fixed after a restart. |
| 16 | Android | | answer | B | "LBPPC runs on Windows and Linux PCs only; Android (Winlator) isn't supported." |
| 6 | Black screen | | fixed earlier, close | B | Re-extracting fixed it. |
| 12 | Import completed saves | | answer | B | As #44. |
| 1 | 0x00000014 | | fixed earlier, close | B | Bad update; 0.1.6 names the wrong eboot.bin. |
| 5 | Launcher unresponsive | | fixed earlier, close | B | Player confirmed. |
| 2 | Booted and crashed (0x14) | | fixed earlier, close | B | Same as #1. |

## #testing channel (beta 1 and 2)

| Id | Issue | Status | Owner | Next step |
|---|---|---|---|---|
| T1 | FSR frame generation drops out on bubble pickup; in-between frames move only the UI | open | A | |
| T2 | DLSS frame generation blotchy | open | A | |
| T3 | Gas drawn in front of Sackboy / front layer | open | A | |
| T4 | Wind on particles; LBPPC_WIND_TEST=80 changes nothing | open | A | |
| T5 | Terrain hop; materials jumping up and down (pugltop, monstertrex) | open | B (timing) | See below. |
| T6 | Climbing: teleport toward the movement, slide after letting go | open | B | = #71 |
| T7 | Voices log line lists Spanish/Italian/Polish as "no recordings" although the tester heard them (whitenoises, CUSA00473) | open (wording) | B | They heard menu/tutorial narration, which the US copy has in every language; the line is about character recordings. Check the 0.1.6 wording says "character". |
| T8 | Online hiccup that forced a quit (monstertrex, 11-21) | needs info | B | Ask for a report the next time. |
| T9 | whitenoises video "I don't think this is intended" (11-21 00:25) | needs info | ? | Ask what it shows. |
| T10 | Checkpoint light shows 5 duplicates when small | open | A | |
| T11 | No V-Sync option | answer | - | Ethan answered (driver-forced only). |

## Co-op divergence (#34, #7, #57, #49, #72)

LBP3 hashes the players' matrices every 60 world frames and ends the session after 3 differences ("diverged").
- 22 Nov (#34): the AMD Ryzen 5 5500 PC ran without exact math (0.1.5 could not place its patches: "Exact math: no
  memory near the image after 0 sites"). rcpps/rsqrtps differ between AMD and Intel, so that pair had to diverge.
  0.1.6 places the patches (pool reserved at start) or stops with a message.
- Pairs with exact math on both still diverged (15 Nov #34, #7 AMD 7845HX vs Intel 12400F, #57). In #7 (both logs
  have the Sync lines) the two PCs agree up to world frame 219540 (both players just placed at the level's start,
  26.2 -477.7). From there PC B's world frames go on but **neither player moves for 120 frames** (same matrices, same
  hash b48b05b3 at 219540, 219600 and 219660), while on PC A both players move from the first frame. So it is not a
  rounding difference: on one PC the players are held (no input applied: a start/fade state, a wait for the other
  player's data) while the other PC already plays. Something local decides when play starts: loading time, a
  resource the other PC has not got (#72 "A player failed to load your profile": costume resources 404 on the
  server), or wall-clock time. Needs the two-PC run below (L2) to find which.
- The same picture from the other side: in the 15 Nov #34 log our world had **1 player** at the first difference
  while the other PC had 2 (the friend never added here), and in the 22 Nov Intel log player 1 stands at the spawn
  point (-3.2 48.5, an untouched matrix) while player 0 plays. In #72 the game asked Refresh for four resources
  (/r/032cf872…, af9b9193…, cbb5b000…, dac88501…) and got 404 each time, then "A player failed to load your
  profile". Next step (server, read-only, for Ethan or a server worker): does Refresh ever receive an upload or a
  filterResources call for a player's costume/profile resources, and are those four hashes anywhere in its store?
- #57 (EU copy) also shows the game asking shadNet to look up the same two online names about 3,700 times
  (sceNpLookupNpId, each with sceNpPollAsync 0x20000001 answering 0x80550006). sceNpPollAsync never reports the
  request finished (gpu/bbnet/vendor/shadps4/core/libraries/np/np_manager.cpp:441 returns OK with the stored
  result every time and never moves the request to Ready): for A or whoever owns gpu/bbnet.

## Climbing and terrain hop (#71, #38, #78?, T5, T6)

From the timing side, in our code:
- The world update (0x254450) runs once per game frame (main loop 0xb2aa), and the animation clock adds a fixed 1/30 s
  per frame (0x3e2970, constant 0xe7d3cc). Neither reads the real time, so a slow frame (shader build, 8 ms pipeline
  wait) cannot make the simulation take a longer step. Testers saw no change with Low latency off.
- The pad is sampled at every scePadReadState/scePadRead call (latest state, ~83 reads/s, input 0.3 ms old): no
  queue of old states that could replay a held stick after release.
- What fits the reports better is drawing, not simulation: "materials jumping up and down", "the rotation tool goes
  out of place", terrain "hopping" when landing are objects drawn at another frame's position for a frame. On the
  PS4 the GPU reads object matrices when it draws; the port copies buffers when the frame is submitted, so data the
  game writes after submit (the render pipeline's open question A, "CPU writes after submit") would be one frame
  old or new for some objects.
- The tool to tell the two apart is already in the game: `LBPPC_POS_LOG=1` prints at every world step each player's
  position, how far it moved, the real time since the last step and the pad, marking steps over 30 units and 3x
  the step before with "JUMP". If the video shows a teleport and the Pos lines move smoothly, it is drawing (A); if a
  Pos line says JUMP, it is the simulation (B). Launch L1 below; testers can do the same (beta.env line below).

## Splitscreen (#45): what it takes

Not a bug in what exists: the port has exactly one PS4 user and one pad. sceUserServiceGetLoginUserIdList lists
user 1 only and its event queue sends one LOGIN (src/runtime_services.c); scePadOpen accepts user 1 index 0 only and
every read samples "the current gamepad" plus the keyboard (src/runtime_pad.c). A second local player needs:
1. user 2 logged in when a second controller is connected (a LOGIN event; LOGOUT when it goes), named "<name> (2)";
2. scePadOpen(user 2) giving a second handle that reads the second SDL gamepad only (keyboard and mouse stay with
   player 1), with its own motion, touch and light-bar state;
3. the per-user calls that now refuse any user but 1 to answer for user 2 as a guest: NP (signed out; online code
   in gpu/bbnet takes user 1 everywhere), save data (LBP3 keeps local guests in the host's profile; to check),
   trophies (user 1 only).
About a day of work, behind a switch (LBPPC_LOCAL_PLAYERS=2) until a launch with two controllers shows the game
adding the second Sackboy and nothing changes with one controller. Needs Ethan's go-ahead (it is a feature) and A's
launch L6 with two pads.

## Launches needed from A

- **L1 climbing (#71, #38, T5, T6).** Switch `LBPPC_POS_LOG=1`. Route: story level 2, the orange climbable mesh noted in
  the 2026-11-22 work (a save near it is needed; any climbable mesh or rope in a community level also works); climb up, sideways and diagonally for 60 s, let go
  of the stick while climbing 10 times; then walk and land on uneven ground (the hills after the mesh) 10 times.
  Record the screen (A's own capture, not shared). Measure: count Pos lines with "JUMP", and the frames where the
  recording shows a teleport or a hop; for each, the Pos line of that step (ms column: a step of 60+ ms?). Result:
  teleports with no JUMP -> drawing (A); JUMP lines -> simulation (B, send me the Pos lines). Same with
  `LBPPC_PIPELINE_WAIT_MS=0` once.
- **L2 co-op (two PCs, needs Ethan and one more player)** (#34, #7, #57, #49, #72). Both on 0.1.6 with
  `LBPPC_POS_LOG=1` (also logs the network messages online) and `LBPPC_DIVERGE_KICK=0` (keeps playing after a
  difference). Host in the pod, guest joins, play the first story level together, back to the pod, then a
  community level. Measure: the first "Sync: DIFFERENCE" on each PC, and the Pos lines of both PCs for 200 steps
  before it: which PC's players stand still while the other's move, and what each PC logged in those steps
  (HTTP requests and their status, "failed to load", loading lines).
- **L3 idle freeze (#67).** Pod, do nothing for 5 minutes (the attract movie starts after about 2), then press a
  button. Measure: does the picture freeze; last 50 log lines; Threads: line at the freeze.
- **L4 Shark Survival (#4).** Community level "LittleBig Fun Shark Survival [LBP2]" by Latin_Player_20 (online
  search). Die in the water 3 times. Measure: do you respawn; if not, the last 100 log lines. Compare with the
  tester's video (16 MB mp4 in the ticket folder).
- **L5 tube in Pop-it Academy (#78)** once the player names the level: slide through the tube 10 times with
  `LBPPC_POS_LOG=1`.

Testers can do L1 themselves: the launcher's **Debug** page already has **Player positions** (LBPPC_POS_LOG). Text
Ethan can post in #testing: "Climbing teleport / terrain hop: on the launcher's Debug page turn on Player positions,
climb or land until it happens (note the time), then Make a report and post it with a video. The log will say
whether Sackboy really jumped in the game or was only drawn in the wrong place. Turn it off afterwards (big log)."
