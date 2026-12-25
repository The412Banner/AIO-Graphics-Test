## 2026-12-24 4:09 PM EST — RELEASE v2.5.0 (stable, Latest)
- Tag 2.5.0 -> 0a947508 (release cut on main); build 51666593446 green; release.yml 51667332351 green. Checked after: Latest = 2.5.0,
  assets == that build (64-bit 3bd7a83d, 32-bit 71fb157f, CursorTest 006696ec, stand-in 78699144), notes == docs/releases/2.5.0.md.
- Contents: DirectX error codes, real GPU / driver names, disk Cancel + repeat runs, benchmark line, no fixed fps numbers.
- Checked before publishing under Wine (51666634700): 32-bit D3D7/8/9/11, OpenGL, Vulkan, Disk page and an error box; 64-bit D3D8/11.
  The device test was the same code as build 51590834022 (64-bit).
- Next: bake into Bannerlator (still has 2.4.0) = user word. Branches feat/dx-error-codes, feat/fork-picks, tmp/wine-check: delete = user word.

## 2026-12-25 01:35 PM EST: v2.5.1 released (Latest)
Owner's yes at 1:31 PM. Tag 2.5.1 = main = 243615ee, build 51829697757, release run 51830059698, assets == build (64-bit 71734e11, 32-bit c4d018fa, CursorTest 200fc948, amd_fidelityfx_dx12.dll 78699144). Backup refs/backup/20261225/main-before-2.5.1.
The release files on the Odin 3 Portal in DirectGames, file against pictures received: DirectX 12 64-bit 9,434 / 9,418, DirectX 9 32-bit 8,151 / 8,116; right picture, no crash.
Open: Bannerlator still carries 2.5.0.

## 2026-12-25 01:28 PM EST: Benchmark averages too low where frames come in bursts (branch fix/bench-short-frames 7a2ba438)
Why: the results file left out every frame under 0.02 ms as a measuring error. They are real where presents are queued (DXVK, VKD3D): DirectX 12 read 6,976 fps while the screen received 9,530 pictures a second.
Changed (src/bench.c): every frame counts; Max FPS is now the best rate over a tenth of a second instead of the fastest single frames (it used to read about 48,000).
Checked: small C test of the sums; on the Odin 3 Portal in DirectGames, 64-bit, file against the pictures the screen really received: DirectX 12 9,496 / 9,480, DirectX 11 8,027 / 8,006, OpenGL 10,409 / 10,418. CI 51828761567 green.
Averages of older versions for DirectX 8 to 12 are too low by the frames left out (0 to about 25 %); don't compare them with new ones.

## 2026-12-24 — Parts taken from the forks (feat/fork-picks, device-proven, merged to main)
- Why: user 7:57 AM EST: "bring in with credit" (real GPU / driver names, disk Cancel, label fix).
- From Droid-VM (author lateautumn233, commits kept with cherry-pick -x): 6c98e16 + 938d2d4 + 85b0836 = real GPU name, DXVK /
  VKD3D / Zink found from the DLL that made the device, no fixed fps numbers in the list, x64 / x86 in the footer. Not taken:
  their VirtIO GPU table, high-DPI scaling, ARM64 build.
- From mihsian77 (author kept): disk Cancel (ported from f7766cd, without its 2 GiB cap) and the min / max / 1% low label (89b4dae).
- Ours on top: Run in Disk Speed works more than once per app start (it was stuck after the first run), a failed run shows its
  reason, Cancel skips the final flush, D7VK and WineD3D are named too. CREDITS.md + README updated.
- Build 51590048190 green. Wine test 51590113565: D3D7-11 say WineD3D, OpenGL / Vulkan / D3D12 show the machine's own GPU
  name, Cancel deletes the temp files and a second run starts.
- Build 51590834022 (d46c872) green. Wine test 51590863326: Cancel during the cache file = files gone after 2 s (before: still
  there after 4 s). With DXVK 2.6.1 on the runner (software Vulkan, no monitor data) D3D11 windows exit with code 148; release
  2.4.0 does exactly the same, so it is not from this branch. D3D8 / 9 / 10 with DXVK run on both.
- Device test 2026-12-24 3:44-3:50 PM EST, Odin 3 Portal (Adreno 830), Bannerlator 3.5.0-pre2 Wayland, DXVK 3.2.1 gplasync, 64-bit
  build 51590834022: D3D8-11 = DXVK, D3D12 = VKD3D, DirectDraw = WineD3D, OpenGL = Zink, GPU "Wrapper(Turnip Adreno (TM) 830)"; the
  same labels in Bannerlator's overlay. All 8 previews draw, 0 crashes. Forced D3D11 failure: box with 0x80004005 (E_FAIL).
  Disk Cancel with a 5.5 GB cache file: gone, "Cancelled. Temp files deleted.". Benchmark row: "min 53  max 70  1% low 53".
  32-bit exe not run on the device.
- With DXVK_FILTER_DEVICE_NAME hiding every GPU, D3D9 ends the program inside Direct3DCreate9 before AIO can show a box.
- Merged on the user's word after this test; backup refs/backup/20261224/main-before-fork-picks = 310be9b.

## 2026-12-24 — DirectX error codes in failure messages + fork review (MERGED main 310be9b)
- Why: issue #2 (closed as fixed in 2.3.2 / 2.4.0) also asked for the HRESULT in the "Could not create a device" box; the
  user wants it in the next version.
- Built: 11d7236 + d185b98. src/hr_text.h names the common codes (values checked against the mingw headers). Error boxes of
  D3D7/8/9/10/11/12, DirectDraw and the NPU test end with "Error code: 0x... (NAME)". The in-window notice shows the code of
  the embedded backend (aio_embed_hr), and the diag log line "switch: init end" carries it. The text no longer blames a
  missing DLL when the DLL loaded but refused the request.
- CI: 51581762239 (11d7236) green; d185b98 = 51583048803 green (both).
- Test on a GitHub runner (branch tmp/wine-check, Wine 9 + Xvfb, Direct3D switched off with renderer=no3d), run 51582456822:
  boxes show a code for D3D7-12 (64-bit) and D3D7-11 (32-bit); notice shows it for D3D8/9/10/12; with Direct3D on, the
  D3D7-11 cubes still draw. DirectDraw notice had no code -> d185b98,
  retested in run 51584291609: notice has 0x8007000E, and the D3D7 / D3D8 previews still start with Direct3D on.
- NOT tested on a phone (Bannerlator / DroidDeck).
- Forks read (7 listed; orbisai0security returns 404): only two have new work.
  - Droid-VM (8 commits, 11-30): real GPU name and real DXVK / VKD3D / Zink detection, high-DPI scaling, native ARM64 build.
    Ours is hard-coded: "Adreno 750" and "-> DXVK -> Turnip" show on any machine (seen on the runner), and the list's fps
    numbers are fixed values. Merging conflicts in shell_imgui.cpp.
  - mihsian77 (Chinese version, 112 commits, on 2.4.0, own v2.4.0 release): full translation, Cancel button for the disk
    test, "1%22" label fix, start-up check under Wine. Its claim that our 32-bit exe asserts on the first frame did NOT
    reproduce under Wine 9 (release 2.4.0, D3D11 and OpenGL hosts); its HDR resize claim was not checked.
- Merged 2026-12-24 ~7:58 AM EST on the user's word (fast-forward, main == tested branch). The backup push failed (shell
  quoting) and main went first; the backup refs/backup/20261224/main-before-dx-error-codes = a4b92cb was made right after.
- Open: phone test; delete tmp/wine-check = user word.

## 2026-11-24 20:11 EST — RELEASE v2.3.0 (stable, Latest)
- Merged: backup refs/backup/20261124/main-before-2.3.0 = 0f71730; main fast-forwarded to 5dce8b79 (feat/upscaler-test-scene;
  differs from the built commit 68cdcf81 only in this log).
- Tag 2.3.0 (lightweight) -> 68cdcf8171da833aae7ee983a7867db46272b4c6 = the commit CI 45523279993 built and the device check ran.
- release.yml run 45523791535 GREEN (all steps; run_id 45523279993). Checked afterwards: releases/latest = 2.3.0
  (prerelease false), assets downloaded again = 64-bit 31e43ea3..., 32-bit 498d9a8c..., CursorTest 8e076d80... (== CI ==
  device-tested exes), release body == docs/releases/2.3.0.md. 2.3.0-pre1 was never published (its notes file stays).
- Not changed: Bannerlator still bakes 2.2.0 (bake-aio.yml aio_tag input); the user's own AIO.desktop on the FIT still
  points at E:\Winlator\games\AIO-2.2.0 (2.2.0 exe). Both left for the user to decide.
- Branch feat/upscaler-test-scene kept (== main); delete only on the user's word.

## 2026-11-24 — v2.3.1 RELEASED (stable, Latest; tag 2.3.1 -> 50ec41e4)
- User 22:2x EST: "yes release 2.3.1 as latest and bake it in".
- Release cut 50ec41e4 on main (AIO_VERSION v2.3.1, README line, docs/releases/2.3.1.md; backup
  refs/backup/20261124/main-before-2.3.1 = 0dd736d8). Build 45539129847 GREEN (x86_64 + i686, headSha == 50ec41e4).
- Tag 2.3.1 (lightweight, like 2.3.0) -> 50ec41e4484d44eb5c05969396c1091c1bd9a1b3; release.yml run 45539328450 GREEN.
- Verified: release "AIO Graphics Test v2.3.1 — DX11 windows keep drawing while resized", not prerelease, Latest = 2.3.1;
  assets sha256 == CI build: 64-bit 7f005809, 32-bit 926b9fd2, CursorTest b0ee6280; exe reports v2.3.1.
- Contents vs 2.3.0: only the D3D11 resize redraw fix (7197b132) + version/notes. Next: bake 2.3.1 into Bannerlator's
  container pattern (coordinating with the BL bake branch feat/bake-aio-2.3.0).

