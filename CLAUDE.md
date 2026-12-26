# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

KeyPet: firmware for a Waveshare ESP32-S3-Touch-AMOLED-1.75C keychain (466×466 round AMOLED, CO5300 over QSPI,
CST9217 touch, QMI8658 accelerometer, AXP2101 power, ES8311 speaker, ES7210 mics, 8 MB PSRAM, 32 MB flash).
The character is **Bib** (white eyes, moods driven by a tamagotchi model), plus a menu of apps and an iPhone link
over BLE. The owner speaks Russian: commit messages and replies are in Russian; UI text is in English, Estonian and Russian (see Languages).

**The project was called Pip until 2026-12-02**; everything (code, files, the repo `maska12271/Bib-KeyPet`, the Android id
`com.maska12271.bib`, `bibsim`, `ui/bib.c`, Russian «Биб») is Bib now. Kept on purpose, because they are live services or other people's:
the Cloudflare Worker (`pip-ask`, its address in `BibAsk.kt`, its secrets `PIP_MASTER`/`PIP_PASSWORDS`/`PIP_REVOKED`, the HMAC context
`pip-ask:`; redeploying it under a new name is the owner's step), `backup/pip-app-signing.keystore`, the BLE service UUIDs (ASCII
"PIPDBGKEYPET" in hex: they are what a paired phone knows), and the upstream link NovikovVisuals/Pip-KeyPet. The panel copies a
browser's old `pip.*` keys to `bib.*` once and still finds a keychain advertising as "Pip".

## Three targets, one UI

`ui/` is portable C + LVGL 9.5 and is compiled unchanged into:
- **headless recorder** `bibsim` (sim/main.c) — deterministic runs to PNG/GIF/MP4, used for every visual check;
- **web simulator** (sim/wasm.c → sim/web, Emscripten) — interactive, on a 3D model of the keychain;
- **firmware** (firmware/main, ESP-IDF 5.5) — main.c is the board glue (display port, sensors, power, audio),
  ble.c the iPhone link, debug.c the debug link.

When adding a `ui/*.c` file, add it to both `sim/CMakeLists.txt` (`set(UI ...)`) and
`firmware/main/CMakeLists.txt` (`SRCS`). Fonts in `ui/fonts/font_*_*.c` are globbed: after adding one, re-run cmake
(`cmake build`, `cmake build-web`, `idf.py reconfigure`).

## Commands

```
cmake -S sim -B build -G Ninja && cmake --build build          # bibsim + face_test/voice_test/pet_test
python3 sim/check.py                                           # the smoke suite (must stay all "ok")
./build/bibsim --out out/x.png --secs 1.5 --events "0.3:oclock 0.6:B"   # one scenario; events listed at the top of sim/main.c
emcmake cmake -S sim -B build-web -G Ninja && cmake --build build-web       # web sim -> sim/web/bib.{js,wasm}
python3 sim/serve.py                                           # web sim on :8466 (also .claude/launch.json "keypet-sim")

firmware/flash.sh [secs]          # idf.py build + flash + print the log for N s (finds /dev/cu.usbmodem* itself)
python firmware/serlog.py 20 [--reset]   # just the log (needs the IDF env: . ~/esp/esp-idf/export.sh)
tools/bibdebug.sh                 # debug page http://localhost:8765 (USB, or the page's Bluetooth button in Chrome)
```

- A single check is just a bibsim run: the last stdout line is `status: mood=… reaction=… screen=…`;
  `sim/check.py` is a list of such runs with asserts.
- The debug server holds the USB port: stop it before `flash.sh`.
- Editing `firmware/sdkconfig.defaults` does nothing until `firmware/sdkconfig` is deleted (or edit both).
- Generators: `tools/fonts.sh` (the UI's fonts from assets/fonts), `tools/callicons.py` (`ui/call_icons.c`, the call screen's
  icons drawn from LVGL's FontAwesome 5), `tools/publish.py` (the public firmware for the panel:
  `docs/firmware/firmware.js` and `docs/latest.json`, from `firmware/build`; see Releases below).

## The panel (what end users get)

