# LBPPC 0.2.0 beta 1: tester guide

Thank you for testing! 0.2.0 beta 1 is the **merge beta**: LBPPC and the other LittleBigPlanet 3 PC port
(sethlikepie/littlebigplanet3-pc) are now one program. Everything from 0.1.6 beta 4 is still in it, and most of the
other port's features came along: a 60 fps mode, a bigger in-game menu, trophies, video recording, per-player
controllers and more. Nobody has played all of it on a real PC yet. That is your job: try the things below, tell us
what you see, and send a report.

This is a beta. It can have new bugs. Keep your saves safe (step 1 below) and keep your normal LBPPC around.

**Defaults are the same as 0.1.6.** The game still runs at 30 fps unless you choose more, and every new extra
(recording, the F12 report key, Discord status from the game, the slow-PC rules, the other port's menu looks) is off
until you turn it on in the in-game menu (Insert on the keyboard, or L3 + R3 on a controller) or in the launcher.
You never need to edit a file for them.

**The launcher's pages:** **Game** (game folder; resolution, display mode, **Frame rate**, **Frame generation**, low
latency, upscaling (FSR 1), language, save file; Online with the Discord status), **Controls** (controllers in the
background, Create mode mouse, motion sensitivity, the keys and buttons), **Extras** (the performance counter, video
recording and the F12 report, trophies, the save list with pictures, mute in the background, the in-game menu look) and
**Debug** (logs, fixes and the slow-PC test rules). The same names as in the in-game menu; a change in one shows in
the other. **The launcher's new texts are in English for now** (translations come later). Importing a PS4 save and
opening the saves folder are in the Save file list; the log file opens from the log window (Show log).

**What's new in 0.2.0 beta 1** (from the merge):
- **60 fps mode** (offline): launcher **Frame rate**, or the in-game menu's **Frame rate** page: 30 (the original
  game, default), 60, 120, match the display, or no limit. The game itself still steps 30 times a second; the extra
  frames are drawn in between. Online it stays at 30 for now (see the co-op test in section 4 for the one exception).
  **Going from 30 to a higher rate in the in-game menu needs a restart** (the menu says so and has an Apply and
  restart button); between higher rates, and back to 30, it changes at once.
- **Frame generation together with 60 fps**: frame generation (FSR 3.1 or DLSS) can now run on top of the game's own
  60 or 120: it adds its frames between the drawn ones (60 becomes 120 on a fast enough display).
- **Bigger in-game menu**: new pages **Camera** (free camera, teleport), **Players** (which controller is which
  player, keyboard player, controllers in the background, motion sensitivity), **Trophies** (your trophy list with
  pictures; a notice in the corner when you earn one), **Recording** (video recording with F9, effect capture with
  F10), **About** (bug report, Discord status, save list). **Display** changes the display mode, window size, monitor
  and exclusive mode live. **Controls** has button mapping and the Create mode mouse. **Counter** has new items (GPU
  3D engine, driver video memory, upscaler, total RAM), its corner, size, opacity and layout, and the **menu look**
  (LBPPC's, or three looks from the other port).
- **PC settings from the game's own Settings screen** (built on Emre_exe's PR #31): pause, **Settings**, then the
  **PC** section at the bottom has one button, **PC settings**. It opens LBPPC's own in-game menu (the one Insert or
  L3 + R3 opens) with every PC setting in it; close it with Circle or Esc and you are back in the game's Settings
  screen where you were. The same settings as the launcher (a change in one shows in the other).
- **Create mode mouse** (off): point, click and scroll in Create mode with the mouse.
- **Trophies** (on): earned in the game, shown in the corner and listed on the Trophies page. For names,
  descriptions and grades, paste your own PS4 trophy key under Extras > Menus and trophies > Trophy key (a shadPS4
  `keys.json` beside `lbppc.ini` works too). It stays on your PC and is never in logs or reports.
- **Video recording** (off): F9 starts and stops; the video goes to the `videos` folder in your user folder.
- **F12 bug report** (off): saves one zip with what the game was doing (no logs, no passwords; a picture only if you
  ask for it). Nothing is sent anywhere.
- **Discord status from the game** (off): the game itself tells Discord where you are.
- **Save list with pictures** (off): the game's save chooser with pictures.
- **Slow PCs** (off, launcher Debug page, a test of two rules): "Next start at 30 if this PC was too slow" and "Go to
  30 while playing if this PC is too slow", for PCs that cannot keep 60.