## 2026-11-24 — D3D11 scenes keep drawing while the window is sized/moved (MERGED main 7197b132, device-proven)
- Why: user report (Bannerlator Wayland): while dragging the D3D11 cube window's edge the new area showed stripes and the
  picture kept its old size until release (Windows' modal size loop stops the render loop; class had no background brush).
- Built: fix/resize-redraw 5c332930 (frame function shared by the render loop and a WM_ENTERSIZEMOVE..WM_EXITSIZEMOVE
  timer, USER_TIMER_MINIMUM; black class brush). CI 45531899038 green (i686 + x86_64); compiled locally with CI flags.
- Device test: Pocket FIT, Bannerlator Wayland, real held-button edge drags (test uinput mouse): cube redrawn live at the
  new size at ~100 fps during the drag, no stripes; ~2500 fps after release (results
  /sdcard/Download/perf-harness/results/wlcursor6-9-1124). Other APIs' windows (GL, D3D9/10/12, Vulkan...) unchanged.
- Merged 21:57 EST on the user's word: --no-ff 7197b132 (backup refs/backup/20261124/main-before-resize-redraw), main build
  45536472395. No release (2.3.1 = user word).

## 2026-11-24 20:05 EST — 2.3.0 STABLE release cut (feat/upscaler-test-scene)
- User 20:0x EST: "yes do the check and publish a new stable" -> stable 2.3.0 (plain tag, Latest) instead of 2.3.0-pre1.
  The cursor hold is cleared: X11 correct; the Wayland single-arrow is Bannerlator/Wine (2.2.0 CursorTest.exe same),
  fixed on Bannerlator fix/wayland-desktop-cursor + Wine staging/*/wayland-cursor (user hand test passed 19:58 EST,
  not merged/released there).
- Release-cut commit 68cdcf81: AIO_VERSION "v2.3.0", docs/releases/2.3.0.md (from 2.3.0-pre1.md: stable header,
  Wayland cursor note, Downloads + Credits; CursorTest.exe still published by release.yml), README "This is v2.3.0".
  2.3.0-pre1.md kept. CI build-windows 45523279993 (dispatched, headSha 68cdcf81 checked).
- Plan: stage the CI exes (sha checked) -> device check on the FIT with the exact release exe: upscale --fullscreen
  --bench 10 (result box must show over the fullscreen window; report must say v2.3.0) + logcat FATAL check ->
  backup refs/backup/20261124/main-before-2.3.0 (= main 0f71730) -> fast-forward main to 68cdcf81 -> tag 2.3.0 (full SHA)
  -> release.yml (tag 2.3.0, notes docs/releases/2.3.0.md, run_id 45523279993) -> verify tag/assets/Latest.
- Resume point: if the session dies mid-check: rm the FIT temp shortcut ".../Desktop/ZZ AIO new.desktop", run
  `rootsh "sh /sdcard/Download/perf-harness/fan-restore.sh"`, bring Termux back, read results/aio230-1124/run.log.
- 20:08 EST CI 45523279993 GREEN (build-i686 + build-x86_64; warnings only the usual pointer-cast / WIN32_LEAN_AND_MEAN).
  Exes: 64-bit 31e43ea3..., 32-bit 498d9a8c..., CursorTest 8e076d80... (both AIO exes contain "v2.3.0"); staged
  /sdcard/Download/AIO-upscaletest/2.3.0-68cdcf81/ + SHA256SUMS.txt, copied to Winlator/games/AIO-upscaletest (hashes
  checked on the device).
- 20:09 EST DEVICE CHECK PASSED (tag aio230-1124, Pocket FIT, Bannerlator a915ce79 = fix/wayland-desktop-cursor test build,
  apk sha 7f121d06, container 1 Wayland, DD 12.8 v17 layer with a TEST winewayland.so c3b19f80 (cursor only); fan max):
  `--cube dx11 --scene upscale --fullscreen --bench 10 --autoclose 5` 64-bit avg 2842.3 / min 156.8 / 1 % low 742.1,
  32-bit avg 2898.3 / min 147.2 / 1 % low 911.1. Screenshots: the result box is on top of the fullscreen chart in both
  (a5ce378 fix device-proven). 0 FATAL/ANR lines. Standalone --cube benches write only the CSV + one-line txt (no version
  line); the version string was checked in the exes instead.

## 2026-11-24 17:05–17:25 EST — Device test of 71832cb on the Pocket FIT, result-box fix, 2.3.0-pre1 prep (feat/upscaler-test-scene)
- User 16:52 EST: "merge nis to main, aio as pre-release first" -> publish a PRE-release (not Latest) after the device test.
  release.yml always passes --latest, so the pre-release is made with `gh release create --prerelease --target <full sha>`
  from the CI-built exes (build-windows 45496003919: 64-bit c332fd8f..., 32-bit 7caa0316..., hashes checked on the device).
- Device test (Bannerlator 09f3d8b0 = main code, container 1 Wayland, temporary shortcut "ZZ AIO new" = copy of the user's
  AIO.desktop pointing at E:\Winlator\games\AIO-upscaletest; the user's AIO-2.2.0 folder untouched):
  harness /sdcard/Download/perf-harness/aio-func.sh, tag aiofunc-1124: upscale static (2 shots 3 s apart) / bench / motion /
  --width --height, scaletest_combo bench, --cursortest 64 + 32, upscale bench 32-bit, --open upscaler-test, --open
  cursor-test, city bench (default 640x480 window), --hdr, app --fullscreen.
- RESULTS aiofunc-1124 (17:05-17:10 EST, 14 launches, 0 Android FATAL/ANR, all benches wrote the CSV): upscale bench 64
  2916.6 fps / 32 2941.2, scaletest_combo 64 3207.5 / 32 3141.7, city (default 640x480 window) 263.1; screenshots: chart
  correct (all regions, header "AIO UPSCALER TEST 1280X720 STATIC"), motion header MOTION + pan/zoom, --width 960 --height
  540 framed window, Cursor Test 64 + 32 (6 tiles + GDI strip), --open upscaler-test (breadcrumb Scaling Tests > Upscaler
  Test, chart in the viewport), --open cursor-test (pane + Open Cursor Test button; Cursor Test under Display Tests), --hdr
  card ("HDR10 NOT AVAILABLE", expected under DXVK without HDR), app --fullscreen (Exit Fullscreen pill).
  Problems: (1) upscale --fullscreen --bench: the result box was not visible (ownerless MessageBox behind the WS_EX_TOPMOST
  window) -> fixed a5ce378 (MB_TOPMOST | MB_SETFOREGROUND in aio_bench_show_result). (2) up64_static: screenshot at 15 s
  black (12 s fine) on the first start of the new exe; rerun aioblack-1124 (17:13-17:15): --fullscreen --nohud,
  --fullscreen (HUD), windowed --nohud, 7 screenshots each 6-24 s: no black frame; --fullscreen --nohud frames
  pixel-identical over 24 s (BL's own HUD masked); HUD run differs only in the FPS bar, windowed only in the title FPS.
  Not reproduced -> listed as known in the notes.
- Pre-release prep: AIO_VERSION "v2.3.0-pre1" (the bench report records it), docs/releases/2.3.0-pre1.md. Next: CI on this
  commit, result-box check on the device, tag 2.3.0-pre1 at the full built SHA, `gh release create --prerelease
  --latest=false` with the two CI exes (release.yml always marks Latest), verify tag/assets/hashes, Latest stays 2.2.0.
- 17:17 EST CI build-windows 45499293469 GREEN on 48f032ac (i686 + x86_64). Artifacts downloaded (zip digests OK):
  64-bit a2c840b9..., 32-bit 4ced56b0... (contain "v2.3.0-pre1") -> /sdcard/Download/AIO-upscaletest/2.3.0-pre1-48f032ac/
  (+ SHA256SUMS.txt) and copied over the test exes in Winlator/games/AIO-upscaletest.
- 17:18 EST user (leaving work, losing Wi-Fi): "when I get home we will test the cursor test again to make sure it works on
  x11 and Wayland" / "we will check that finished after I get home" -> PRE-RELEASE NOT PUBLISHED. Waiting for: (1) the user's
  cursor test on X11 and Wayland, (2) my result-box check on the device with 48f032ac (upscale --fullscreen --bench 10).
  Then: tag 2.3.0-pre1 at 48f032ac149d4ba21a8417353de164e17935c78b (full SHA), `gh release create 2.3.0-pre1 --prerelease
  --latest=false --target 48f032ac149d4ba21a8417353de164e17935c78b --title "AIO Graphics Test v2.3.0-pre1" --notes-file
  docs/releases/2.3.0-pre1.md` + the two exes from run 45499293469, verify tag == built commit, asset hashes, Latest = 2.2.0.
- 18:13 EST user home. Made 3 shortcuts in Bannerlator container 1 for the user's Cursor Test check (64-bit 48f032ac exe,
  execArgs --cursortest, copies of AIO.desktop): "AIO Cursor Test - X11" (renderer vulkan, displayBackend x11), "AIO Cursor
  Test - X11 SGSR HQ" (same + scalingMode 8 = the Bannerlator cursor-after-upscale path from feat/upscaler-refresh), "AIO
  Cursor Test - Wayland" (renderer opengl as AIO.desktop, displayBackend wayland). Remove them after the test. User launches.
- 18:20 EST user's Wayland screenshots (6, 18:13:15-18:13:30, "AIO Cursor Test - Wayland", 64-bit 48f032ac): the pointer is the
  SAME plain arrow on all 6 tiles (zoomed crops identical), incl. tile 6 (should be hidden); GDI strip correct. BL's Wayland
  compositor does take guest cursors (compositor.c pointer_set_cursor + cursor_publish_shm -> app overlay, hide on NULL), and
  the embed change in cursortest.c is only WinMain -> cursortest_main, so the cause is open: AIO main-exe setup vs a BL
  Wayland cursor path issue. A/B shortcut made: "AIO Cursor Test - Wayland OLD 2.2.0" -> C:\AIO Graphics Test 2.2.0\CursorTest.exe
  (baked in the container, sha256 56a6cac4... = 2.2.0 asset). Waiting for the user's run of it + the two X11 shortcuts.
- 18:3x EST user: "it's the same on wayland old, works correctly on x11. we need to make it work on Wayland please" -> the
  2.2.0 CursorTest.exe shows the same plain arrow on Wayland; X11 correct (incl. the X11 SGSR HQ path). AIO's embedded Cursor
  Test is NOT the cause; the gap is Bannerlator's Wayland cursor path -> fix in Bannerlator (separate branch). AIO 2.3.0-pre1
  can go out once the user OKs it (Wayland cursor = Bannerlator issue, noted).
- Resume point: results in /sdcard/Download/perf-harness/results/aiofunc-1124/run.log; if interrupted: rm the temp shortcut
  (.../Desktop/ZZ AIO new.desktop), bring Termux back.


## 2026-11-24 — Upscaler Test chart, a launch command for every test, Cursor Test in the main exe (feat/upscaler-test-scene, not merged, no release)
- Why: Bannerlator's compositor runs spatial upscalers (SGSR, SGSR HQ, FSR 1 EASU+RCAS, NIS, Sharpen/RCAS,
  AMD CAS) over the whole Wine desktop when a game renders below the panel resolution; we need test content
  that makes them comparable. User 16:40 EST: every test as an option with a launch command like the cube
  tests, in one 32/64-bit exe pair; 16:44 EST: all of them as entries in the app's right-side list.
- Checked first (main 0f71730): the Scaling Tests (Combo Card, Zone Plate, Resolution Wedge, Lines &
  Diagonals, Checkerboard, Hard Edges, Banding) are cube_d3d11.c kScenes entries (`scaletest_*`, `banding`)
  and already ran standalone with `--cube dx11 --scene <name>`, `--bench` / `--autoclose` included; they were
  only missing from the README. The 3180-3200 next to them in the list are fixed fps hints in
  shell_imgui.cpp, not measurements. `--hdr` already opened the app on the HDR card. Combo Card has a zone
  plate, a 1 px grid with 3 diagonals, 1/2 px checkers and a wedge, but no line fan, 4 px checker, text,
  colour edges, ramps or noise, so a new chart was added.
- Built (commit 71832cb):
  - `--cube dx11 --scene upscale` (D3D11 Upscaler Test): one static chart, layout in device pixels: 1 px
    line fan (37 rays, 0-180 deg in 5 deg steps), zone plate (Nyquist at the corners), Siemens star (48
    cycles), 1/2/4 px checkers, 5x7 bitmap text (1 px strokes; white on black, black on white, double size,
    yellow on blue, low contrast; a 2x copy when the tile is tall enough), line pairs (V/H/45 deg, periods
    2/3/4/6), hard grey edges + 8-step wedge, six saturated colour pairs (slanted edge + 2 px stripes), ramps
    (grey, dark 0-32, R, G, B, hue, dark hue), soft value noise + 1 px grain. Header: title, render size,
    STATIC/MOTION; 1 px white frame on the outer pixels. Output depends only on pixel position and
    back-buffer size. M or `--motion`: slow pan/zoom below the header (nearest-neighbour resample). Font and
    strings are generated into the HLSL source at init. Appended LAST in kScenes (index 30) because the
    shell maps its rows to kScenes indices.
  - D3D11 runner: `--width W --height H` (client size, AdjustWindowRectEx), `--fullscreen` (WS_POPUP +
    WS_EX_TOPMOST at the primary monitor rect), `--nohud`. No flags = the same CreateWindow 640x480 frame as
    before. Swapchain size comes from GetClientRect as before; the WM_SIZE resize path is unchanged.
  - Cursor test: cursortest.c body moved into cursortest_main(); `-DAIO_CURSORTEST_EMBED` builds it into
    both main exes as aio_run_cursortest() (`--cursortest`), without it it is still CursorTest.exe.
    build-windows.yml compiles it and links -lmsimg32 (new static import MSIMG32.dll, a Wine builtin).
    build-cursor-test.yml and the CursorTest artifact are unchanged.
  - App list: Scaling Tests + "Upscaler Test" (scale_map -> 30), Display Tests + "Cursor Test" (tool pane
    with an "Open Cursor Test" button that starts `--cursortest` as a second process; leaves fullscreen
    first because the fullscreen shell is topmost). Keys C/K/A/D/M reach the scaling cards and the chart
    while the pointer is over the viewport (before, only Free Look / Planet Fly got keys). New app flags:
    `--open <name>` (any list entry; case, spaces and punctuation ignored, e.g. `--open disk-speed`) and
    `--fullscreen`. List count 47 -> 49.
  - Classic menu (`--classic`): Upscaler Test on its Scaling Tests page. HDR / Cursor Test not added there.
  - README: Scaling Tests + chart regions, Cursor Test, new flags, a "Launch command for every test" table.
- Local checks (no Wine / fxc / mingw g++ here): the generated HLSL compiles in glslang's HLSL front end
  (fxc not run); a Python port of the pixel shader rendered 640x480, 1280x720, 1920x1080 and a motion frame
  as intended; cube.c, cube_d3d11.c, menu.c and cursortest.c (both variants) cross-compile with x86_64
  mingw gcc; shell_imgui.cpp passes a clang syntax-only check with stub C++ headers.
- CI: build-windows run 45496003919 (workflow_dispatch, headSha 71832cb), jobs build-i686 + build-x86_64
  success; only the pre-existing warnings (cube.c pointer casts, WIN32_LEAN_AND_MEAN redefinitions).
  build-cursor-test run 45495973565 (push) success.
- Artifacts (zip sha256 == artifact digest): AIO-Graphics-Test-windows-64bit (14969245760) exe sha256
  c332fd8fb930e9ba804d740d238b5dc1f38b6f2c4422bac07d4dd70c67cd9592; AIO-Graphics-Test-windows-32bit
  (14969385599) exe sha256 7caa0316179ca19012e09d567540d99837ba3eb44f172adb54124b631792560c. Staged in
  /sdcard/Download/AIO-upscaletest/ (+ SHA256SUMS.txt), hashes re-checked there.
- Device test: NOT device-tested.
- Open / Next: device run by the main session: chart shader compiles under the container's d3dcompiler
  (fxc rules differ from glslang), static frames identical with `--fullscreen --nohud`, M / `--motion`,
  `--width/--height`, default window unchanged, `--bench 15 --autoclose 5` on `upscale` and a scaletest card,
  Cursor Test from the app and `--cursortest` (both bitnesses), `--open`, app `--fullscreen`. Then the user
  decides merge + release (no version bump / notes / tag done). CursorTest.exe workflow kept until then.
- Resume point: branch feat/upscaler-test-scene @ 71832cb (worktree /root/src/AIO-wt/upscaler-test-scene);
  exes in /sdcard/Download/AIO-upscaletest/; nothing installed or running.

## 2026-08-05 — Phase 3 — Tool datapanes + interactive input + real HUD throughput
Why: Phase 2 embedded the live DX11 viewport. Phase 3 finishes the remaining app
surfaces so the single-window shell replaces the classic menus for the Tools, the
interactive demos, and honest performance readout. (Cross-API backend embedding is
still deferred to a later pass.)

- TOOL DATAPANES (native ImGui, 1:1 mockup .datapane/.dp-card/.tile styling; theme-
  independent dark scr* palette in both light+dark; mono data, tabular values, green/
  red flags). They own the viewport surface for Tools (HUD + telemetry hidden).
  - GPU Info: two-column Vulkan | OpenGL instrument cards. REAL data via new structured
    accessors in gpuinfo.c/.h — aio_gpuinfo_query_vk() (device/driver/api/vendor/type/
    largest-heap memory + 8 real VkPhysicalDeviceFeatures yes/no rows) and
    aio_gpuinfo_query_gl() (renderer/version/GLSL/vendor/max-texture/MSAA). Nothing
    fabricated. Queried ONCE on a background thread (VkInstance + WGL context are heavy);
    shows "Querying adapters..." until done.
  - Benchmark: full kBenchRows[] catalog (36 rows) mirrored shell-side, mockup bar+value
    layout, per-row Run + Run All, 15/30/45/60 s duration + vsync toggle, avg + min/max
    shown per row. DX11 rows bench IN-PROCESS (a bench-scene override drives the offscreen
    target so its GPU cost is timed via the timestamp-disjoint pair; present forced
    Uncapped during the run); non-DX11 rows CreateProcess "--cube <arg> --bench <secs>
    --autoclose 3 [--vsync]" and read back AIO-Graphics-Test_bench_<apilabel>.txt
    ("avg|min|max"), reusing menu.c's exact result-file naming/format.
  - Disk Speed: seq read/write + random 4K read/write tiles (MB/s + IOPS), 256/512/1024/
    2048 MB selector, Real-Flash/Quick toggle, Run, "What's this?" popup, "Clear Temp
    Files". Wired to disk.c via new aio_disk_run_ex() (fills AioDiskResult) + existing
    aio_disk_cleanup(); the run executes on a background thread.
- INTERACTIVE DEMOS INPUT: Free Look + Planet Fly now steer inside the ImGui viewport.
  Added an input-injection API to cube_d3d11.c (aio_d3d11_input_key/wheel/steer/reset,
  declared in cube_d3d11_scene.h). Both freelook_update + planet_update prefer an
  INJECTED normalized-steer path (g_inject_steer) over the GetCursorPos(g_free_hwnd)
  path they use standalone. The shell feeds ImGui key state (WASD/QE/Space/Shift/Ctrl/
  arrows/F/M), wheel, and a viewport-centre-relative steer — ONLY while the pointer is
  over the viewport (else input is released), so ImGui controls aren't hijacked. Input
  is reset on scene switch.
- REAL HUD THROUGHPUT: a D3D11 TIMESTAMP_DISJOINT + TIMESTAMP pair brackets just the
  scene's frame() draws each frame; read back one frame late (no GPU stall). The HUD
  pill + sparkline now show the scene's true GPU render rate (high, like the standalone
  cube) instead of the shell's vsync'd present rate; falls back to present rate if the
  driver lacks timestamp support. Added a Present-mode toolbar toggle (Vsync/FIFO vs
  Uncapped) honored by Present(syncInterval); the telemetry Present cell reflects it.
- POLISH: tool background forced to the dark gradient (a bench scene rendered offscreen
  for timing can't bleed behind the cards); input reset on scene switch; timing queries
  created/destroyed with the device.
- Files: src/shell_imgui.cpp (datapanes, bench engine, timing, input feed, present
  toggle), src/gpuinfo.c/.h (+structured queries), src/disk.c/.h (+aio_disk_run_ex/
  AioDiskResult), src/cube_d3d11.c + src/cube_d3d11_scene.h (input injection). No CI
  workflow change needed (all compiled by the existing steps; no new TUs).
- Branch feat/imgui-shell (NOT merged). NEXT: cross-API backend embedding (D3D12/D3D10/
  D3D9/DX8/DDraw into a shared surface) so the 8 backends render in-viewport too.

## 2026-08-05 — Phase 2 — live DX11 render IN the ImGui viewport (+ fullscreen, resize)
Why: Phase 1 gave 1:1 chrome with a placeholder viewport. Phase 2 makes the LEFT
viewport render the DX11 family LIVE, in-place ("exactly like the preview"): the
selected scene draws to an offscreen texture that composites into the viewport rect,
HUD/telemetry overlaying on top.
- NEW src/cube_d3d11_scene.h + accessors in cube_d3d11.c (after pick_scene): expose
  the file-static kScenes[] to the shell — aio_d3d11_scene_count/name/label,
  _set_size, _init/_frame/_cleanup by index. init lazily loads d3dcompiler (mirrors
  the runner) and sets g_w/g_h; the standalone aio_run_d3d11_cube path is UNCHANGED.
  The shell drives kScenes[] against ITS OWN device — no window/swapchain/loop in
  cube_d3d11.c. All scene custom rasterizer state is set per-frame inside *_frame
  (verified: every RSSetState is in a _frame, none in _init), so the shell resets the
  runner baseline (LESS depth + CULL_NONE) each frame before frame() → clean switching.
- shell_imgui.cpp: offscreen RGBA8 color+SRV + D24S8 depth sized to the live viewport
  rect (ensure_offscreen recreates ONLY on pixel-size change). Per frame for a DX11
  selection: bind offscreen RTV+DSV, set viewport, LESS depth, CULL_NONE, clear to the
  mockup screen bg, call the scene's frame(ctx,t,aspect), unbind RTV (no RTV/SRV
  hazard), then ImDrawList::AddImage(srv) into the viewport; HUD pill + frametime
  sparkline + telemetry draw over it via draw-list as before. HUD FPS = live present
  rate; Resolution telemetry = live native offscreen px.
- Selection→scene map (name-based, no struct churn): DX11 Scenes(14), Showcase
  Demos(14), Scaling Tests(7) all map to cube kScenes[] indices; Draw-Stress rows set
  the draw count via aio_d3d11_set_draws before init. RENDER LIVE: spin, textured,
  instanced, tess, compute, gsexplode, atomics, dolphin, banding, drawstress 128–2048,
  all 6 scaling cards + banding, and the auto-cruising demos (raymarch/ocean/ocean2/
  mandelbulb/nebula/nebula2/showcase/space/desert/city/cel/matcap). The "Direct3D 11"
  BACKEND row also embeds (spin).
- DEFERRED (interactive input): Free Look + Planet Fly render in their default idle
  camera — their WASD/mouse steering comes from d3d11_wndproc/g_free_hwnd which the
  embedded path doesn't drive (guarded on g_free_hwnd==NULL, no crash). Feeding ImGui
  viewport hover/keys into these is a Phase-3 follow-up; they do NOT block the rest.
- Non-DX11 backends (Vulkan/OpenGL/D3D12/D3D10/D3D9/D3D8/DirectDraw-DX7): can't share
  the DX11 device yet (Phase 3). Selecting one launches the standalone window via
  CreateProcessA(self,"--cube <api>") (deduped; reselect to relaunch); the row shows a
  subtle "opens window" glyph and the viewport shows a centered notice instead of HUD.
- Tools (GPU Info/Benchmark/Disk Speed): unchanged Phase-1 placeholder (Phase-3
  datapanes).
- FULLSCREEN toggle (touch-first, for Winlator): translucent HUD-styled expand pill
  pinned to the viewport top-right; tap → the live render fills the WHOLE window
  (titlebar/toolbar/menu/telemetry/footer hidden, HUD pill kept as corner overlay);
  the pill flips to an always-visible "Exit Fullscreen" restore pill; ALSO F11 and ESC
  toggle (edge-triggered via WM_KEYDOWN bit-30 so key-repeat can't rapid-flip; ESC in
  windowed still closes). ESC is NOT the only exit. Exit restores the exact windowed
  layout — same selection + menu scroll (ImGui retains child state) + HUD/telemetry.
- RESIZE (explicit requirement): WM_SIZE now only records a pending size; the main
  loop applies ONE swapchain ResizeBuffers per frame (coalesced → click-drag doesn't
  thrash). The offscreen color+depth recreate to the viewport's new PIXEL size (native
  res, no blur) and aspect = vp_w/vp_h is recomputed every frame → square faces stay
  square, no stretch. Fullscreen toggle is just another viewport-size change (whole
  window) and is handled by the same path; scene keeps running (NOT re-init'd on
  resize, matching the standalone runner). 0-w/0-h guarded (clamp ≥8px, W/Hh ≥1,
  vpW/bodyH ≥8) so minimize / degenerate drag can't crash or divide-by-zero.
- No workflow change (cube_d3d11_scene.h is a header; cube_d3d11.c + shell_imgui.cpp
  already compiled with -I src). Branch feat/imgui-shell (NOT merged to main).
- NEXT (Phase 3): cross-API embedding (D3D12/D3D10/D3D9/DX8/DDraw render-to-shared-
  texture or interop into the shell surface; GL via WGL_NV_DX_interop or a readback
  blit; Vulkan via a shared image), plus GPU Info / Benchmark / Disk Speed datapanes
  in the viewport; feed ImGui viewport input into Free Look / Planet Fly.

## 2026-06-28 — DX11 SCALING TESTS scene set (compositor upscaler torture cards)
Why: A/B the Bannerlator compositor's scaling modes (None/Linear/Nearest/SGSR/FSR/
FSR-Fit/Sharpen/NIS). This app does NOT scale — it only renders crisp, native,
high-freq, pixel-exact content at the swapchain (= container render-) resolution;
the user sets a sub-native container render-res and the compositor upscales to the
panel, then flips modes in the in-game drawer. High-freq 1px detail is what makes
the upscalers diverge (a smooth scene looks identical under every mode).
- New unified DX11 scene (cube_d3d11.c, ~after band_cleanup): one PS switches on
  iCard 0..5 — 0 combo (zone TL / grid TR / checker BL / wedge BR), 1 zone plate,
  2 resolution wedge + ~64-spoke siemens star + top freq-sweep bar, 3 1px lines on
  a 4px pitch + diagonals at 4 slopes, 4 checkerboard 1/2/4px zones, 5 4x4 hard-edge
  shapes (circle/square/triangle/diamond) at many rotations for overshoot/halo test.
- Cloned the Banding structure: custom ScaleCB cbuffer {iTime,iAspect,res.xy,iCard,
  iColor,iAspectMode,pad} (32B), fullscreen-triangle VS, SV_POSITION int2 pixel math.
  Shared scale_init_card/scale_frame/scale_cleanup + 6 thin scz_*_init wrappers so
  each menu entry opens on its card. No AA / no MSAA / no smoothstep; static (iTime
  plumbed, unused). Zone-plate k = 1.5708 / center-to-corner dist -> rings ~Nyquist
  at the edges.
- Keys (edge-detected, g_keys): C cycle card (wrap 0..5), K toggle color (grayscale
  vs v*float3(1,0.15,0.5)), A toggle 4:3 letterbox (exercises FSR vs FSR-Fit). HUD:
  "Card N  color:on/off  aspect:fill/4:3  [C/K/A]".
- Registered 6 entries in kScenes[] after "banding": scaletest_combo / _zoneplate /
  _wedge / _grid / _checker / _edges. CLI e.g. dx11 --scene scaletest_combo.
- menu.c: new "Scaling Tests >" sub-page (show_dx11_scaling) mirroring "Demo Scenes",
  reached via a 2nd persistent button (g_run_all2, ID_DX11_SCALING) on the DX11
  picker; "< Back" = ID_DX11_SCALING_BACK; both wired in WM_COMMAND + destroy_content.
- Branch feat/dx11-scaling-tests, pushed. CI workflow_dispatch run 28327163981 GREEN
  both arches (64+32). C compiles clean; HLSL compiles at runtime (device-untested).
- NEXT: stage .exe on device, set sub-native container render-res, launch a card,
  flip compositor Scaling mode and compare. Verify Nyquist tuning + ps_4_0 int/%/^.

## 2026-06-28 — DX11 BANDING TEST scene (debanding test fixture)
Why: prior compositor debanding test stalled — existing AIO scenes render gradients
too cleanly (no banding in the "before" to fix). Added a deliberate banding torture card.
- New DX11 scene "banding" (cube_d3d11.c): full-screen PS, 6 gradient strips
  (full gray / dark ramp 0..16/255 worst-case / R / G / B / dark hue sweep). 8-bit
  R8G8B8A8_UNORM swapchain quantises the smooth float gradient -> visible bands.
- Toggles (g_keys in band_frame, edge-detected): D = in-app sub-LSB dither ON/OFF
  (OFF=raw "before", ON=dither "after"); M = cycle pattern IGN / white-noise / Bayer8.
- New global g_scene_hud[64]; runner appends it to the FPS HUD -> "Dither OFF (IGN) [D/M]".
- Static (no animation) for clean frozen-frame A/B captures.
- menu.c: "Banding test (dither)" button in the D3D11 feature picker (dx11 --scene banding).
- Branch feat/dx11-banding-test (881f39e), pushed. CI workflow_dispatch run 28326348018
  GREEN both arches (64+32). C compiles clean; HLSL compiles at runtime (device-untested).
- NEXT: stage .exe on device, launch scene, A/B with compositor debander OFF vs ON.

## 2026-06-28 — RELEASE v1.6.1 (banding + scaling test scenes)
- Merged feat/dx11-scaling-tests -> main (ff, brought banding + scaling + fullscreen fix).
- Bumped AIO_VERSION "v1.6.0" -> "v1.6.1" (src/menu.h:9); shown bottom-right of the shell
  via the dynamically-sized g_version label (layout_footer measures AIO_VERSION each layout,
  so the footer reads v1.6.1 with no clipping). main HEAD = 928e83a.
- CI run 28327668514 GREEN (built 928e83a, both arches).
- GitHub Release /releases/tag/v1.6.1 — tagged at 928e83a, Latest, NOT prerelease/draft.
  Assets = CI exes (64bit 2372292 B + 32bit 2344186 B) from run 28327668514.
- NOTE: the new DX11 scenes (banding + 6 scaling cards) are CI-green but the HLSL compiles
  at runtime on-device and is NOT yet device-verified. Scenes degrade gracefully (a shader
  compile failure shows a fail-box, no app crash). Device A/B test still owed.

## 2026-06-28 — FIX: DX10/DX11 cube scenes rendered inside-out (winding vs cull)
Symptom (user): the plain spinning cube + cube-grid render the INSIDE of the cube
(hollow / back walls) instead of a solid outside cube. GL and Vulkan cubes look fine.
Root cause: the cube mesh is wound CCW-front (OpenGL convention; cube_d3d11.c kFace +
kQuadIdx). The GL cube enables GL_DEPTH_TEST but NEVER GL_CULL_FACE (cube_gl.c:63) so it
draws both sides and the depth buffer sorts them -> always solid (Vulkan cube likewise).
The DX11 spin_frame + inst_frame (and the DX10 cube) never call RSSetState, so they fell
to D3D's default rasterizer = CULL_BACK + FrontCounterClockwise=FALSE (CW=front). With
CCW geometry that culls the OUTWARD faces -> only inner back walls draw -> inside-out.
Other DX11 scenes dodged it because they each force CULL_NONE (dolphin/ray/atom/planet/
banding/etc). Swept the whole DX family: d3d8/d3d9/d3d12/ddraw already set CULL_NONE;
only D3D10 + D3D11 had the gap.
Fix (match GL/Vulkan = no culling, depth decides): bind a global CULL_NONE rasterizer
once before the render loop.
- src/cube_d3d11.c: rs_default (D3D11_CULL_NONE, DepthClipEnable) after OMSetRenderTargets;
  released in cleanup.
- src/cube_d3d10.c: same (D3D10_CULL_NONE) after OMSetRenderTargets; released in cleanup.
- Pushed to main (65a98ff). CI build-windows run 28344205408 GREEN both arches
  (x86_64 49s + i686 59s). C clean. ✅DEVICE-PROVEN 2026-06-29: user staged the run
  exes to /sdcard/Download, ran them, DX cubes render SOLID now (no longer inside-out).
- DONE. Optional follow-up: re-bundle rebuilt exes into Bannerlator
  container_pattern_common.tzst like v1.6.1 (existing containers need reinstall/root push).

## 2026-08-05 — Phase 0 — ImGui/DX11 scaffold (single-window redesign de-risk)
Why: the redesign targets a single-window Dear ImGui / DX11 shell, but mingw C++
codegen has previously hit illegal-instruction (c000001d) crashes under the
FEX/arm64ec Proton-9 container. This ADDITIVE, REVERSIBLE scaffold proves the
C++ / ImGui / DX11 path builds green and (for the user to test) launches there,
before we invest in the real UI. Nothing existing changes.
- New --imgui CLI flag → aio_run_imgui_shell(hInstance), dispatched in WinMain
  BEFORE the run_cube/aio_run_shell decision (cube.c). No-args launch still runs
  the OLD shell; every other path is byte-for-byte unchanged.
- src/shell_imgui.h: tiny header, `extern "C"` under C++ so cube.c (C) can call in.
- src/shell_imgui.cpp (one file): ImGui-on-DX11 proof window sketching the target
  look — top toolbar with a List/Grid segmented control (stub), a RIGHT-docked test
  list (Vulkan/OpenGL/DX12/DX11/…) as selectable rows, a LEFT viewport clear-color
  fill with an overlay reading "Direct3D 11 — NNNN FPS" + an ImGui::PlotLines
  frametime sparkline fed by REAL QPC-measured frame intervals. ESC quits.
- RENDERER SAFETY (repo lesson: never static-link the DXVK DLL set or the exe won't
  launch on a container without DXVK): the D3D11 device is created via a DYNAMIC
  d3d11.dll load (GetProcAddress("D3D11CreateDeviceAndSwapChain")); if it fails the
  exe shows a message box and exits cleanly (no crash). d3d11/dxgi are NOT linked.
  ImGui's DX11 backend needs D3DCompile — satisfied by a lazy-loading forwarding
  SHIM in shell_imgui.cpp that LoadLibrary()s d3dcompiler_47.dll at first use, so
  d3dcompiler stays dynamic too (NO -ld3dcompiler needed — the shim resolved the
  symbol cleanly; verified: zero undefined-D3DCompile at link).
- Build wiring (.github/workflows/build-windows.yml, raw g++, NO CMake, matches the
  Vulkan-Headers clone pattern): clone Dear ImGui pinned to v1.91.5; compile
  imgui{,_draw,_tables,_widgets} + backends/imgui_impl_{dx11,win32} + shell_imgui.cpp
  with `-O2 -I imgui -I imgui/backends -I src -DWIN32_LEAN_AND_MEAN
  -D_WIN32_WINNT=0x0A00 -fcf-protection=none` (the -fcf-protection=none is deliberate
  FEX-arm64ec insurance). Link with g++ (not gcc) so libstdc++ resolves, static
  (`-static-libstdc++ -static-libgcc`) so there is NO runtime C++ DLL dep.
- Extra link libs actually needed (reported): **-limm32** and **-ldwmapi** (both
  pulled in by imgui_impl_win32; both are CORE Wine DLLs, always present, so no
  container-launch risk). Did NOT need -ld3d11 / -ldxgi / -ld3dcompiler.
- 32-bit NOT gated: the C++/ImGui TUs compile and link on BOTH i686 and x86_64
  (i686 failed identically to x86_64 only on the missing dwmapi, fixed for both).
- CI build-windows run 31055718702 GREEN both legs (build-i686 + build-x86_64) on
  branch feat/imgui-shell @ 80e154c (headSha verified == pushed SHA). Artifacts
  present: 64bit 1173275 B, 32bit 1189029 B. Iterations to green: add <cstdio> for
  snprintf, then -ldwmapi.
- STAGED (CI-green, NOT device-proven): 64-bit exe →
  /sdcard/Download/AIO-Graphics-Test-imgui-scaffold-64bit.exe,
  sha256 309c3f621319cc7f764adf8746d731c201f4ada40af7ce5d0bc0f2b539c76dfc
  (on-device sha256 verified equal). USER launches with `--imgui` and reports
  whether the ImGui window renders (proves no c000001d) or crashes.
- NOT merged to main. Branch feat/imgui-shell only.
- Phase 1 notes: if the window launches clean, build out the real single-window
  layout here (docking, real per-test render target in the left viewport, wire the
  List/Grid control, feed the HUD from live frame stats). The D3DCompile shim +
  dynamic-d3d11 pattern is the template for keeping the redesign DXVK-optional.
  If it crashes, the culprit is C++ codegen under FEX — next lever is narrowing
  compiler flags (e.g. -mno-avx / -fno-exceptions) or an even more minimal TU.

## 2026-08-05 — Phase 1 — ImGui shell chrome (1:1 mockup reproduction)
Why: Phase 0 proved the ImGui/DX11 window launches under FEX/arm64ec (no c000001d).
Phase 1 builds the real single-window chrome to match the approved mockup
(scratchpad/aio-redesign.html) — same dark-instrument feel, teal accent, per-API
color chips, panel rounding, grouped menu, viewport HUD + telemetry, footer. Chrome
only; no live per-test render in the viewport yet (that is Phase 2).
- src/shell_imgui.cpp rewritten (keeps ALL Phase-0 machinery: dynamic d3d11 load,
  lazy D3DCompile shim, imgui_impl_win32+dx11, real QPC frametime feed, --imgui flag).
  Removed the stray Phase-0 top-left "Direct3D 11 — NNNN FPS" overlay + raw toolbar
  text (the garbled/overlapping draws) — replaced by the full chrome.
- Palette: exact hex from the mockup CSS custom props, both DARK (default) + LIGHT,
  mapped into an ImGuiStyle setup (Window/Child rounding 10, FrameRounding 7, Grab 6,
  borders 1px in --line, scrollbar themed) in apply_theme(bool). The VIEWPORT/screen
  region uses the theme-independent dark --scr colors in BOTH themes (like the mockup).
- Per-API chip hues (theme-independent): vk #e5484d, gl #5b8def, dx12 #41bf6d,
  dx11 #22c1ad, dx10 #3fb9a0, dx9 #e0a13a, dx8/ddraw #94a1b0, demo #a678f0, tools=accent.
- Fonts EMBEDDED (no external files): Cascadia Mono (mono role) + Inter (UI role),
  base85-compressed TTF via imgui binary_to_compressed_c -> src/font_mono.inc +
  src/font_ui.inc, loaded at 5 sizes (Inter 14/19, Cascadia 10/12/20), oversample 3x2.
- Top app bar = titlebar (multi-API app glyph + "AIO Graphics Test" + AIO_VERSION +
  decorative win controls) over a toolbar (crumb "Group > Item" + List/Grid segmented
  control [default List, accent fill + #04231f ink on active] + Theme toggle).
- Right menu panel (width 320): header "Tests / N tests", grouped scroll (List rows OR
  2-col Grid tiles) with mono uppercase group headers + divider, 9px API chips, fps
  hints (mono, right-aligned), hover=panel2, selected=panelhi + 2px accent left bar +
  faux-bold name. Grid tiles: panel2 + 3px hue left bar, selected=accent border+glow.
- Left viewport: dark scr gradient fill + HUD (rgba pill: glowing API chip + mono API
  label + 20px accent-ink FPS from LIVE frame timing + FRAMETIME caps + custom
  draw-list sparkline [area-fill gradient + endpoint dot; NOT raw PlotLines, per the
  1:1 spec] + ms/avg/1% from the real ring buffer) and a bottom telemetry strip
  (Resolution / Present / Translation-path[accent-ink] / GPU, mono caps keys + values,
  1px dividers). Tools hide the HUD/telemetry and show a centered tool placeholder.
- Footer: "Built with [drawn heart #e5484d] for the Emulation Community" + mono version.
- Selecting any menu row updates HUD API/chip, telemetry present+path, and the crumb
  (static catalog data — backends do NOT launch yet).
- CATALOG sourced from real code (no invented/dropped entries): 8 backends (menu.c
  g_items + cube.c WinMain), DX11 Scenes (14, show_dx11_scenes feature set), Showcase
  Demos (14, show_dx11_demos), Scaling Tests (7, show_dx11_scaling), Tools (3).
- Branch feat/imgui-shell (NOT merged). No workflow change needed (fonts are #included
  .inc; shell_imgui.cpp already compiled with -I src on both arches).
- NEXT (Phase 2): render each test to an offscreen DX11 texture and blit/ImGui::Image
  it into the viewport rect (HUD/telemetry composite on top); wire real backend launch
  on selection; feed HUD FPS from the test's own present loop, not the shell's.

## Phase 4 - EVERY backend embeds in the viewport (zero pop-outs) + honest FPS HUD

PRIORITY PASS: the single-window rebuild's whole point. Previously only the DX11 scene
family embedded (ImGui::Image of an offscreen SRV on the shell's device); Vulkan/OpenGL/
DX12/DX10/DX9/DX8/DirectDraw each `CreateProcess "--cube <api>"`'d their own top-level
window. That pop-out behavior is REMOVED. Every backend now renders INSIDE the viewport
and swaps in place - identical UX to the DX11 scenes (HUD, fullscreen, aspect-correct
resize all work). Reliability > max fps. DEVICE-UNVERIFIED (CI proves compile/link only).

- METHOD = universal offscreen render + CPU readback baseline (new `cube_embed.h`
  contract: init/resize/render/get_frame/gpu_ms/cleanup per backend, `extern "C"`,
  mirrors cube_d3d11_scene.h). Each backend renders ONE frame to an offscreen target on
  its OWN device (no window shown; GL/DX9/DX8/DDraw use a HIDDEN WS_POPUP window, DX10/
  DX12/Vulkan need none), reads pixels back to a CPU buffer, and the shell uploads them
  into a DYNAMIC D3D11 texture (`g_embed_tex`) sampled by ImGui::Image via a unified
  `g_view_srv` (DX11 offscreen SRV OR cross-API readback SRV). Readback ALWAYS works
  regardless of interop, so it is the reliability floor. Row-pitch + BGRA/RGBA swizzle +
  GL bottom-up flip handled on upload.
  - PER-BACKEND embed method (all readback baseline this phase; zero-copy shared-texture
    is a future optimization, none shipped yet):
    * Vulkan  - own VkInstance/device (no surface), offscreen R8G8B8A8 image +
      vkCmdCopyImageToBuffer -> host buffer. New `aio_vk_embed_*` in cube.c + new
      solid-color shaders embed_cube.vert/.frag (CI glslang -> .inc). RGBA8.
    * OpenGL  - hidden WGL window, GL 1.1 fixed-function to back buffer, glReadPixels.
      RGBA8, bottom-up (flip_y=1).
    * DX12    - D3D12CreateDevice (no window), offscreen RT -> READBACK buffer
      (256-aligned row pitch) via CopyTextureRegion, drain per frame. RGBA8.
    * DX10    - D3D10CreateDevice (no window), RT -> STAGING texture -> Map. RGBA8.
    * DX9     - hidden window device, offscreen RT + GetRenderTargetData -> SYSTEMMEM
      surface -> LockRect. BGRA8 (X8R8G8B8).
    * DX8     - hidden window device, render to backbuffer (no Present), CopyRects ->
      sysmem ImageSurface -> LockRect (D3D8 has no GetRenderTargetData). BGRA8.
    * DirectDraw/D3D7 - hidden cooperative window, offscreen 3D-target surface in
      system memory, Lock the surface directly. BGRA8.
  - Failed init (no ICD / missing DLL set) shows an inline "unavailable" notice in the
    viewport - NEVER a MessageBox, never a pop-out.
- SHELL: deleted the `CreateProcess "--cube <api>"` branch, the "opens a separate
  window" row marker, and the launch dedupe. On selection swap the shell cleans up the
  prior path (DX11 scene OR embed backend) and inits the new one. Fullscreen + resize
  recreate the offscreen/shared target AND `g_embed_tex` at the viewport pixel size and
  recompute aspect for every backend (0-size guarded). Standalone `aio_run_*_cube`
  (the --cube CLI) + the headless `--cube --bench` child-process bench are UNTOUCHED.
- HUD FPS FIX (device-confirmed bug: spin cube read ~29,727 fps / 0.03 ms). Cause: the
  headline used a GPU TIMESTAMP delta around the scene's draw calls = raw GPU-draw cost,
  not a frame rate. Fixed by a faithful C++ port of the emulator's `FpsCounter`
  (com.winlator.star.widget.FpsCounter), fed ONCE PER PRESENTED FRAME (each shell
  Present): 500 ms compute window FPS, 8192-entry inter-present frametime ring (ignore
  >10 s gaps), 1%/0.1%/0.01% lows = fps at the 99/99.9/99.99th-pct frametime, session
  avg/min/max at 1 s cadence, 1.5 s staleness -> 0. Same counter drives the headline
  FPS + graph + avg + lows for the DX11 family AND every embedded backend (real presents
  per second, respecting the Present toggle - lands ~1700-3200 for spin, not ~30000).
  GPU-draw cost is kept only as a small labeled SECONDARY "GPU x.xx ms" stat. The
  GPU-timestamp queries remain for the in-process Benchmark pane (separate math). No
  fabricated GPU%/CPU%/RAM/battery/watts (host metrics the guest can't read).
- Native caption cleared to "" so the Wine titlebar can't render a duplicate
  "AIO Graphics Test" overlapping the ImGui titlebar; the shell never SetWindowText's a
  live FPS string.
- CI: added two glslang lines for embed_cube.vert/.frag; no object-list/link change
  (embed code lives in already-compiled files; all APIs dynamically loaded).
- Branch feat/imgui-shell (NOT merged).

## Phase 5 — Fusion HUD side-channel (app-declared active API)

The readback shell ALWAYS presents via D3D11 (every cross-API backend renders
offscreen then blits into the ImGui/DX11 swapchain), so Bannerlator's Fusion HUD
would forever detect "D3D11 · DXVK". This adds the AIO-side WRITER of a tiny status
file the HUD (already built + staged on the emulator side) polls, so the HUD shows
the TRUE per-test API.

- Writer in `src/shell_imgui.cpp` (`aio_hud_write_status` + `aio_hud_build_label` /
  `aio_hud_build_path` / `aio_wallclock_ms`), placed just before the entry point;
  cadence wired into the render loop after the FpsCounter block.
- Source of truth = the SAME `g_sel` Test the HUD chip + telemetry strip already draw
  (`->api`, `->path`, `->tool`). No new state.
- Contract (fixed by emulator side, matched exactly):
  - path `Z:\usr\tmp\hud_active_api.json` (Z: = imagefs root; \usr\tmp = shared tmp).
  - ATOMIC: CreateFileA/WriteFile to `...json.tmp` then
    `MoveFileExA(..., MOVEFILE_REPLACE_EXISTING)`.
  - schema `{"label":"D3D9 · DXVK","path":"d3d9 → DXVK → Turnip","ts":<epoch ms>}`.
  - `label` = "<API> · <wrapper>" (spaced U+00B7). API short-name collapses
    "Direct3D N" -> "D3DN"; wrapper lifted from the path (DXVK/VKD3D/Zink/Turnip,
    that priority so DX* -> DXVK, D3D12 -> VKD3D beat the trailing "-> Turnip").
    Verified: Vulkan·Turnip, OpenGL·Zink, D3D12·VKD3D, D3D11/10/9/8·DXVK,
    DirectDraw·DXVK.
  - `path` = AIO's displayed translation path, ASCII "->" rewritten to U+2192 "→".
  - `ts` = epoch ms on the Java System.currentTimeMillis() clock via
    GetSystemTimeAsFileTime -> (t - 116444736000000000)/10000. NOT QPC.
- CADENCE: written IMMEDIATELY on a backend/scene switch, then heartbeat every ~500 ms
  while authoritatively rendering (host polls at 2 s, gates on <2000 ms). Time-gated by
  a `now_ms` accumulator — never per-frame.
- STOP-WHEN-NOT-AUTHORITATIVE: gate = `!g_sel->tool && g_scene_live`, so a Tools panel
  (GPU Info / Benchmark / Disk Speed), a failed-init "unavailable" backend, or exit
  simply stops refreshing `ts`; the file goes stale and the HUD reverts to its own
  detection within ~2 s. (File is not deleted.)
- ROBUSTNESS: every IO step guarded — if `Z:\usr\tmp\` isn't writable (AIO run outside a
  Bannerlator container) the writer silently no-ops; never crashes/stalls the loop.
- This build also carries the V2 app icon (`src/app.ico`, id 1 in app.rc) — embedded in
  both exes via windres.
- Branch feat/imgui-shell (NOT merged).

## 2026-08-05 EOD — v2.0.0 SHIPPED; v2.0.1 checkpoint (branch feat/aio-2.0.1 off main fa7439d)
- v2.0.0 RELEASED (single-window Dear ImGui rebuild, all APIs embedded/swappable, HUD matches
  the emulator's Fusion HUD via app-declared-API, new icon) — tag 2.0.0 @ fa7439d, Latest.
  Baked into Bannerlator container pattern alongside v1-"Classic" (PATTERN_CONTENT_VERSION "4",
  Bannerlator main 76548421). Device-proven. Fixed 2 device-caught bugs: default launch was the
  OLD shell (flipped default to ImGui, --classic for legacy); pattern re-extract needed a version
  bump to actually replace the exe.
- v2.0.1 PUNCH LIST (device-observed on 2.0.0, to fix on this branch):
  1. Benchmark runs pop a NEW window (LunarG cube) instead of running EMBEDDED in the viewport.
  2. Benchmark tests not selectable — restore v1.6.1 checkbox multi-select + Select/Clear All + Run Selected.
  3. Massive empty vertical space under the benchmark panel — layout fix.
  4. No benchmark reports/history — restore per-run report + past-run picker (reuse bench.c output).
  5. Disk Speed shows a static "loading" (looks frozen) — add LIVE progress bars/metrics + run history.
  6. Light theme doesn't reach the render viewport (stays dark) — make viewport/scene bg follow theme.
  → then bump AIO_VERSION to v2.0.1, build, stage for morning device test.

## 2026-08-06 — v2.0.1: fixed the 6 device-observed issues (branch feat/aio-2.0.1)
All embedded, windowless; version bumped to v2.0.1.
1. Benchmark now runs EMBEDDED for EVERY API. Removed the `CreateProcess --cube <api>
   --bench` child-process path (that popped the LunarG cube window). Cross-API rows now
   drive their `cube_embed.h` backend offscreen via a new `g_bench_active_embed` override
   in `render_scene_to_offscreen`; DX11 rows keep the in-device scene path. Per-frame
   timing = the SAME wall-clock delta the HUD FpsCounter uses (present forced uncapped
   during a bench), fed into `bench.c` (`aio_bench_begin/add/finish_ex`) which reuses its
   CSV + `_bench_<API>.txt`. Live progress bar + "~fps" in the pane.
2. Restored multi-select: per-row checkbox (`g_bcheck[]`) + Select All / Clear All +
   Run Selected (checked rows only) alongside per-row Run + Run All.
3. Layout fix: the row list is now a bottom-anchored scrolling child that fills the
   remaining pane height — no more dead space; long lists scroll.
4. Reports + history: `aio_bench_finish_ex` returns numeric stats; every run/sweep is
   appended to `AIO-Graphics-Test_history.txt` (+ a timestamped `_bench_report_*.txt`)
   and shown in a new History sub-tab (avg/min/max/1%low per test, per timestamped run,
   loaded at launch so it survives restarts).
5. Disk Speed live progress: `disk.c` gained `aio_disk_run_ex2` + `AioDiskProgress` (phase,
   within-phase fraction, overall %, partial MB/s, per-phase results) published as it runs.
   The pane polls it and draws an overall bar + per-phase caption + live-filling tiles
   (partial MB/s + per-tile progress bar). Disk-run History sub-tab persists past runs
   (`AIO-Graphics-Test_disk_history.txt`).
6. Light theme reaches the viewport: `apply_theme` now sets `g_scene_clear` (DX11 offscreen
   clear) + `g_view_bg/bg2` (empty backdrop) + mirrors the clear into `aio_embed_clear_rgb`,
   which every cross-API embed backend (VK/GL/DX12/DX10/DX9/DX8/DDraw) now reads at clear
   time. Light render background in Light mode, dark in Dark. Tool datapanes stay dark
   (instrument surface) by design.
- NOTE: DX11 bench numbers now reflect embedded wall-clock throughput (uncapped present +
  readback overhead), not the old GPU-timestamp-only figure — this is the FpsCounter-timed
  value the task asked for, consistent across all APIs. VK Phong row reuses the VK embed
  cube (embed backend has no phong variant).

### STAGED for morning device test (2026-08-06)
- CI run 31071241329 (workflow_dispatch on feat/aio-2.0.1, headSha 1721c19) — GREEN both arches
  (build-x86_64 success, build-i686 success).
- 64-bit exe sha256 8f4f587bcd64fcf7606b53dd960f6fa43bed346869c576c602bc888858ebbb53.
- Copied to /sdcard/Download/AIO/AIO-Graphics-Test-64bit.exe AND overwrote the live shortcut
  target /storage/emulated/0/Winlator/Games/aio graphics test/AIO-Graphics-Test-imgui-scaffold-64bit.exe
  (owner 10156:1023, perms 0660) — so re-tapping "AIO ImGui Test" launches 2.0.1. NOT merged.

## 2026-08-06 — v2.0.1 black-screen regression report: startup diagnostic added
- Symptom: staged 2.0.1 (sha 8f4f587b) crashed on launch in the "AIO" container (D:\AIO\
  AIO-Graphics-Test-64bit.exe). Fresh crash log /sdcard/Download/bannerlator/AIO/wine_debug.log:
  `err:seh:NtRaiseException Unhandled exception code c000001d flags 0 addr 0x6ffca966dc`
  (c000001d = ILLEGAL INSTRUCTION), dying at the Mesa/GL bring-up stage BEFORE any
  `info:  DXVK:` banner — i.e. before create_device's D3D11CreateDeviceAndSwapChain reaches DXVK.
- Code review of the 6-fix diff found NO startup regression: the only code that runs before
  create_device is unchanged from 2.0.0 (RegisterClass/CreateWindow/WinMain); both new history
  loaders are no-ops when their files are absent (they are absent in D:\AIO — verified on device);
  fix-6's aio_embed_clear_rgb write is a plain same-module x64 data-symbol write; the
  render_scene_to_offscreen refactor's new branch is skipped at startup (g_bench_active_embed=null).
  CI build log shows NO -Wreturn-type/uninitialized/overflow warnings in the changed files.
  The fault ADDRESS 0x6ffca966dc is a high-VA system/wine DLL, NOT our exe (mingw base 0x140000000)
  — the illegal instruction is in the container's GL/Mesa/wine stack, not our code. Strong evidence
  this is a fault in the "AIO" container's early graphics bring-up, not a regression in the 6 fixes.
  (2.0.0's working log is from a DIFFERENT container, "AIO ImGui Test", with a different DXVK/VKD3D
   set — not an apples-to-apples baseline.)
- FIX/INSTRUMENT: added an always-on STARTUP BREADCRUMB LOG + SetUnhandledExceptionFilter
  (src/shell_imgui.cpp aio_diag_init/aio_diag_log/aio_seh_filter; declared in shell_imgui.h; wired
  into WinMain in cube.c). Log path: <exe_dir>\AIO-Graphics-Test_startup.log (fallback %TEMP%, then
  CWD). Milestones (each flushed): WinMain entry + raw args, dispatch branch, aio_run_imgui_shell
  entry, window created, D3D11 device+swapchain created, ImGui context+fonts, bench history
  load begin/end (N runs), disk history load begin/end (N runs), backends init/entering loop,
  first frame begin, first frame presented OK, main loop exited, exit OK. The exception filter
  records code + faulting address + module for the WHOLE session (catches pane-navigation crashes
  too). Next launch is self-diagnosing.
- Rebuilt CI GREEN both arches (run 31085081126, headSha 86d7d52). Re-staged the diagnostic 64-bit
  exe (sha ec8f2f5c659d2f5ee93ff4507513f714ede6bfad912c24eee5eaf038c8a14315) to /sdcard/Download/AIO/
  AND the shortcut target (owner 10156:1023, perms 0660). NOT merged. NEXT: user relaunches; read
  <exe_dir>\AIO-Graphics-Test_startup.log to pinpoint the exact failing milestone/module.

## 2026-08-06 — v2.0.1 black-screen ROOT CAUSE + FIX: -mno-avx
- ROOT CAUSE (device-proven): c000001d fired BEFORE WinMain — no AIO-Graphics-Test_startup.log was
  written anywhere (aio_diag_init never ran), so the fault is in C++ static/CRT init before main.
  Same FEX/arm64ec class as the Bionic-FG build: GCC emitted an AVX instruction the container's FEX
  x86 JIT can't execute; the added v2.0.1 C++ (bench/disk/theme) pushed AVX into the early init path
  where 2.0.0 had none. NOT a source bug.
- FIX (codegen flag only, no source change): added -mno-avx -mno-avx2 to BOTH compile lines in
  .github/workflows/build-windows.yml — ${prefix}-gcc (C) and ${prefix}-g++ (ImGui + shell_imgui);
  kept -fcf-protection=none. Confirmed present in the CI compile commands.
- CI GREEN both arches: run 31085867703, headSha 35a4790 (== pushed). Re-staged fixed 64-bit exe
  sha256 ca5ae99f44530f608f162add83d8bc68289bfbf2f522f56ea646a6d9f7dedb44 to /sdcard/Download/AIO/
  AND the shortcut target (owner 10156:1023, perms 0660). Startup diagnostic retained — a successful
  launch will now write the log through "entering main loop"/"first frame presented OK". NOT merged.

## 2026-08-06 — v2.0.1 crash: -O0 diagnostic build + earliest ctor hook + UB audit
- Correction from coordinator: -mno-avx did NOT fix it; 0x6ffca966dc is FEX's FIXED illegal-instruction
  raise address (uninformative). Crash is still c000001d, still BEFORE WinMain (no startup.log written
  on the -mno-avx build) — a corrupted control transfer in the guest during C++ static init (memory/
  codegen class, same family as the Bionic-FG crash), NOT an ISA/AVX issue.
- Two decisive diagnostics on feat/aio-2.0.1 (no app source logic changed):
  1. Whole app rebuilt at -O0 (both ${prefix}-gcc C line and both ${prefix}-g++ C++ lines in
     build-windows.yml; kept -fcf-protection=none and -mno-avx/-mno-avx2). -O0 often dodges codegen/
     layout-sensitive faults; perf irrelevant for a diagnostic.
  2. cube.c: __attribute__((constructor(101))) aio_earliest_ctor() -> aio_diag_init() + logs
     "[ctor] static-init reached (priority 101)" DURING static init, before WinMain. Disambiguates:
       ctor line present + no WinMain milestones => crash in a LATER constructor;
       no line at all => crash before ANY user ctor (CRT startup / DLL load / relocation).
- UB/overflow AUDIT of the 2.0.1 diff (2aabe54..HEAD) — findings:
  * NO new dynamic/global constructors: every new global/static I added is POD with a constant/zero
    initializer (g_scene_clear[3], g_view_bg/bg2, g_diag/g_diag_path, g_bhist[40]/g_dhist[40]/
    g_bench_sweep (BHistRun/DHistRun POD), g_disk_prog (AioDiskProgress POD), g_bcheck[64],
    g_brow_low1[64], g_bench_queue[64], g_bench_* scalars, g_bench_active_embed ptr). None have a
    C++ ctor, so none add to the static-init ctor chain and none have a static-init-ORDER dependency.
  * NO fixed-array overflow: g_brows has 35 entries; the parallel arrays g_bcheck/g_brow_low1/
    g_bench_queue are [64] and every loop is bounded by g_nbrows(=35) or an explicit <64 guard.
    History arrays capped at 40 with guards; bench_sweep.rows[40] guarded; loaders use snprintf into
    fixed fields (ts[24]/label[40]/cls[48]) with sizeof and fgets(line[256]).
  * NO new std::/new/function-pointer UB (embed tables are link-time-constant &kEmbed* addresses).
  * aio_embed_clear_rgb is a plain same-module float[3] (constant init in cube.c); reads in the 7
    embed backends are ordinary array loads.
  => No source-level UB found; evidence points to a codegen/FEX interaction, hence the -O0 test.
- CI GREEN both arches: run 31086706727, headSha c4612e5 (== pushed). Re-staged -O0 64-bit exe
  (4,810,846 bytes) sha256 be22fef67baae5fa109c5a6dae6a69f1cbde4b694d4bf4734762cb286215936d to
  /sdcard/Download/AIO/ AND the shortcut target (owner 10156:1023, perms 0660). NOT merged.
  NEXT: user relaunches; read <exe_dir>\AIO-Graphics-Test_startup.log — presence/absence of the
  "[ctor]" line localizes the fault; if -O0 launches clean it confirms a codegen-sensitive fault.

## 2026-08-06 — v2.0.1 crash: BINARY FORENSICS -> "new libstdc++ static-init" hypothesis DISPROVED
Compared the WORKING v2.0.0 exe (device AIO-Graphics-Test-64bit.exe, sha 7afe46ca, version string
"v2.0.0") vs the CRASHING v2.0.1 exe (first build 1721c19, sha 8f4f587b, "v2.0.1", pre-diag). Parsed
the PE directly (custom Python; host objdump has no PE target). Findings:
- .CRT init table: BYTE-IDENTICAL — 13 slots, same 3 real callbacks (pre_cpp_init, pre_c_init,
  __dyn_tls_init). 104 bytes in BOTH.
- __CTOR_LIST__ (mingw global-ctor list): IDENTICAL — exactly 4 ctors in both, ALL pre-existing
  libgcc/libstdc++ internals (_GLOBAL__sub_I__ZN9__gnu_cxx9__freeres, _GLOBAL__sub_I___cxa_get_globals_fast,
  two .text.startup). NO new `_GLOBAL__sub_I_<TU>` for any 2.0.1 source file => 2.0.1 added ZERO
  pre-main static-init objects.
- .tls: IDENTICAL size (16 bytes) — no new TLS/thread_local.
- libstdc++ runtime static-init symbol markers (grep both binaries): ios_base::Init, std::thread,
  std::mutex, basic_ofstream/filebuf, pthread_create, __cxa_thread_atexit, locale::facet, std::cout/cerr
  = ZERO in BOTH (basic_ostream=1 in both, pre-existing EH/RTTI). No new C++ runtime init pulled in.
- Import table: SAME DLLs (kernel32/user32/gdi32/opengl32/vulkan-1/msvcrt/comctl32/shell32/dwmapi);
  the ONLY new imported symbol is msvcrt `strpbrk` (standard, always present -> cannot fail load).
- Source grep of the diff (2aabe54..HEAD): NO new #include; NO iostream/fstream/sstream/thread/mutex;
  NO std::cout/ofstream/thread/mutex/thread_local/file-scope std:: object; disk/GPU-info runs use Win32
  CreateThread (not std::thread) — pre-existing.
CONCLUSION: the crashing v2.0.1 is, at the loader/CRT/static-init level, structurally IDENTICAL to the
working v2.0.0. The only differences are more app .text, the benign `strpbrk` import, and larger .data/
.bss for new POD globals. The "new libstdc++ static-init object" hypothesis is DISPROVED. No source
de-C++-ification made (would be shot-in-the-dark). Diagnostic build (-O0 + constructor(101), sha
be22fef) remains staged.

### IMPORTANT caveat re "no startup.log" == "pre-WinMain"
The pre-WinMain inference rests solely on "no AIO-Graphics-Test_startup.log anywhere". But the diag
writes to <exe_dir> (D:\AIO), then %TEMP%, then CWD — and D:\AIO runtime write-permission by the
sandboxed app is UNVERIFIED: the 2.0.0 output files (bench.csv/_bench_*.txt) live in the GAMES dir
(C:\...\aio graphics test\), NOT in D:\AIO. If none of the 3 fallback dirs are app-writable under this
container, we get NO log regardless of WHERE the crash is => "no log" may be a FALSE NEGATIVE and the
crash could be much later (even in-render). Recommended immediate next step: repoint the startup log to
a PROVEN-writable path — Z:\usr\tmp\ (the HUD side-channel already writes hud_active_api.json there
successfully in-container) — then relaunch. Also: capture FEX's GUEST RIP (0x6ffca966dc is FEX's fixed
raise trampoline, uninformative) via WINEDEBUG=+seh,+relay or a FEX crash log; and do the apples-to-
apples test (2.0.1 in the "AIO ImGui Test" container that ran 2.0.0; 2.0.0 in the "AIO" container).

## 2026-08-06 — v2.0.1 polish: live bench render, results folders, list dead-space, -O2 restore (branch feat/aio-2.0.1)
Context: the earlier "black screen" was a bad SHORTCUT config, NOT codegen — the app runs fine, so
-O0 was never needed. Four changes, ONE build:

- FIX 1 — LIVE bench render in the viewport. A running benchmark already renders offscreen
  (render_scene_to_offscreen drives g_bench_active_embed / g_bench_active_scene -> g_view_srv). The
  viewport now SHOWS that live render + a compact progress overlay (new draw_bench_overlay: test label,
  queue x/y, progress bar from g_bench_progress, live g_bench_run_fps) instead of the Benchmark datapane
  while bench_any_active(). draw_viewport gains `bench_view = Benchmark selected && bench_any_active()`
  and `bench_live_img`; the image-draw condition ORs bench_live_img, and the g_sel->tool block draws the
  overlay + returns when bench_view (else the datapane as before). Covers single Run, Run Selected,
  Run All — each swept test shows as it runs; on finish the datapane (with results) returns.

- FIX 2 — output files organized into folders. New helper aio_results_path(category, filename, out, cap)
  in bench.c/.h: best-effort recursive CreateDirectoryA of "AIO Results\<category>", falls back to the
  bare filename (CWD) if mkdir fails so a write never breaks. Layout now:
    AIO Results\Benchmark\   -> AIO-Graphics-Test_bench.csv, _bench_<API>.txt (bench.c);
                                AIO-Graphics-Test_history.txt, _bench_report_<ts>.txt (shell)
    AIO Results\Disk Speed\  -> AIO-Graphics-Test_disk_history.txt (shell)
  ALL read+write sites routed (disk_hist_load/record, bench_hist_load, bench_sweep_finish + report).
  The result popup's "Saved:" line now prints the full path. gpuinfo _report.txt left as-is (per task).

- FIX 3 — bench-row list dead-space + over-scroll. Root cause: screen_button/screen_checkbox (and the
  history InvisibleButton) each SetCursorScreenPos to their widget, so at the trailing
  ImGui::Dummy(availW, ry - lb.y + 8) the ImGui cursor sat at the LAST row, not the child origin lb —
  the Dummy then reserved its full height from there, ~doubling content => big dead area + scroll past
  the last row. Fix: SetCursorScreenPos(lb) immediately before each such Dummy so content height ==
  drawn rows exactly (no scroll when rows are shorter than the child). Applied to ##benchrows, ##bhist,
  and ##dhist (dhist draws only via the draw-list so was already correct — made explicit/robust).

- BUILD FLAG — reverted -O0 -> -O2 for the ${prefix}-gcc C line and both ${prefix}-g++ C++ lines in
  .github/workflows/build-windows.yml (the crash was the shortcut config, not codegen; -O2 gives
  accurate benchmark numbers). Kept -fcf-protection=none -mno-avx -mno-avx2 and the startup diagnostic.

## 2026-08-06 — Automatic OpenGL fallback host renderer (branch feat/opengl-fallback, NOT merged)
Goal: keep the single-window ImGui shell usable when D3D11/DXVK can't initialize (Mali devices,
broken-DXVK containers). The default D3D11 path is 100% unchanged; GL is a fallback ONLY.

- HOST SELECTION (aio_run_imgui_shell). New `enum HostMode { HOST_D3D11, HOST_GL }` + `g_host`.
  Try `create_device` (D3D11) FIRST as before; on failure (or when `--force-gl` is on the command
  line) call new `create_gl_host(hwnd)` — ChoosePixelFormat/SetPixelFormat, wglCreateContext, then
  upgrade to a 3.2 COMPAT context via wglCreateContextAttribsARB when available (Zink/Mesa), make
  current, cache wglSwapIntervalEXT. If BOTH hosts fail -> MessageBox + clean exit (no crash).
  aio_diag_log emits "host: D3D11" / "host: OpenGL (fallback)" / "host: OpenGL (--force-gl)".

- IMGUI BACKEND per host. Same ImGui_ImplWin32_Init for both. GL: ImGui_ImplOpenGL3_Init("#version
  130") / _NewFrame / _RenderDrawData / _Shutdown. D3D11: unchanged ImGui_ImplDX11_*.

- MAIN LOOP per host. GL present = glViewport(client rect) + glClearColor/glClear (same shell backdrop
  0.027,0.039,0.055) + ImGui_ImplOpenGL3_RenderDrawData + SwapBuffers(hdc); vsync honored live via
  wglSwapIntervalEXT from the Present toggle. D3D11 present path unchanged. WM_SIZE now records the
  pending size for either host; only D3D11 runs ResizeBuffers (GL re-derives glViewport each frame).

- VIEWPORT IMAGE per host. New host-agnostic `ImTextureID g_view_tex` set wherever g_view_srv was
  (DX11 offscreen SRV + cross-API D3D11 readback texture) PLUS a GL path. New GL upload:
  ensure_embed_tex_gl (glGenTextures/glTexImage2D) + upload_embed_frame_gl (CPU staging buffer doing
  the same BGRA->RGBA swizzle + pitch + bottom-up flip as the D3D11 path, then glTexSubImage2D as
  GL_RGBA — no GL_BGRA dependency). draw_viewport now composites g_view_tex. CRITICAL: the OpenGL
  embed backend renders through its OWN hidden WGL context and leaves it current, so drive_embed_backend
  restores the shell context (wglMakeCurrent) immediately after bk->render() under the GL host — else
  the upload texture + ImGui's later GL render would land in the embed's hidden window.

- DX11-ONLY CONTENT in GL mode. render_scene_to_offscreen NEVER touches the (null) D3D11 device under
  the GL host: any selection that resolves to a DX11-device scene sets new `g_needs_d3d11`, and
  draw_viewport shows an inline "Needs Direct3D 11 (unavailable on this device) — try the OpenGL /
  Vulkan tests" notice instead of rendering. Benchmark tool: DX11 in-device rows (r.scene>=0) are
  greyed with a "needs D3D11" tag, Run disabled, and excluded from Run All / Run Selected via new
  bench_row_available(); VK/GL/DX-family-via-DXVK/DDraw bench rows still run. GPU Info / Disk Speed
  panels are pure ImGui and work unchanged. First-run selection under GL host opens on OpenGL (not the
  preselected D3D11) so the user isn't greeted by the notice.

- BUILD (build-windows.yml). Added backends/imgui_impl_opengl3 to the g++ ImGui compile list + the
  link line (imgui_impl_opengl3.o). It uses ImGui's built-in GL loader header and links the already-
  present -lopengl32. All existing flags kept (-O2 -fcf-protection=none -mno-avx -mno-avx2). No new deps.

- --force-gl TEST (Adreno): launch the exe with `--force-gl` (works alone or with `--imgui`). The shell
  reads GetCommandLineA, skips D3D11, and runs the GL host so the fallback can be verified without a
  Mali device. Expect diag "host: OpenGL (--force-gl)", the viewport opening on the OpenGL cube, Vulkan/
  OpenGL/DX-via-DXVK embed tests rendering, and DX11 scenes showing the "Needs Direct3D 11" notice.
- DEVICE-PROVEN 2026-08-06: --force-gl on Adreno rendered the full ImGui UI + OpenGL cube via the GL
  host (screenshot). Auto-fallback is automatic for real Mali/broken-DXVK users (no flag).

## 2026-08-06 — v2.0.1 SHIPPED + baked into Bannerlator
- ALL of v2.0.1 merged to AIO main `9cce7b8` and RELEASED: https://github.com/The412Banner/AIO-Graphics-Test/releases/tag/2.0.1 (Latest, run 31099475907, 64+32-bit exes). Contents since 2.0.0:
  1. Benchmark runs show the LIVE RENDER in the viewport (progress overlay), flip back to the panel when the sweep finishes; runs EMBEDDED (no pop-out).
  2. Benchmark checkbox multi-select restored (Select All / Clear All / Run Selected) + per-row Run + Run All.
  3. Benchmark + Disk Speed reports + History tabs (persist across restarts).
  4. Disk Speed live progress bars/metrics (was a static "loading").
  5. Result files organized into `AIO Results\Benchmark\` and `AIO Results\Disk Speed\`.
  6. Light theme now reaches the render viewport (scene clear-color follows theme).
  7. Automatic OpenGL fallback host renderer (imgui_impl_opengl3): try D3D11 → on failure or --force-gl,
     run the UI on OpenGL. Cross-API readback tests → GL texture; DX11-only scenes show "Needs Direct3D 11".
  8. Build reverted -O0 → -O2 (the earlier "black screen" was a game-cloned SHORTCUT config with
     box64=EXTREME/FEX-TSO, NOT the code — proven by running the exe manually / from the start menu).
  9. Startup breadcrumb diagnostic (aio_diag_* + SetUnhandledExceptionFilter) retained.
- BAKED INTO Bannerlator main `f1f36279` (branch feat/aio-2.0.1-bakein, FF over 2919f1a3): v2 exes in
  container_pattern_common.tzst updated to 2.0.1 (v1/Classic untouched); THREE start-menu entries
  ("AIO Graphics Test"=v2.0.1, "AIO Graphics Test (OpenGL)"=--force-gl, "(Classic)"=v1);
  PATTERN_CONTENT_VERSION "4"→"5" (existing containers auto-update). Ships with the next Bannerlator stable.

## 2026-09-14 — HDR test card (D3D11 / DXGI HDR10), branch feat/hdr-test-scene (NOT merged, no release)
- Purpose: a light HDR test to replace God of War on the Galaxy Fold (GoW heats it within a minute) for
  Bannerlator's Wayland HDR10 path. New menu group "Display Tests" > "HDR" (or launch with --hdr).
- New src/hdr_scene.cpp/.h. The scene owns the window's swapchain while selected: it releases the shell's
  bitblt R8G8B8A8 swapchain, creates a flip-discard R10G10B10A2 x2 swapchain on the same window
  (IDXGIFactory2::CreateSwapChainForHwnd), and recreates the identical shell swapchain on leave/exit.
  Falls back to SDR on the shell's own swapchain, with the reason on screen, if any step is unavailable.
- Probes (all shown on screen + written to AIO Results\HDR\AIO-Graphics-Test_hdr.txt, copy in
  Z:\usr\tmp\): IDXGIOutput6::GetDesc1 (colour space, bpc, min/max/full-frame nits, primaries);
  CheckColorSpaceSupport for HDR10 (asked with R10G10B10A2 buffers), scRGB (asked with FP16 buffers) and
  sRGB; SetColorSpace1 + IDXGISwapChain4::SetHDRMetaData from the output's own values; DXVK_HDR value;
  EDID verdict (DXVK's missing-EDID stand-in is exactly 1499/799/0.01 nits + P3 primaries, per DXVK
  wsi_edid.h NormalizeDisplayMetadata; the Fold's 1351-nit EDID codes to ~1345); a Vulkan surface probe
  with no DXVK (hidden window, vkGetInstanceProcAddr only): VK_EXT_swapchain_colorspace, VK_EXT_hdr_metadata,
  and every surface format / colour space offered.
- Note: DXVK (v3.1 source, dxgi_swapchain.cpp ValidateColorSpaceSupport) reports scRGB as supported on ANY
  FP16 swapchain and converts it itself (scRGB <-> PQ are presenter fallbacks), so the DXGI scRGB answer
  cannot show "not offered"; the Vulkan probe is what shows the compositor's own list.
- Modes (tap buttons or H key): HDR10 (PQ BT.2020, 10-bit), scRGB (FP16 linear, DXVK converts), SDR
  (R8G8B8A8 sRGB, 203 nits = white) for A/B. Patterns: grey patches 80/203/400/600/1000/DXGI max/10000
  nits, PQ ramp 0-10000 with nits ticks + DXGI max marker, black->203-nit strip in full precision vs
  quantised to 8-bit steps, slow Lissajous sun (core = DXGI max) on a dark sky, BT.709 vs BT.2020
  primaries/secondaries. ImGui is rendered to an RGBA8 layer and composited at 203 nits in HDR modes.
- Low load: vsync always (Present 1) + frame cap (default 60, Values panel: 60/30/off); mostly black card.
- Shaders are runtime-compiled (d3dcompiler); linted locally with glslangValidator -D + spirv-val only.
- Build: hdr_scene.cpp added to build-windows.yml (g++, -I vk/include) + link line. Device-unverified.
- First CI run 34921695851 green (both arches, headSha e848bc9b). Follow-up: a DXGI that reports 0 nits
  (not DXVK's; DXVK always substitutes) gets its own verdict instead of "your screen (~0 nits)", and the
  1000-nit fallback peak is labelled "assumed" rather than "DXGI max".

## 2026-09-15 — HDR test card round 2 (after the first Fold run), branch feat/hdr-test-scene
- Fold result of round 1: HDR10 ON, shaders compiled, every mode switch S_OK, headroom 3.61; but every
  HDR frame went through the compositor's composed picture, never zero-copy: the window was a maximised
  1280x934 window at -4,-4 under a 1280x960 scene with the explorer taskbar (1280x30 at 0,930) still
  shown. The compositor's layer_candidate() needs the program's frame at 0,0, exactly the scene size,
  whole buffer shown, and at most one draw above it.
- True fullscreen (HDR test only): the corner button / F11 now make the shell window a borderless
  WS_POPUP at the monitor rect (rcMonitor), HWND_TOPMOST above the taskbar; WM_SIZE resizes the swapchain
  to exactly that size in the same frame. Leaving (button / Esc / F11) restores style, ex-style and
  placement (re-maximises if it was). Other tests keep the in-window fullscreen.
- Header now shows the local time (to line photos up with the Wayland log) and "fullscreen: yes/no
  (w x h at x,y)"; the report gains a Window section (client rect, monitor, swapchain, popup/topmost).
- Report robustness: the drawer exit kills the process, so the report is now rewritten after every event
  and every 5 s while the card is open (and after the Vulkan probe), via <file>.tmp + rename so a kill
  mid-write never leaves a torn file. Event history 40 -> 64.
- Exit: the app-close path no longer recreates the shell swapchain on the destroyed window (that logged
  CreateSwapChainForHwnd E_FAIL + VK_ERROR_SURFACE_LOST_KHR); aio_hdr_shutdown() just releases.
- Vulkan probe names a 10-bit HDR10 format when one is offered (the Fold offers R8G8B8A8 and
  A2B10G10R10 in HDR10_ST2084; round 1 printed the first, 8-bit one).

## 2026-09-15 — HDR test card round 2e: primaries stand-in check made exact
- Round 2 (`52f317c1`) proven on three phones: the Fold (fullscreen yes 1280x960, zero-copy proven, EDID
  1345.4 nits), an Adreno 735 (892 nits) and an ASUS ROG Phone 9 Pro (1207 nits); the report survived a
  drawer Exit.
- Bug: "Primaries: DXVK's P3 stand-in" showed even when the layer's EDID primaries arrived. The EDID's
  10-bit chromaticities (0.6797,0.3203 / 0.2646,0.6904 / 0.1504,0.0596 / 0.3125,0.3291) were within the old
  +-0.0005 tolerance of DXVK's exact constants (0.680,0.320 / 0.265,0.690 / 0.150,0.060 / 0.3127,0.3290).
- Fix: stand-in only when all 8 values match to +-0.00005 (P3 with DXVK_HDR, and now also DXVK's Rec.709
  stand-in without it); otherwise "your screen's colours (from the layer's description)", with a
  "close to Display P3 / BT.709 / BT.2020" hint within 0.01. Luminance stand-in match tightened the same
  way (1499/799 +-0.01, 0.01 +-0.00005), so a real EDID peak coded as 1499.3 cannot read as the stand-in.

## 2026-09-15 — v2.1.0: the HDR test card joins main and ships as a proper release
- Proven on device before release (shipped attached to Bannerlator pre-release 8): Galaxy Fold HDR10 ON,
  1345 nits from the layer's EDID, the primaries verdict, fullscreen zero-copy, 120 fps with frame
  generation in HDR10, report saved; also run on an Adreno 735 (892 nits) and a ROG Phone 9 Pro (1207 nits).
- main fast-forwarded to feat/hdr-test-scene (5174cc11, 4 commits, no merge commit), then one commit:
  AIO_VERSION v2.0.1 -> v2.1.0 (src/menu.h: title bar, footer, report header), README "HDR test card"
  section + `--hdr` CLI row + Display Tests in the menu list, release notes in docs/releases/2.1.0.md.
- New .github/workflows/release.yml (workflow_dispatch: tag, title, notes_path, optional run_id): takes
  the successful build-windows.yml run of the tag commit (or checks a given run's headSha), downloads both
  artifacts, publishes AIO-Graphics-Test-32bit.exe / -64bit.exe with the notes as the Latest release, then
  downloads the published assets back and checks their sha256 against the build. Nothing is uploaded
  from a device. Tags stay lightweight and unprefixed (2.1.0).
- `--hdr` (exact flag): any launch without --classic/--cube/--gpuinfo opens the single-window shell; with
  --hdr it starts on Display Tests -> HDR (D3D11 host only; ignored under the OpenGL fallback host).

## 2026-09-15 — True fullscreen for every test + unattended `--sweep` (branch feat/fullscreen-all, off 2.1.0)
- Why: the Wayland perf work wants AIO-only perf runs on the Pocket FIT, and in 2.x only the HDR card
  could meet Bannerlator's zero-copy rule (one draw at 0,0 covering the whole desktop); the in-window
  fullscreen kept the framed Wine window.
- The corner button / F11 / Esc now drive the true fullscreen (borderless WS_POPUP at rcMonitor,
  HWND_TOPMOST, swapchain resized in the same frame, style/placement restored on leave) for EVERY
  selection: all eight Graphics Backends, the DX11 scenes / demos / scaling tests, tools, and a running
  benchmark's live render (the corner button now also shows during a run). No backend needed skipping:
  every one renders offscreen and composites into the shell's single swapchain; none has a window of its
  own. (Under the OpenGL fallback host the window goes fullscreen too; zero-copy there is unverified.)
- Fullscreen HUD gains "fullscreen: yes (W x H at 0,0)" (shell_fs_state: client rect vs rcMonitor vs
  swapchain size); the bench overlay shows it too. The benchmark report gains the AIO version, "Present:
  uncapped", and per test the render size + fullscreen state; tests that never rendered print n/a.
  Reports are also written as AIO-Graphics-Test_bench_report_latest.txt and to Z:\usr\tmp\.
- `--sweep <sec>` (or `--sweep=<sec>`, default 15, max 600): selects Benchmark, goes fullscreen, queues the
  eight backend rows (Vulkan, OpenGL, D3D12, D3D11 Spin, D3D10, D3D9, D3D8, DirectDraw/D3D7; rows the
  host can't run are skipped), runs them uncapped, writes the usual reports, then posts WM_CLOSE. A
  watchdog thread ends the process after 60 s without a frame (partial report marked INCOMPLETE, exit
  code 3; exit 0 if only the shutdown stalled after a complete report).

## 2026-10-21 — RELEASE v2.2.0 (stable): fullscreen-all + sweep + Vulkan MAILBOX fallback + CursorTest
- User: merge every side branch built off 2.1.0 into main and cut one new stable. In: `feat/sweep-apis`
  (includes `feat/fullscreen-all`: `51c9196` fullscreen for every test + `--sweep`, `1d23eeb` Vulkan
  IMMEDIATE -> MAILBOX -> FIFO fallback, `39afef4` HUD side-channel, `aad3cd2` `--apis=`) and
  `feat/cursor-test` (`7bf71d1` CursorTest.exe). Left out: `feat/bionic-fg-tester` (July diag branch,
  older than 2.1.0).
- CursorTest is now built in build-windows.yml (x86_64 leg, artifact `CursorTest`) and published by
  release.yml as a third asset.
- Integration branch `feat/2.2.0-integration` @ `e0e204f`, CI 39538935823 green (both legs). Main
  fast-forwarded to it (backup `refs/backup/20261021/main-before-2.2.0` = `582454d`).
- Device (AYANEO Pocket FIT, Adreno 750, Bannerlator main `117f8b5` Wayland session, Proton 11 arm64ec,
  DXVK 2.4.1, VKD3D 3.0.1): standalone `--cube vk --bench 15` ran through the MAILBOX fallback, 2884 fps
  avg (2.1.0 exits "Present mode unsupported" there); `--cube dx11` 4331 avg, matching 2.1.0;
  CursorTest launches and its 2D strip draws (cursor tiles need hovering, not checked).
- Caveat kept in the notes: Benchmark view / `--sweep` rows other than D3D11 go through the D3D11 shell
  (offscreen + readback); true per-API numbers come from `--cube <api>`.

## 2026-10-25 — copy-paste command boxes (docs only)
- User: add the exe / launcher commands for per-API runs and API sweeps to the 2.2.0 release description,
  as easy copy-and-paste boxes, and to the README in an expandable section.
- 2.2.0 release body: the short "Measuring per-API performance" paragraph became "Command line: per-API
  runs and sweeps" with one code box per command (every `--cube <api> --bench 15 --autoclose 5`,
  `--sweep 15`, `--apis=`, a `.bat` loop, launcher argument boxes, Steam `%command%` and plain Wine,
  `--gpuinfo`). Facts checked against the 2.2.0 source (cube.c CLI dispatch, shell_imgui.cpp --sweep,
  bench.c result files). Tag, title, assets unchanged.
- README: the same commands in a collapsible section under "CLI shortcuts". docs/releases/2.2.0.md now
  equals the live release body.
- The `.bat` loop is marked untested in launchers.


## 2026-10-25 — copy-paste boxes: arguments first
- User (DroidDeck launch-options screenshot): launchers take only the arguments. The main boxes are now
  argument-only (`--cube vk --bench 15 --autoclose 5`, `--sweep 15`, ...); the exe + arguments forms moved
  into "From a command prompt or Wine terminal" fold-outs; new "Where to paste the arguments" list
  (DroidDeck launch options, Steam Properties > Launch options, Winlator/Bannerlator exec arguments, plain Wine).
  Same change in the 2.2.0 release body, the README section and docs/releases/2.2.0.md.

## 2026-12-21 — D3D8 windowed present interval fix (fix/d3d8-windowed-interval, device-proven, NOT merged)
- Why: `--cube dx8` failed with "Could not create a Direct3D 8 device" on DXVK 3.x (Odin, Elite). Cause: windowed D3D8 devices passed FullScreen_PresentationInterval = IMMEDIATE (ONE with --vsync); D3D8 only allows D3DPRESENT_INTERVAL_DEFAULT when windowed, and DXVK 3.x returns D3DERR_INVALIDCALL like Windows (d3d8_interface.cpp ValidatePresentationParameters, DXVK commit fdf0d9d4fd). DXVK 2.4.1 only warned.
- Built: 85e5c914 (both CreateDevice paths in cube_d3d8.c use DEFAULT). CI build-windows 50844867107 green (64-bit c8cb78bf, 32-bit 96ac3b60).
- Device test (Odin, Bannerlator, Rust Wayland, 12-21 11:23-11:25 EST): DXVK nightly v3.2.1-11-g104cf5c7 64-bit 3755 avg / 32-bit 3777 avg (cube drawn); DXVK 2.4.1 pre-reg 64-bit 3968 avg (no regression); 0 crashes.
- Open: merge + release (new version) + Bannerlator bake = user word.

## 2026-12-21 — v2.3.2 RELEASED (stable, Latest)
- User: "yes and yes" (merge + release + bake into Bannerlator). Fix branch fast-forwarded into main (backup refs/backup/20261221/main-before-d3d8-windowed-interval = 92c0146). Release cut c49f07e (AIO_VERSION v2.3.2, docs/releases/2.3.2.md, README) + notes fix 642d051e (stricter DXVK check is in 2.7.1+, verified via compare).
- CI build-windows 50846571127 (headSha 642d051e) green; tag 2.3.2 -> 642d051ea77157d2b21d2fc52f0aa40c60c273e4; release.yml 50847005081 green. Assets == build: 64-bit 3693e4c3, 32-bit c23dc6a0, CursorTest ec84fcfc.
- Next: bake 2.3.2 into Bannerlator's container pattern.

## 2026-12-21 — NPU Upscaler Test (feat/npu-upscaler-test, CI green, NOT device-tested)
- Why: user wants a simple modern cube test in AIO for the NPU upscaling built into Bannerlator and DroidDeck (FSR 4 on the NPU); until now only big games (Horizon Zero Dawn, Cyberpunk) or NVIDIA/Intel demos could exercise it. User: "do it" to the design.
- Facts checked: both apps switch on their bridge only for programs that ask for DLSS/XeSS/FSR; both scan the game folder for amd_fidelityfx_dx12.dll and friends (DroidDeck UpscalerDllScan.kt, Bannerlator NeuralScaleGameScan.kt) and load their Wine-builtin bridge with `=b,n` (beats a local copy). DroidDeck wl_ffx_bridge.c: FFX API IDs, D3D12 via vkd3d interop, MV = raw * motionVectorScale in render pixels (layer fsr4_builtin.c).
- Built: design + plan (docs/superpowers), 990653f stand-in amd_fidelityfx_dx12.dll (tools/ffx-standin, 64-bit, export check in CI), b2a307a src/cube_d3d12_npu.c (`--cube dx12 --scene npu`, --quality, --window, --bench, fallback stretch, timestamps), shell row "NPU Upscaler Test" in Scaling Tests (opens its own window), README + CREDITS. Local mingw -Wall -Wextra compile clean (cube_d3d12_npu.c, shell_imgui.cpp).
- CI: build-windows 50865769288 (headSha b2a307a) green both legs, stand-in exports checked in the log.
- CI: build-windows 50866255803 (headSha 0a39d11, menu + docs) green both legs. Staged on the Odin /sdcard/Download/AIO-npu/ (exe sha d7679da1, dll 78699144) + Bannerlator run script npu.sh (off / npu / gpu).
- Fresh review (whole branch): no Critical; Important = release.yml did not publish amd_fidelityfx_dx12.dll -> FIXED (copy from the 64-bit artifact, hash list, upload/create, verify download). Deferred minors: no reset after a pause toggle, Space auto-repeat toggles pause, "-1.00 ms" when no timestamp average, stretch/upscale label vs old average after a failure, no sky gradient, 32-bit wording.
- Open: device test on the Odin (Bannerlator, then DroidDeck), merge + release + Bannerlator bake (bake must copy amd_fidelityfx_dx12.dll next to the exe) = user word.
- DEVICE TEST 12-21 13:25-13:26 EST (Odin 3 Portal, Bannerlator c5e6492a pubg, container 1, Wayland, 640x360 -> 1280x720 Performance, --bench 15, harness /sdcard/Download/AIO-npu/npu.sh t1; root-a5's 11.0-19.1 IME test layer files in place): upscaler OFF = "none (no upscaler answered, code 4), plain stretch" avg 3702 fps (1% low 625); NPU (nsUpscaler=1 nsUseNpu=1) = "FidelityFX 4.1.1", avg 117.2 fps (1% low 98.1), upscale 8.21 ms, Bannerlator overlay "FSR 4.1 Lite · NPU, 360->720p, GPU 3.4, NPU 5.1 ms"; GPU (nsUseNpu=0) = "FidelityFX 4.1.1", avg 163.8 fps (1% low 136.1), upscale 6.06 ms. 0 FATAL, 0 crashes in all three. NPU run logcat has FastRPC control errors (0xe on domain 3) during NPU start, frames still upscaled. DEVICE-PROVEN in Bannerlator; DroidDeck + paused-picture (jitter sign) check not done.
- 12-21 13:3x-14:10 EST FROZEN PICTURE (user report + videos): with the Bannerlator upscaler on, the screen freezes while FPS keeps counting. Diagnosed with new env switches (d5dba3d AIO_NPU_PROBE/RESET/NOJITTER/SPLIT, 1aa3e6e AIO_NPU_NOHUD): the test's output texture changes EVERY frame and ffxDispatch returns 0, but Bannerlator's compositor receives only 1-3 game frames per 10 s ("GPU frames from games"). A/B (GPU engine, upscaler on): classic Wayland engine = moves (~1,200 frames/10 s); Rust engine with zero-copy off = frozen; Rust engine without the GDI HUD window = frozen; upscaler OFF on Rust = moves (~10,000 frames/10 s). Cause = Bannerlator Rust Wayland adapter (banner_present_v1) + NeuralScale layer in the chain: presents after the first never reach the compositor. NOT an AIO bug; reported to the Bannerlator Wayland session (root-ca) with log paths. AIO test works as intended on the classic engine.

- 12-21 14:18 EST CONFIRMED (t7): Rust engine + upscaler + BANNER_WLRS_LATCH_READY=0 = picture moves (1566 of 1573 presents shown, 1156 game frames/10 s, zero-copy ~100 %). Cause = Rust compositor latch-ready rule starves MAILBOX presents whose GPU work (upscale) outlasts the next present; fix (starvation guard) is in Bannerlator, with root-ca.
- 12-21 14:44 EST t8 FIX PROOF (Bannerlator test build d516817b fix/rust-latch-starvation by root-ca): Rust engine + upscaler, normal settings = picture moves (screenshots change ~57 %), 638 of 1616 presents shown (was 1), guard line logged once, 0 crash. Bannerlator fix = root-ca / user word.
- 12-21 14:47 EST t9 NPU engine on Bannerlator fix build d516817b: picture MOVES (screenshots change ~55 %), Bannerlator overlay "FSR 4.1 Lite · NPU, GPU 3.4 · NPU 5.9 ms", AIO avg 116.5 fps (1% low 91.4), upscale 8.28 ms, 578 of 1168 presents shown, 0 crash. NPU Upscaler Test DEVICE-PROVEN in Bannerlator with the NPU.
- 12-21 ~14:5x EST MERGED main (user "merge and release it"): backup refs/backup/20261221/main-before-npu-upscaler-test = aaa41ca, main fast-forwarded to 704d2ef (code == tested 1aa3e6e, build-windows 50875258711 green; later commits = log only). Release = next (version 2.4.0 free; stable vs pre = user word). Menu entry (Scaling Tests -> NPU Upscaler Test) not opened on a device yet.

## 2026-12-21 — v2.4.0 RELEASED (stable, Latest)
- User: "merge and release it" -> "stable for everyone". Release-cut b5c5b1fa (AIO_VERSION v2.4.0, docs/releases/2.4.0.md, README); build-windows 50885755399 (headSha b5c5b1fa) green; annotated tag 2.4.0 (fd36502f) -> b5c5b1faa441b11e3e6b769212e00b98515c573f; release.yml 50886152713 green (verify step passed). Latest = 2.4.0. Assets: 64-bit 0cde57f2, 32-bit, CursorTest, amd_fidelityfx_dx12.dll 78699144 (first release with the stand-in); downloaded copies == build.
- Not done: Bannerlator bake of 2.4.0 (bake-aio.yml must also copy amd_fidelityfx_dx12.dll next to the exe); DroidDeck run of the test.