`docs/index.html`: connect (Web Serial, VID 0x303A, or Web Bluetooth), weather for up to three towns (Open-Meteo, the app's line),
notes (kept in the browser per keychain name, sent only if made there), «Позвать Биба», forgetting the friend, the update
over Bluetooth (the app part of `docs/firmware/firmware.js`, ota.c's protocol), settings (sleep timer,
brightness, features, notification privacy) and flashing with esptool-js (parts at their own addresses, so NVS -
pet, settings, bonds - survives). On a phone it is Bluetooth only (Bluefy on the iPhone, Chrome on Android). iOS keeps one link per device, so a page
in Bluefy arrives on the iPhone's own link: ble.c leaves it the phone, and the page pings every 20 s (90 s quiet =
gone, as that link stays up). Works as a plain file (`Bib-Windows.bat` / `Bib-Mac.command` / `Bib-Linux.sh` open it
in Chrome/Edge) and from GitHub Pages. `docs/debug.html` is the developer page (USB/Bluetooth buttons, or served by
`tools/bibdebug.py`). Board commands for settings: `btname <name>` (the Bluetooth name, ≤ 18 bytes, NVS `btname`), `power s`,
`bright %`, `privacy i`, `feat i 0|1`, `eco 0|1`, `config` (answers `@C {json}`); all persisted by main.c in NVS.
Dark screen = sleeping chip (always, not only eco): main.c releases its PM locks, the chip drops to 80 MHz and
light-sleeps between wakeups (LVGL 5 times a second, the speaker's I2S closed, the panel's controller asleep:
`PWR_PANEL`, 0x10, so it lights ~0.12 s after waking; the panel task sleeps until `panel_kick()`; dark in the pocket lock or face down the touch chip sleeps too, `PWR_TOUCH`, till its reset).
Of the AXP2101's outputs the board uses DCDC1 (3.3 V, everything) and ALDO1 (the codecs' analog side); `pmu_init` switches the rest off; Bluetooth uses modem sleep on the main XTAL.
Light sleep isolates pins unless listed in `pm_keep_pins()`; with a USB host on the debug port it never light-sleeps.
Lit, on a plain page (`shell_calm()`: menu, clock, timer, music, settings, notifications, weather, lists, torch) after
1.5 s without a touch, button or redraw, main.c goes calm (`PWR_CALM`, bibsim `calm=`): PM locks released, the
accelerometer's FIFO read every 50 ms, LVGL every ≥ 30 ms, mic closed, speaker closed after 3 s quiet; a touch ends it.
The device's own settings (apps.c `qs_*`, a phone-like control centre pulled down from Bib's face, `.panel` in
`apps[]`, not in the menu) change brightness and volume (NVS `vol`) by sliders, eco, the sleep timer, Bib's voice
(`BIB_F_VOICE`), do-not-disturb (notification privacy off) and Bluetooth (`phone_set_bt`, NVS `bt`: off, ble.c drops
every link and neither advertises nor listens, the cable still works; the button held opens the `bt` page);
it reaches the host through `apps_settings_host()` (main.c, and a pretend one in sim/main.c: `bright= vol= sleep= saves=`
in the bibsim status). Its «i» (and the version at its foot) opens «About» (`about`: Bluetooth name, battery, version, a restart on a second
tap through `apps_on_restart`, none without a host; bibsim `restarts=`). A brightness shown for now and never kept (`force`, main.c `bright_force`): the torch's 100 %,
night mode's own % (25 at first: dim, `voice_mute`, `phone_hush`). Night is switched by hand (the moon, the app:
`apps_night_set`, debug `nightnow 0|1`) and, optionally, by a schedule (`apps_night`, debug `night 1 23 7 [pct]`: on at
23:00, off at 07:00; between, a hand wins till the next edge); NVS `night`/`nfrom`/`nto`/`npct`/`nnow`; `@C` night =
[schedule, from, to, pct, now], `@A night` when it changes. Night or its % changing glides the panel and the settings
bar (`bright_glide`). bibsim prints `bnow= night=`, events `x1|x0`, `xs23,7` (`xs` alone: off), `xp<pct>`. The shell's battery screens (`bo_show`: low at 20/10/5 %, charging on plug-in) show as
`screen=lowbat|charging`. `pm` dumps who holds the chip awake. Energy saving (`bib_eco`): ≤20 fps, no tilt in the gaze, no breath/bang listening (main.c closes the mic when `bib_mic_wanted()`
is false), BLE off the air while the screen sleeps (`ble_quiet`). `bat [clear]` dumps the battery log (`@B`, a row a minute
in the `storage` partition at 64 KB) — the panel's dev tab saves it as CSV, for measuring what a charge lasts.

## Architecture worth knowing before editing