- **Import from LittleBigPlanet 3 PC**: the launcher can take your settings and saves from an install of the other port
  (the launcher's save file list: "Import from LittleBigPlanet 3 PC...").
- Fixes found while testing the merge: a crash (GPU device lost) a few seconds after the Trophies page was opened, and
  a timing clash between NVIDIA Reflex and the presenter during window resizes.

## 1. Install it next to your normal LBPPC

Do **not** unzip it over your normal LBPPC folder.

1. **Back up your saves first.** Open your normal LBPPC folder and copy the `user` folder somewhere safe
   (for example your Desktop, renamed to `user-backup`). That folder holds your saves and profile.
2. Unzip `LBPPC-0.2.0-beta1-windows.zip` into a **new** folder, for example `C:\LBPPC-merge-beta`.
   You will get a folder called `LBPPC` with `LBPPC.exe` inside.
3. To play with your own saves, copy your `user` folder (a copy, not the original) into the new `LBPPC` folder,
   next to `LBPPC.exe`. Your 0.1.6 settings come along with it.
4. Start `LBPPC.exe` from the new folder. The title bar should say **0.2.0-beta1**.
5. Choose your game folder (and the 1.28 update folder, if yours is separate) and let it set up, the same way you
   did the first time. Sign in again on the Online page if you play online.
6. The first start builds the shader cache once (the first minutes may stutter). That is normal.

**Linux (AppImage):** run `LBPPC-0.2.0-beta1-linux-x86_64.AppImage`. Your files live in `~/.local/share/LBPPC`,
the same place as before, so back up `~/.local/share/LBPPC/user` before you start it.

## 2. Test switches (A/B tests)

A few tests need a switch. As in beta 4: open **`beta.env`** in the new `LBPPC` folder with Notepad, delete the `#` in
front of one line, save, start the game from the launcher. Put the `#` back to go back to normal. One switch at a
time. The log's first lines say `Test switches: ...`. On Linux, a `beta.env` you already have in
`~/.local/share/LBPPC` is kept as it is: add the line yourself.

New in this beta:
- `LBPPC_60FPS_ONLINE=1`: **only for the co-op 60 fps test** (section 4), with a friend who also runs 0.2.0 beta 1.
- `LBPPC_FLIP_RATE_LATCH=1`: 60 fps only, if the frame rate falls back to 30 by itself in a busy level and stays there.
- `LBPPC_F103_HOTENV=0`: only if something with bloom or glow looks different from 0.1.6 (a speed fix off).

All beta 4 switches are still there.

## 3. Sending reports

After each test, click **Make a report** at the bottom of the launcher, and send the zip in the beta channel with a few
words: which test, which switch was on, what you saw. With **F12 saves a bug report** on (menu, About page), F12
in the game also saves a zip (in `out/reports`); add it if it shows the moment you mean.

## 4. What to test

### 60 fps (offline)
- [ ] Menu, Frame rate page: try 60, 120 and "no limit" in the pod, a story level and Create mode. Smooth? Does the
      game run at the right speed (not faster, not slower)?
- [ ] Start at 30, choose 60 in the menu: it should say "Restart the game to apply". Apply and restart: 60 now?
- [ ] At 60, switch to 120 and back to 30 inside a level. Any crash or stutter?
- [ ] At 60 and at 120, turn frame generation (FSR 3.1, DLSS) on and off. Smooth? Ghosting? The counter shows the
      frames per second with the generated ones.
- [ ] Slower PCs (laptops, integrated graphics): at 60 the game itself can slow down. On the launcher's Debug page,
      try "Next start at 30 if this PC was too slow" and "Go to 30 while playing if this PC is too slow". Do they help? Tell us your GPU.

### Co-op at 60 fps (two PCs, F2)
This needs two players on two PCs, both on 0.2.0 beta 1, both signed in. Online games normally stay at 30. For this
test only, both of you turn on the line `LBPPC_60FPS_ONLINE=1` in `beta.env` (then set the frame rate in the menu).
1. Both players at 60: play the reset tutorial, then one story level together, about 15 minutes.
2. One player at 60, the other at 30 (Frame rate page): the same again, about 15 minutes.
3. Then turn the line off again (put the `#` back).

What to look for and tell us: does the session stay together (nobody thrown out, nobody frozen)? Is a wheel or
object stuck for one player and not the other? Does it stutter more than at 30? After each part, both players click
**Make a report** and send the zips together (say which one was at 60). The sync log we need is in them: the
`Sync:` lines of the game log, `out\last_run.log` in your LBPPC folder (the runs before are in `out\logs`). Lines
with `Sync: DIFFERENCE` or `Sync: WATCH` are the interesting ones.

### The in-game menu
- [ ] Open every page (Insert, or L3 + R3). Anything that does not work, looks broken, or does not stay changed after
      a restart?
- [ ] Counter page, **Menu look**: try all four. Readable? Anything cut off?
- [ ] Display page: change display mode and window size while playing. Any crash?
- [ ] Trophies page: does the list show your trophies with pictures? Earn one: does the notice show?

### The menu's LBPPC look and seven pages (beta 2)
From beta 2 the in-game menu has **LBPPC's own look** (the launcher's night blue, lime stitching and cardboard tags)
and **seven pages**: Frame rate, Display (with the old Picture page), Controls (with Players), Counter, Game
(Trophies, the save list, Discord, mute, the menu look), Capture (Recording, free camera, bug hunting) and About.
If you were on the old default look you are moved to the new one once; **Game > Menu look** has LBPPC,
LittleBigPlanet 3 PC and Plain.
- [ ] With a controller only: open the menu, move with up / down, change switches and choices with left / right,
      change page with L1 / R1, close with Circle. Could you reach and change everything without the mouse?
