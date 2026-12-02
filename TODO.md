# TODO

Sizes are rough: **S** small, **M** medium, **L** large.

## Done

- [x] **Windows setup**: the simulator builds and its checks run on Windows; firmware builds and uploads from this PC
- [x] **Battery percentage in the menu** (S): next to the battery icon, with a bolt while charging
- [x] **Smoother menu** (M): rows fade from grey to white as they near the middle (no more half-white letters);
  a flick carries the finger's speed and slows down evenly
- [x] **Remove Quick QR and Badge** (M): apps, their web panel settings, saved profile data, their checks
- [x] **Remove Style** (S): the board always uses «Приборка»
- [x] **Settings on the device, like a phone** (L)
  - Flick down on Pip: brightness and volume sliders; toggles for battery saving, sleep timer, Pip's voice,
    do not disturb. Volume (and the care app's mute) is kept after a restart
  - Flick up on Pip: the apps; the list pulled down at its top goes back to Pip
  - Flick right on Pip: notifications (taken out of the app list); a flick left goes back
  - Flick left on Pip: an app picked in the settings («свайп влево»), or nothing; a flick right goes back
    (except the timer and music, which use sideways swipes themselves)
- [x] **Bluetooth name** (S–M): set in the web panel («Имя в Bluetooth»), kept on the keychain; the panel finds it by
  that name. Two keychains: Boba and Biba
- [x] **Notifications open at once** (S): 0.05 s instead of 3.4 s (app icons are drawn one at a time now)
- [x] **D&D dice «Кости»** (L): d4, d6, d8, d10, d12, d20, d100 in 3D with numbers, picked in a picker; one die
  at a time with a running tally of its throws («3 броска: 6+2+19», «всего 27»; a tap starts it over). On the
  board ~27 frames/s while it rolls
- [x] **Reaction game «Реакция»** (S): wait for the green, tap; time in ms, best of the sitting
- [x] **Battery screens** (S): «мало заряда» at 20, 10 and 5 % (once each, wakes the screen); a charging screen when
  the cable goes in
- [x] **Night mode** (S–M): the moon in the settings; 23:00–07:00 by default (hours in the app or the web panel): screen at
  20 %, no sound, no notification pop-ups (they are still kept). Dragging the brightness undoes the dim till morning
- [x] **Pip app for Android** (L, `app/`, Flutter + Kotlin): the phone's notifications and time to Pip, dismiss and
  music back; a background service; Pip's eyes as the icon. The link is paired and encrypted (confirmed on Pip)
- [x] iPhone: the web panel in Bluefy (weather, settings, the update over Bluetooth); it shares the iPhone's own link
- [x] **Weather** (M): the Pip app fetches the forecast (Open-Meteo) for a city and sends it; «Погода» on the keychain
  shows now, today, tomorrow and 24 hours, and still shows tomorrow the day after
- [x] **Torch** (S): the screen at full brightness while it is open; dragging never closes it, a level bar shows
- [x] **Notifications on the screen** (S–M): a bigger list, «удалить все», long titles in two lines
- [x] **Updates over Bluetooth** (L): from the Android app and the web panel, with transfer and installation shown
  separately on the phone and on Pip; a version that does not start is rolled back
- [x] **Updates found by themselves** (M): the app reads the newest versions from GitHub, offers them in a window with
  «Что нового» (skippable), sends Pip's firmware in one tap and updates itself (`tools/publish.py`, `tools/notes.json`)
- [x] **Web panel on a phone** (M): on GitHub Pages; shows nothing until Pip is connected; «Настройки» and
  «Обновление»; the cable only on a computer; its firmware is built from this code
- [x] **More in the app** (S–M): eyes like Pip's that look around, the keychain's battery, night mode hours; no raw log
- [x] **Firmware version on Pip** (S): at the foot of the settings panel
- [x] **Weather while the phone sleeps** (S): the forecast's age is checked on Pip's status too (not yet checked
  overnight)

## Next (picked)

Now
- [x] Choose which apps' notifications reach Pip, in the Android app (app 1.4.0)
- [x] «Найти Пипа» from the app, and «где телефон» on Pip (app 1.4.0, firmware 1.5.0)

Fixes
- [x] Battery drain: a short status every 30 s to the app and the panel; the microphone off with the screen (it kept
  the chip from sleeping); fewer wakeups on the app's link (not yet measured)
- [ ] Android calls do not reach Pip: call notifications are «ongoing», which the app skips (M)
- [x] Android music: the track, its place and the volume on Pip; its buttons drive the playing app (app 1.6.0, firmware 1.7.0)
- [ ] Battery: in use the drain fell from 13–16 to 6–7 %/h, but one mostly dark run still lost 9.9 %/h. Confirm with an
  overnight run in the app's «Батарея брелока», and find what is left (S–M). Suspect: Pip advertises every 30–60 ms
  (NimBLE's default, no interval set in ble.c); slowing it must keep the iPhone reconnecting and the friend's listens
  (120 ms) catching it

Phone and app
- [x] Brightness, sleep timer, Bluetooth name and privacy settings in the Android app (M); reactions too. Not tried on the phone
- [ ] Camera shutter with the Android app: Pip now sends the volume key over the app's link; try it on the phone (S)
- [ ] Calendar: the next event on Pip (M)

Pip
- [ ] Weather affects his mood, or he greets you with the forecast in the morning (S–M)
- [ ] Alarm clock with a wake-up face (M)
- [ ] Daily step goal: he asks for a walk and is happy when it is reached; can be switched off (S–M)

Games
- [ ] Tilt to catch falling things (M)

Boba and Biba
- [x] They notice each other nearby and react: glad, shy, love when held together, jealous when the other is stroked,
  worried when it is sad, lonely when it leaves (BLE marker in the scan response, short listens; not on a device yet)
- [x] Send a feeling from one to the other: the app named after the friend, 8 feelings; waits up to an hour until they
  meet. Introduced once in that app; «Друг рядом» on the web panel switches it off (not on a device yet)

- [x] A far friend: feelings and games through both phones and the internet when not near (app «Друг далеко», the panel's
  «Друг»; one shared code). On Boba + the S25 a feeling from a pretend Biba on a PC arrived and was answered; games and a real Biba not tried. Battery baseline first:
  an overnight run to compare with
- [x] No code to type for a far friend: introduced, the two Pips swap a secret over the radio (no phone needed) and each
  tells its phone. Simulator and the library on a PC only; two keychains not tried. Friends from before introduce once more
- [x] Battery log in the app and the web panel: a chart and the drain per start (app 1.5.0)
- [x] «Спросить», step 1 (speech): hold a finger and speak to Pip; Pip records (16 kHz, 4-bit ADPCM, up to 8 s), sends it
  to the Android app, Android's own recognizer (segmented session: without it, it hears nothing) turns it into Russian
  text, Pip shows it. Works on Boba + the S25 (Android 17). Not on the iPhone.
- [x] Updates over Bluetooth no longer need room for the whole image: it goes to the spare slot as it arrives, through a
  256 KB ring in PSRAM (ota.c), checked before it is booted. Boba 1.11.9 -> 1.12.0 from Chrome on a PC worked (on the
  cable; not yet on battery, nor from an iPhone). Next maybe: resume a broken transfer instead of starting again
- Wi-Fi straight from Pip: tried on Boba (2026-12-01), does not fit as it is. A build with Wi-Fi has 23 KB internal RAM
  free instead of 47, esp_wifi_init fails with ESP_ERR_NO_MEM, and the image (2.55 MB) outgrows the PSRAM an update over
  Bluetooth needs. So «Спросить» goes through a phone
- [x] «Спросить», step 2: Claude Haiku 5.5 answers through a Cloudflare Worker (`worker/`: a password per person, 20 a day
  each, 50 in all); Pip thinks, then shows the question and the answer, scrollable; the last 3 exchanges are remembered
  for 10 minutes. Works on Boba + the S25 (2026-12-01)
- [ ] «Спросить»: still to try on the devices: a follow-up («а почему?»), scrolling a long answer, with the phone locked
  (the call may be held back) (S)
- [ ] «Спросить» on the iPhone web page: speech to text with Whisper on Workers AI, the page open; Pip sends recordings only
  to the Android app or the cable today (M)
- [x] Internal RAM: the menu's ~390 pre-drawn row images each had a small header in internal RAM (~16 KB); now in two
  PSRAM blocks. Boba: 47 KB free on Pip (was 33), 39 KB in noughts and crosses (was 11), back to 47 on Pip (was 19)
- [x] Games with the friend too: rock paper scissors and sea battle (5x5, ships 3+2+2), also with Pip; for one: the
  tower (tap to drop the swinging block) and the rim runner (Pip runs round the edge, tap to jump). Simulator only
- [x] Remote as a touchpad (the presenter's «указка» way is removed): the finger moves the pointer, faster for a
  quick stroke; round the rim scrolls; tap / double tap / tap-and-move = click / double click / drag; bottom = right
  click, held = leave. Not tried with a computer yet
- [x] Noughts and crosses between Boba and Biba: «пип / вдвоём / <друг>» under the board asks the other one; they see a
  card on their screen and answer «Да» (top button) or «Нет» (bottom). Simulator only, not tried on two keychains
- [x] App and Pip both new: the app updates first, then Pip by itself when the new app is opened (works from the update
  after the one that brings it; not tried on the phone)
- [x] Calling Pip: a soft three-note chime that starts quiet and grows over 15 s, the screen breathing between two warm
  colours (not heard on a keychain yet)
- [x] App: the notification picker shows each app's icon and groups them by category (not tried on the phone; check
  where real apps land and add words to PipNotifications.category)
- [x] Forget the friend: a «забыть» button in the «Друг» app, and on the web page
- [x] Web page: up to three lists (ticks both ways), weather for up to three towns, «Позвать Пипа», the friend (tried
  against a pretend Pip only; the iPhone gets it when the page is published)
- [ ] Boba and Biba: reactions to coming close show only with the screen on (decide whether holding them together
  should wake it); set the signal levels from real readings (`friend` on the debug link prints rssi)
- [x] The update over Bluetooth often failed with «Не хватило памяти» (Biba, 1.3, worked on the fourth try): likely
  no ~1.8 MB block of PSRAM in one piece (Boba had 2.4 MB free in all). The image now comes in 64 KB pieces, and the
  menu no longer prepares rows for screens it never lists (0.6 MB). Not yet tried with a real update
- [ ] PSRAM is mostly the menu's rows (2 MB, ~150 KB an app), and `row_mask` / `rows` in shell.c hold 24 apps, which
  is exactly how many there are: raise them before adding one (S)
- [ ] On a computer's cable Pip's USB port disappears a few seconds after the screen goes dark (light sleep is reached
  now): flashing and the log need a button press first. Fix: hold a no-light-sleep lock while the cable gives power (S)

- [x] To-do / shopping list: written in the app, ticked on Pip (app 1.7.0, firmware 1.8.0)
- [x] Weather: up to three towns, swiped on Pip

- [x] Up to three named lists (app 1.8.0, firmware 1.9.0)
- [x] Pocket lock: a panel button; hold the circle to open (firmware 1.9.0)

## Needs checking

- [ ] Boba and Biba on the real devices: introduce them, the signal levels for room / close / touching
  (knobs near_room, near_close, near_touch), a feeling each way, next to the iPhone, the app and the remote; the battery
- [ ] Try on the real devices: the panel in Bluefy on Biba's iPhone (weather, update, notifications while it is open);
  the weather after a night; the camera shutter with the Android phone
- [ ] Keep a copy of `backup/pip-app-signing.keystore` off this PC: without it the app cannot update itself
- [ ] Boba's cracked BOOT button (hardware), if not replaced yet

## Planned

- [ ] **Three languages: English, Estonian, Russian** (L)
  - The app: a language setting in its own settings page, English by default (today everything is Russian).
  - Pip: the same three; the app sends the chosen language to Pip (its texts, the menu, the apps, the notices).
    Pip's fonts must carry Estonian letters (õ ä ö ü š ž: check `tools/fonts.sh`'s ranges) and the 92-byte
    `th_label` limit must still fit the longest of the three.
  - «Спросить»: the phone's recognizer listens in that language and the Worker answers in it (its `SYSTEM` prompt
    gets the language; the answer stays drawable by Pip's fonts).
  - The web panel and the release notes (`tools/notes.json`) in the three as well.
- [x] **The app's new look**: built from the canvas «Pip app — new design» (Claude artifact): home with Pip, weather and
  lists; one app settings page; the manual; light, dark or as the system. Left: the language choice (above), and the
  design's font (Onest) is not bundled yet: the app uses the phone's own.

- [ ] **More settings** (pick)
  - Pip's reactions: shake, blow, sleep face down, bangs, charging = food (today only on the web panel) (S)
  - Set the time and date by hand, for when there is no iPhone (M)
  - About: Bluetooth name, battery %, free memory (the version is shown already) (S)
  - Restart, and reset Pip to a newborn (needs a confirm) (S)
- [ ] **Clearer buttons** (M–L)
  - Rule: top = select / action, bottom = back.
  - Show a short label next to a button wherever it does something else.
  - Exceptions to decide: Pip's screen (top = menu, bottom = meet), timer and stopwatch (bottom = reset),
    calls (bottom = decline), camera (bottom = cancel countdown), remote (bottom = previous slide / scroll).
  - The settings panel is touch only today: give it a way with the buttons too.
  - Both buttons are on the right edge, top one higher (check label positions on the real board).

## Ideas (not decided)

Two Pips
- How they talk: **Bluetooth LE, not ESP-NOW** (decided for now)
  - ESP-NOW needs the Wi-Fi driver: a big share of the ~49 KB of free internal RAM (to measure), and its radio must
    stay on to hear the other Pip, which drains the battery; it also shares the radio with the iPhone link
  - BLE is already running: each Pip can put a small marker (who it is, its mood) in its broadcast and listen for the
    other's in short scans; the signal strength says how close it is. No pairing needed
  - Room: the advertising packet is full (flags, HID, appearance, name); the scan response has ~13 bytes free for
    manufacturer data, or use extended advertising
  - ESP-NOW is faster and reaches further: worth trying only if a two-Pip game needs it
- [ ] Each Pip its own eye colour, so Boba and Biba look different (S–M)

Everyday
- [ ] Pomodoro mode in the timer, with Pip reacting to work and breaks (S–M)
- [ ] Hide or reorder menu apps from the settings (M)

Fun
- [ ] Spirit level using the motion sensor (S)
- [ ] A memory game (Simon): Pip shows a sequence of moods and sounds, repeat it (M)
- [ ] Pip's diary: his moods of the last days on the device (the history is already kept) (M)

Bigger
- [ ] iPhone version of the app (L; the unused `app/ios` scaffold is removed, `flutter create --platforms ios .` brings it back): Flutter screens reused, Bluetooth in Swift, built on GitHub's Macs; installed
  with a free Apple ID (renewed every 7 days) or TestFlight ($99 a year). Later
- [ ] English / Russian language switch (L)
- [ ] Wi-Fi features: automatic time, weather that changes Pip's mood (L, costs battery)