**Bib** (`ui/bib.c`): moods are a table of eye shapes + behaviour (`moods[]`); every frame springs chase the
target shape, `face.c` rasterizes the two eyes. Base mood comes from `pet.c` (`pet_mood_why`, first match wins:
asleep → a rare card (stoned/pinkeye, ~once a month) → the body (battery) → an aftertaste of an event (won, lost,
fright, notification flood, sulking, overslept: `bib_overslept()` from alarm.c, a snooze or 2 min of ringing → groggy…) → a need under its line (near-equal needs take turns, a long spell shows the
urge's other face) → tired night → a situation (just woke, walking, charging) → the day's palette by valence, calmer
in the evening, weighted, never the same twice running). `pet_settle()` remembers what it showed (palette hysteresis,
how long an urge has held). Every threshold is a knob in `pet_tune`, named in `pet_knobs[]` (debug `set`, bibsim
`K<name>=<v>`). Reactions (`react()`) override it for seconds. Too tired or not in the mood (`play_mood`, a sour aftertaste) «Играть» brings
the toys out and he looks them over, then away (play.c `SNUB`, bibsim `play=snub:…`). A daydream
(three bubbles, 7 s) comes at random, `dream_per_h`, only left alone in a calm mood, on his plain face; hungry or bored
sometimes (`wish_chance`) it is of a cloud with food or a ball (`bib_wish()`, bibsim `wish=`, event `^<need>,<v>` sets a need). Touch, IMU (`imu.c`: tilt, shake, face-down, upside
down, free fall, steps), mic (`mic.c`: dB, blowing; a bang in `bib.c`), battery, the phone (`bib_phone`, `bib_note`),
games (`bib_game`), `bib_seen()` and `bib_wake_up()` (power-on intro) feed it. `bib_feature()` switches inputs off.
Left alone for `bib_power()` seconds (default 30; touch, buttons, lifting him, notifications count; for pockets, a turn wakes him only after 3 s of stillness and jolting holds the screen 60 s at most) the screen dims, then sleeps; apps with `.awake` (torch, noise, camera, find) or a `.held()` saying so now (a running stopwatch, «Спросить» until the answer is all typed, the friend being introduced) hold it on. Any other page sleeps too and wakes as it was: while dark a see-through cover (`nap()` in shell.c) takes the waking touch, so it does nothing else; dark 5 minutes, the page gives way to his face. Face down for 1 s the screen sleeps (`bib_display_on()`: main.c turns the panel off, bib.c stops drawing, bibsim
renders black and prints `display=0`); turning it over or any button wakes it (that press does nothing else).

**Shell** (`ui/shell.c`): Bib ⇄ menu ⇄ apps, side buttons (top = open, bottom = back/meet). On Bib (`bib_on_swipe`,
`BIB_SWIPE_*`) a flick up brings the menu, down the settings panel, right the notifications, left the care page «Биб»
(none of these three is in the menu, nor are the torch and «где телефон», which are buttons on the panel). Pages brought from Bib's face go back to
him (`sh.came`), the way they came (a side page by the opposite flick, unless the app is `.horizontal`). The list pulled down from its top goes back to Bib.
In an app a pull down is one step back (`.gesture(LV_DIR_BOTTOM)` first, then out). A page with vertical drags of its own (`.vertical`) says `.strip`:
the top 80 px, where the handle is, are the pull's (its touch handlers skip `shell_on_handle()`; after cleaning its screen it calls
`shell_handle()`); rows check `shell_tapped()`, a drag is no tap. A page opened by a button of the settings panel (`shell_open_from_panel`) goes back to it. `apps[]` in
`ui/apps.c`: the first `app_count` are the menu; apps with `.group` (the games) follow and are shown by the
list menu when their owner row ("games") is opened. An app gets `.imu` (accelerometer, g; the QMI8658's gyroscope is left
off on the board) while it is open. The maze's physics is plain C in `ui/maze.c`
(`maze_test` checks it). Small effects for the games are `fx_burst`, `fx_ring` and `fx_peek` (Bib looks in at the end; games.h).
The best scores, the maze's level and its best time per level (bibsim `mazes=`, `$` solves the maze) are one blob (`scores_t` in games.h, NVS `best`), written
only when beaten; bibsim `%<ball>,<ms>,<tower>,<runner>,<maze>`, status `best=…:<writes>`. The menu is a list wheel. Side buttons in an app: top = its main action (an app with
none ignores it, it never leaves), bottom = back. A page worked by tilting, shaking or a tap anywhere says so with
`how_to()` (apps.c, a line that fades); the stopwatch's hint follows its state.
List rows are pre-rendered A8 masks at every size (rows_build/shrink) — never scale
text live, it costs ~45 ms a frame on the board.