- [ ] The strip above the buttons: does it explain the setting under the cursor and say when it applies ("Applies at
      once", "After a restart", why something is greyed)? Any text cut off?
- [ ] Counter page: tick a readout. Does the counter show it at once, while the menu is still open?
- [ ] Change the frame rate from 30: does the footer say "Frame rate: after a restart", and does Triangle offer
      Apply and restart?
- [ ] At your resolution (720p, 1080p, 1440p, 4K): readable? Anything cut off? Tell us your resolution.

### The PC settings button in the game's Settings screen
- [ ] Pause, Settings, PC (at the bottom), **PC settings**: does LBPPC's menu open, with a controller and with the
      keyboard? Its description shown beside the button?
- [ ] Close the menu with Circle (or Esc): are you back in the game's Settings screen, on the same button, and did
      the press not also close the Settings screen?
- [ ] Online: open it from the Settings screen in an online game. Does the game keep running normally underneath?
- [ ] Local co-op: open it with the second player's controller. Can that controller move through the menu?
- [ ] Anything in the game's own Settings screen that stopped working?

### Controllers and players
- [ ] Players page: with two controllers, choose which is player 1 and 2. Does it stick after a restart?
- [ ] Keyboard player, "controllers work while the game is in the background", motion sensitivity.
- [ ] **Players on this PC** (launcher, Controls page; #45): set 2, start with two controllers. Does a second Sackboy
      join with the second controller? Does player 1 still have the keyboard and mouse? Unplug the second controller:
      does player 2 leave cleanly? Set it back to 1: is everything as before? Online with 2 (both PCs on 0.2.0): what
      happens? Send a report either way (the log's header says "Players on this PC: 2").
- [ ] Controls page, Button mapping: change a button, play, change it back.

### Create mode mouse
- [ ] Controls page: turn on **Mouse in Create mode** (also on the launcher's Controls page). In Create mode, point at
      things, click, use the wheel, point at the Popit menus. What works, what doesn't?

### Recording, F12 report, Discord, save list (all off by default)
- [ ] Recording page: turn on **Video recording (F9)**, press F9, play a bit, F9 again. Does the video play? Sound?
- [ ] About page: turn on **F12 saves a bug report**, press F12 in a level. A zip in `out\reports`?
- [ ] About page: **Discord status from the game** (or the launcher's Discord status, "Playing + where I am")
      with Discord open. Does your status show the place you are in?
- [ ] About page: **Save list with pictures**. Does the save chooser show your saves?

### Upgrading from 0.1.6
### Intel graphics and slow PCs (#53, #66, #92, #86, #36)
- [ ] Intel HD / UHD / Iris Xe / Arc: does the game get past the intro and into the first level? Send a report either
      way. If it crashes: first with Frame generation **Off**, then also with the newest driver from Intel's site
      (Windows Update often has an old one), and say which driver version you have.
- [ ] Slow PC: Frame rate 30, Frame generation Off, Resolution 1280 x 720, Upscaling FSR 1. Playable? Turn on
      **Slow-frame profiler** (Debug page) for the report.

- [ ] With a copy of your 0.1.6 `user` folder: are your settings (resolution, upscaler, frame generation, counter)
      kept? Do your saves load?

### Everything from beta 4
All of beta 4's tests still apply (docs/beta-0.1.6.md): fog stripes at 1440p and above, pop-in after Clear shader
cache, frame generation switching, the pod's Earth, voices, online sign-in. Most useful now: does anything that was
right in beta 4 look or behave worse in this beta? Tell us what and where.

## 5. Quick checklist

- [ ] Backed up `user`, installed in a new folder, title bar says 0.2.0-beta1
- [ ] Settings and saves from 0.1.6 still there
- [ ] 60 fps offline: smooth, right game speed, switching live works, 30 -> 60 asks for a restart
- [ ] Frame generation on top of 60 / 120
- [ ] Launcher pages (Game, Controls, Extras, Debug): every switch there matches the in-game menu
- [ ] Every menu page opened; the four menu looks
- [ ] The PC settings button in the game's Settings screen opens the menu
- [ ] Trophies list and notice
- [ ] Two controllers: player choice sticks; Players on this PC = 2 adds a second Sackboy
- [ ] Create mode: paint with the advanced colour selector, change the background, open the Popit on the moon (#104,
      #40, #74): no crash? Do outlines look closed?
- [ ] Create mode mouse
- [ ] Recording (F9), F12 report, Discord status, save list
- [ ] Co-op at 60 (two PCs, `LBPPC_60FPS_ONLINE=1`), reports from both players
- [ ] Anything worse than beta 4
- [ ] One report per test, with which switch was on