**The menu's arrangement** (shell.c `menu_read`): the owner orders the menu in the app (Bib settings → Apps on Bib) or
the panel, moves apps under «Other» (the menu's last row, a group like the games; `apps[]` id `other`) or hides them
(still opened by shortcuts). One line, `<rows>|<other>|<hidden>`: `menu <spec>`, `menu -` (as it came), `menu` (asks) ->
`@A menu <spec>`, NVS `menu`. An app it does not name joins the end of the menu, so new ones show up by themselves. A
new menu app needs its name in the app's `_menuNames` and the panel's `MENU` too. bibsim event `#<spec>`, status `menu=`.

**Pocket lock** (`shell_lock`, a panel button): a see-through layer on `lv_layer_sys` takes every touch; buttons only
raise it; a press that starts on its circle and holds 1.5 s opens. `bib_lock`: no wake or keep-alive from motion or
resting touches, the screen sleeps after 6 s. Not kept across a restart. It also comes by itself (`BIB_F_POCKET`, feature 8,
kept in NVS `feat2`): dark and on the move for 20 s (`bib_carried`).

**Languages** (English by default, Estonian, Russian): never write a user's text straight into a page. On Bib it is a row
of `ui/words.h`, `X(TX_…, "en", "et", "ru")`, read by `tr(TX_…)` (some rows are consecutive and indexed: days, feelings,
weather…); `lang_test` (run by check.py) wants the same %s/%d in all three and only letters the fonts have
(`tools/fonts.sh`: Estonian needs the latin-ext files; Greek, arrows and math come from the full TTFs in assets/fonts). In the app it is `tr('en', 'et', 'ru')` where it is used
(`lib/lang.dart`; Kotlin's own is in `BibLang.kt`), in the panel `T(en, et, ru)` for innerHTML or three `span[lang]` in the
page. The app asks once at its first start, the panel at its first opening; both send `lang en|et|ru` on every
connection and on a change; Bib keeps it (NVS `lang`, `@C` `lang`; `shell_language` rebuilds the screens). Two friends'
Bibs send feelings and games as numbers, so each reads them in its own language. «Спросить» sends `lang` to the Worker
(none: Russian, an older app). bibsim event `=et`, status `lang=`. Release notes (tools/notes.json) are `{ru, en, et}`
(`new` in latest.json stays Russian for older apps); docs/guide is Russian only.

**Look** (`ui/theme.c`): one, «Приборка»; `th->…` colours and fonts, `th_*` helpers for the pages (capitals by `th_label`,
which stops at 92 bytes; `th_text` does not). A page repainted by a flick glides in with `th_slide(page, dir)` (what is `TH_STILL`, the dots,
stays put; deeper comes up, back comes down); a town or a QR code instead slides over the old page whole (`th_cover`: one
picture of the new page, 434 KB of PSRAM while it moves, `LV_USE_SNAPSHOT`; on the board main.c's `slide_out` joins the two pages row by row on the way to the panel, LVGL draws nothing
meanwhile); a pop-up leaves the way it came with `th_pop_out`.

**iPhone** (`ui/phone.c` UI model ↔ `firmware/main/ble.c`, `sim/fakephone.c` in the sim): NimBLE peripheral
advertising as a HID keyboard "Bib"; ANCS notifications/calls, AMS music, CTS time, HID volume-up = camera shutter.
Three connections: the phone, the debug page (whoever writes the debug service within 4 s is the page) and a computer
(it bonds without ANCS/AMS; known computers' addresses are kept in NVS). The computer gets a second HID service,
appended last so the iPhone's cached handles stay valid: mouse + keyboard + media keys, but its report map holds the
keyboard only for the computer's connection (iOS hides its on-screen keyboard if it sees one). Remote app, a
touchpad: the finger moves the pointer, a stroke round the rim = wheel (`WHEEL_SIGN` assumes macOS natural scrolling),
a tap = click, top button = right click (`HOST_RIGHT`), bottom = back. The music app is the phone's only (the computer gets no media keys). The computer's link
is asked for 90..120 ms while Bib is dark (`host_pace`; at 15 ms the chip never light-sleeps; below 13.75 ms the S3's own radio refuses any pace: debug `pace <link> <min> <max> <lat> <timeout>` tries one). The bottom key's release reaches apps as `shell_button_up` (`.button_up`).
A page that cannot work shows `phone_missing()` instead (Bluetooth off, no phone, or no Android app: «Спросить» and
«Где телефон» need the app, told from an iPhone by `PEER_APP`; bibsim `L2` an iPhone, `L3` the app).
In the sim the computer is `fakephone.c` too (event `X0/1/2`, `B<s>` holds the bottom key; the status ends with
`host=… clicks=… mx=… my=… scroll=… media=…`).

**Board display port** (firmware/main/main.c): own LVGL port, DIRECT mode into one PSRAM frame buffer
(RGB565_SWAPPED), flush waits for the panel's TE pulse and streams dirty rows in 8 KB DMA chunks at 80 MHz QSPI;
LVGL on core 0, the face renderer splits rows across both cores (hot loops in IRAM, `-O2`). Bib's canvas is drawn in
the panel's byte order (`face_t.swapped`), so LVGL copies it with a plain memcpy; bibsim's display is RGB565_SWAPPED
too, so the sim runs the same paths. In `face.c` keep libm (`sinf`, `atan2f`, `sqrtf`, `fminf`…) out of per-pixel code:
use `sin_fast`/`atan2_fast`/`sqrt_fast`/`mn`/`mx`.
The status log every 5 s prints fps, render ms, face ms, free internal/PSRAM and the worst frame of those 5 s with
what was on screen (`bib_frame_worst`; also `fw` in `@S`) — check it after visual changes.

**Debug link** (firmware/main/debug.c ↔ tools/bibdebug.*): `@S` JSON status each second over USB (only with a
computer there); over Bluetooth a short `{bat,ch}` every 30 s unless the page sends `status full`, `@H` mood history
(a minute per row, a flash ring in the `storage` partition, survives reboots), text commands in
(`mood`, `react`, `need`, `urge`, `set`, `rare`, `game`, `feat`, `demo`, `hist`, `open`, `btn`…); the knobs go out as
`@K` lines then `@T`. A new branch of the tree needs its `why` text in docs/debug.html and a check in sim/check.py.

**Releases** (`tools/publish.py`): packs `docs/firmware/firmware.js` and `docs/latest.json` from the build; `--app`
also records the built APK (arm64, signed with this computer's debug key - a copy in `backup/`) and prints the
`gh release create --repo maska12271/Bib-KeyPet` command (without `--repo`, gh may pick the upstream). The app
(`BibReleases.kt`) reads latest.json from GitHub Pages: firmware out of firmware.js, itself from the release.
Bump `PROJECT_VER` / `app/pubspec.yaml`'s version before publishing, and write what is new in `tools/notes.json`
(Russian; the app's update window and the panel show it).

**Updates over Bluetooth** (`firmware/main/ota.c`, protocol at its top; characteristic `…000000000020/21`):
the image goes through a ring in PSRAM into the spare slot as it comes, compressed (zlib, unpacked by the ROM's
tinfl; a version that cannot gets it as it is), SHA-256 and a `keypet` description checked; rollback is on (main.c
marks a new version good after 15 s).

**Android music** (`BibMedia.kt`): the phone's active media session -> `track <dur> <pos> <0|1> title|artist`,
`track none`, `mvol <0..100>` (debug.c `app_line` -> `phone_track`, `phone_volume`); Bib's buttons -> the session's controls,
a finger on the music screen's bar (y 250, a knob where it plays) -> `@A seek <s>` -> `seekTo` (Android only; the app sends
the real place back 0.7 s later). The iPhone instead tells its shuffle/repeat modes
(AMS queue entity -> `phone_queue`) and takes «advance» commands (`PHONE_SHUFFLE`, `PHONE_REPEAT`): those buttons show only then.
Music screen buttons y 344 (shuffle/repeat at the ends, y 330); bibsim status `music=<playing>:<s>:<shuffle>:<repeat>`.

**Finding** (`shell_find`, «Где телефон» in phone.c, `BibRing.kt`): app -> `find` / `find stop`; Bib -> `@A found`,
(a button on the settings panel) `@A find_phone` / `@A find_stop` (only the app answers: `findack`, `findover`). While Bib calls, `voice_shout` ignores
volume and night, starting soft and rising over `VOICE_SHOUT_S`. The app's per-app filter is its own (prefs `muted`), Android only; so is «Когда» (prefs `when`: 1 only while the phone is locked or dark).

**Notes** («Заметки», app id `list`: `ui/todo.c`, `BibList.kt`, the panel's card; once the lists): up to 30 named notes of 5,000
letters each (the editors keep to that), 1000 lines and 96 KB of text in all (one pool), each line a box, a bullet,
numbered or plain; sent whole (`list begin`, then per note `list name <name>` and `list item <id> <state> <text>`, state
0/1 a box, 2 text, 3 a bullet, 4 numbered, a longer line going on in `list more <text>` pieces of 360 bytes, none ending
in a space; then `list end`). Bib wraps the note shown once (his font is monospaced) and draws only the rows on screen.
Kept in the
`storage` partition at 1 MB (debug.c: two 128 KB slots in turn, the newest whole one counts, written by the debug task), not NVS (24 KB, nearly
full): the lists' NVS `todo`/`todon` are read once, become notes and are erased. Several notes open on their names (a tap
opens one, bottom key or a flick right back to them, a flick left the next; bibsim `list=notes:<n>`, events `l3`, `l4`,
`l40`, `l4x` an exam's answer). A tick on Bib -> `@A list_done|list_undone <id>`, dirty until `list seen <id>` or the next notes; on connect the
app asks `list ticks` (…`@A list_ticks_end`) before it sends. The
app edits a note like Samsung Notes: + opens it at once, a title and one text, a line's kind being the one character it
starts with (`_NoteController` draws it; Enter goes on with the kind), kept 3 s after the typing stops; the home page
lists the first five; the panel as text (`[ ]`/`[x]` a box, `- ` a bullet, `1. ` numbered). Android only (and the panel).

**«Спросить»** (`ui/ask.c`, `BibVoice.kt`, `BibAsk.kt`, `worker/`): a finger held records, Bib sends `@V` lines (debug.c),
the phone's recognizer makes text, the app sends it to the Cloudflare Worker (it holds the Claude key; each keychain carries
its own key `k1.<address>.<tag>`, written at the factory by `tools/askkey.py`, which the app asks Bib for (`askkey` ->
`@A askkey <key>`), nothing is typed; daily limits per keychain; one web search a question, the answer then ending ` ¦ <site>`, which Bib shows on its own small line; `worker/README.md`), and answers Bib `ask think`, `ask heard <q>`, `ask part <piece>`…, `ask done`
or `ask error <why>` (ask.h; a line to Bib holds 399 bytes over Bluetooth, 199 over the cable). An app that never says
`think` shows the question only. With the app closed the recognizer works only through a foreground service of the
microphone's kind (`BibService`), which Android grants when it is started from the screen: after a phone restart, once
the app is opened. On the answer a drag scrolls, a held finger asks again. The answer is laid out whole and uncovered a word every 100 ms (two boxes of `th->bg` over the label), the text scrolling after it until a finger touches it (status `typed=<bytes>`). A tap on the answer reads it aloud: Bib `@A say`, the app makes a WAV with the phone's voice (`BibSay.kt`, Google's
engine), answers `ask say <bytes>` and streams 16 kHz ADPCM on the update characteristic as `[offset][bytes]` (`@A say
resend <offset>` after a gap, `@A say stop`), or `ask nosay <why>`; it plays as it comes (`voice_stream`, 45 s at most).
bibsim `v0..v8`, status
`ask=… reply=<bytes>@<scrolled> say=…`; the Worker has `npm test`.

**Boba and Biba** (`ui/friend.c`, protocol in friend.h): two Bibs introduced once hear each other's 8-byte marker in
the scan response (ble.c: short listens as `friend_listen` says, no connection). Magic `p` = presence (mood, a feeling,
its ack); `g` = a game (invite/play/off, which game, the newest move, an answer to the other's): noughts and
crosses (`xo`), rock paper scissors and sea battle (`ui/games.c`, with the tower and the rim runner for one). State is repeated, never sent once. In bibsim the other one is `fakephone.c` (events `b e i j c z q`; `qi<k> qa qd qm<v> qr<r>` for games).

**A far friend** (`friend_far*` in friend.h; app `BibFar.kt` + `BibFarWire.kt`, panel `docs/far.js`: the same wire, keep them
alike): the phones carry the same 8-byte markers through a public MQTT broker (broker.hivemq.com, retained, AES-GCM, topic
and key from a 16-letter code both people type). Bib -> phone `@A far <hex>`, phone -> Bib `far on <friend there 0|1>` (again
at least every 150 s), `far off`, `far <hex>`; `far=0|1|2` in the status. A marker heard by radio wins; the reactions to being
near never come from the relay. Nobody types the code: being introduced, the Bibs swap P-256 keys over the radio (`friend_air`,
markers 'k'; the host does the sums: `friend_on_crypto`, the Bluetooth stack's tinycrypt in debug.c, pretend ones in
fakephone.c), keep 10 bytes of secret
and tell the phone as `far` in `@C` (`@A friend` when it changes). A friendship from before keeps the code typed in then. The iPhone side works only while the panel is open. bibsim events `y0|1|2`.

**QR codes** (`ui/qr.c`, app id `qr`): links, Wi-Fi (`WIFI:…`) and contacts (`MECARD:…`) drawn by `lv_qrcode`, black on
a white card, dark around it; up to 8, a name of 32 bytes and 200 bytes of text each (more is too fine to scan). Bib keeps them (NVS
`qr`), the app and the panel ask and send the whole set: `qr list` -> `@A qr <name>|<text>`… `@A qr_end`; `qr begin`,
`qr add <name>|<text>`, `qr end` (the USB line holds 399 bytes for this, as Bluetooth's). The screen stays lit 2 minutes.
bibsim `&0|1|3|4`, status `qr=<shown>/<all>`.

**Gallery** (`ui/gallery.c`, `firmware/main/photos.c`, `BibGallery.kt`, `tools/galpack.py`, app id `gallery`): up to 32 photos on Bib's flash,
each a "blob" (format at the top of `ui/gallery.h`): the app keeps as many pixels as fit a size cap (636 KB all told, long edge 2560 px
at most; quality 82..66, then pixels lowered: a page of text keeps more than a busy photo), and sends a 112 px thumbnail, a 466 px overview and
the full picture as 256 px baseline JPEG tiles. Bib keeps them in the `storage` partition from 2 MB, a 640 KB slot each (its record, a
4 KB sector, written last, so a photo cut short is never one), and decodes with TJpgDec (LVGL's, `LV_USE_TJPGD`; JPEG came out as B, G, R)
straight into the one 466 x 466 frame (434 KB of PSRAM, only while a photo is open). A grid of thumbnails (decoded as the rows
come near, a dozen at most); a tap opens one (the overview); flick sideways for the next. Two fingers zoom it (from the whole photo
to 2x its own pixels, at least 4x the whole; a double tap: its own pixels): main.c reads the CST9217's second finger itself
(`touch_read_two`, the driver reads one) and tells `gal_touch2`; bibsim `2<x>,<y>`/`2u`. While they move, a half-size picture of the
screen is scaled (the quick look); then the sources (the overview while whole, else the tiles) sharpen it, the one nearest the middle
first (`repair()`, a tile a turn). A drag moves the frame in memory at once and clears what it uncovers for `repair()`. Bottom key:
the grid (zoomed or not), then the menu. The link: `gal list` -> `@G item <id> <bytes>`... `@G end <n> <max>`; `gal put <id> <bytes> <crc32>`
-> `@G ready <mtu>`, then `[offset][bytes]` packets on the update characteristic as an update's (ring in PSRAM, `@G ack`/`@G resend`, a
writer that erases and writes a sector at a time; `ble.c` hands the packets to `photos_data` while a photo is coming), `@G done <id>` or
`@G error <battery|full|busy|too-big|exists|memory|flash|damaged|timeout>`; `gal del <id>` -> `@G gone`. Android only (the app keeps its own
thumbnails of what it sent, `filesDir/gallery`). bibsim: `--gallery a.bibp,b.bibp` (the first is the newest; `tools/galpack.py --demo
page|photo|small out.bibp` makes some), `ogallery`, status `gal=<grid|view>:<shown>/<all>:<fit|zoom@x,y*pct>`. Not measured on the board yet:
the time a tile takes (the pan step is every 80 ms), the speed of a full send.

**Alarms** (`ui/alarm.c`, `BibAlarm.kt`): up to 8 kept on Bib (NVS `alm`), edited on Bib (the «Будильник» page: a tap
edits one, its switch switches it) or in the app (the whole set: `alarm begin`, `alarm add <on> <hhmm> <days> <vol> <tune>
<how> <level> <ramp> <limit> [name]`, `alarm end`; `alarm list` -> `@M …` lines and `@M end`; `alarm test <tune> <vol>`;
`@A alarm` when changed on Bib). One rings on `lv_layer_top` over everything (`shell_alarm`: lit, the lock hidden, Bib
covered), louder than night and volume (`voice_alarm`, `voice_tune`: «Биб» in his voice, then 5 real alarm sounds from struck resonators and beeps; `voice_test` writes them to a WAV), until switched off its way (button: top off,
bottom 5 min more ×3; maze; sums); louder each minute, gives up after its limit; the bottom key held 10 s stops any. It
rings only by a real clock (`alarm_clock()`: none after a power loss until the phone sets it; the zone is NVS `tz`).
bibsim `!<hhmm>,<how>[,<level>,<limit>,<days>,<name>]` (`!+…` adds one; Windows turns a Cyrillic name into «?»), `!n<how>…` rings now, status `alarm=… alarms=<on>/<all>`
(`alarm=edit`: the editor is open).
The next one shows at the settings panel's foot instead of the version (`alarm_next()`, a tap opens them; bibsim `pfoot=`);
a timer at work shows at the foot of Bib's face, a ring and the time left (apps.c `tf`, bibsim `tfoot=`).
The timer rings as an alarm does (`alarm_timer`, status `alarm=ring:timer:<s>`): over the page, night and volume (softer at night), bottom or
«+1 min» a minute more, 4 minutes at most, then `00:00` stays at the foot; a snoozed alarm is put aside and comes back (`slept`). Games stand
still under it (`shell_covered()`).

**Calls on Android** (`BibCalls.kt`, app Settings → Phone calls, prefs `calls`, off at first): an `InCallService` that Android 12+
binds for a wearable's companion app, so switching it on asks for a companion association with the watch profile. As on a
watch, Bib shows who is calling, silences it or refuses it; it is answered on the phone (Bib's Bluetooth LE carries no call's
sound, and apps cannot touch it), then his screen goes. Lines `call ring <uid> name|number`, `call over <missed 0|1>`; back
`@A call_decline|call_mute <uid>`. Two big round buttons without words: a struck-out bell at the left (top button), shaking while it rings, still and
dim once silenced (Bib's HID volume-down, which Android takes as «silence the ringer» if it listens to Bib's keys, else the app
puts the phone on vibrate till the ringing ends), red (decline, bottom button) at the right; icons from
`tools/callicons.py`. An iPhone's call that goes away is no missed call: iOS sends its own notification of those (category 2). bibsim `L3 C1`.

**Calendar** («Календарь», app id `cal`: `ui/cal.c`, `BibCalendar.kt`): the phone's events for last month, this one and the next
(`CalendarContract.Instances`, READ_CALENDAR; declined ones left out; calendars switched off in the app, prefs `calOff`),
400 at most, sent whole: `cal begin <from> <to>`, `cal add <start> <end> <allday> <rrggbb> <title>|<place>`, `cal rem <min>…` (that event's reminders), `cal end`,
times as local seconds (an all-day one from its own midnights). Bib answers `@A cal <crc32> <n> r` (r: he shows reminders, else the app sends none; also to `cal sum`, which
the app asks on connect): the CRC-32 of the lines after `cal ` with their `\n`, so the app sends only a set that differs
(again when the phone's calendar changes, and every 15 min while linked). Kept in the `storage` partition at 1.25 MB
(debug.c `kept_t`, two 128 KB slots like the notes'). Bib shows a month grid (any month, flicks; dots in the event's
colour, today ringed; trusts the clock only once `alarm_clock_known()`), a tap a day's list (flicks: days), a tap an
event (flicks: the day's others); top key: today; bottom: back a page. The next timed event within the hour, or one
under way, shows at the foot of Bib's face (over a running timer's). At each of an event's own
reminders a card (`phone_card`, the notifications' banner, a tap the event; not at night or with notifications off; one that
waited 5 min behind a call or alarm is let go), phone near or not; the app then leaves out the calendar app's own notification of it. Android only (the iPhone and the panel: no events).
bibsim `s0|s1|s2|s3|s4` (s4 reminders), status `cal=<page>:<n>:<yyyymm>[:<day>[:<k>]] cfoot= csum=`.

**The day's cards** (`ui/day.c`): once a day each, on Bib's lit face when nothing else goes on (not at night, nor with notifications off):
the morning's forecast (`BIB_F_MORNING`, 5:00-11:00), a walk asked for (`BIB_F_GOAL`, 16:00-20:00, under half of `STEP_GOAL`), the
goal reached. bibsim `^5,<steps>`, status `day=<greeted><asked><reached>`. The app asks `pet more`: `@A pet` then also ends in
`<goal, 0 off> <may be fed> <may play>`.

**Weather** (`ui/weather.c`): a line per town from the phone (the town's name in the app's or panel's language, looked up by its Open-Meteo id) (`weather …`, `weather2 …`, `weather3 …`, `wxcount n`;
format in weather.h), kept in NVS `wx`, `wx1`, `wx2`; a town is one scrolling page (today on a dithered sky wash,
then the hours), a flick sideways the next town; LVGL keeps a drag down at the top for the page, so weather.c
catches that pull-down itself. Notification privacy is chosen in the app and the panel, not on Bib.
bibsim `w1|w2` loads a sample, status `wx=`.

**The Bib app** (`app/`, Flutter; Android first): it talks over the same debug link. That link takes only a paired,
authenticated connection (the code confirmed on Bib with the top button); before pairing the app writes "app" (a web
page "page") to the knock service `…000000000010`/`…11`, so Bib does not take it for the iPhone, and the app's
address is remembered (NVS `apps`) to give Android the mouse-only HID map (no hidden on-screen keyboard). Lines in: `app` (it stands in for the iPhone: `ble_app_phone`,
`phone_link(PHONE_ON)`), `time <unix> <tz_min>`, `note <uid> <hh:mm> <quiet> app|title|text`, `notegone <uid>`;
out: `@A hello`, `@A <phone_command_name> <uid>` for what is done on Bib (dismiss, calls, music).
Also out: `@A input 0|1` (the phone listens to Bib's HID keys, the camera's shutter: Android only after «Ввод» is switched on
for Bib in its Bluetooth settings; ble.c watches the subscription, Bib's camera page and the app's checklist say so) and
`@A askkey <key>` (the answer to `askkey`). The app's screen (lib/main.dart): home = Bib's face, battery, «Где ты?», «Состояние» (sends `pet` every 3 s -> `@A pet
<food> <energy> <fun> <love> <walk> <steps> <asleep>`), then the weather (towns reordered there, the first is the main one) and the notes card; the app's settings
page holds the rest (Bib's own settings, the theme: system/light/dark in prefs `theme`, Спросить, камера, уведомления, друг,
батарея, permissions, updates, version); a manual (common questions, guides). Colours come from the palette `P` (`Pal`,
dark and light): never a fixed white or black for text; icons are drawn by `Ico` (no stock Material icons).

## Board constraints that bite

- Internal RAM is the scarce one (~47 KB free on Bib, 2026-12); allocations ≥ 2 KB go to PSRAM automatically,
  so many small ones (an LVGL object, a draw buffer's header) add up there: group them into one block
  (`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=2048`). Never use `__thread` for buffers (it broke boot).
- Touch, PMU, accelerometer and codecs share one I2C bus: every transfer needs a timeout (the touch panel IO's default is for
  ever; under `ui_lock` one lost answer froze the whole chip).
- No FPU divide/sqrt on the ESP32-S3: avoid them in per-pixel loops (see face.c, the dice rasterizer in apps.c).
- App icons (`doodle_icon`, SDF) take ~175 ms each on the board: `shell_icon()` draws only the one asked for.
- Big LVGL circles/transforms/opacity layers are slow; prefer pre-rendered images (cup, grid background).
- Dark greys in RGB565 tint green; quantize channels to 5 bits (see the dice cup) or use multiples of 8.
- Measure on the board before claiming performance; the sim is not representative.

## Conventions

- Verify visually with bibsim renders (contact sheets via PIL) and keep `sim/check.py` green; extend it when
  adding reactions/apps (`app_ids` list).
- Commit messages in Russian, summary line + short bullet list.
- macOS `seq 1 0` counts down — careful in shell loops building event strings.
