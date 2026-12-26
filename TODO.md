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
  - Flick down on Bib: brightness and volume sliders; toggles for battery saving, sleep timer, Bib's voice,
    do not disturb. Volume (and the care app's mute) is kept after a restart
  - Flick up on Bib: the apps; the list pulled down at its top goes back to Bib
  - Flick right on Bib: notifications (taken out of the app list); a flick left goes back
  - Flick left on Bib: an app picked in the settings («свайп влево»), or nothing; a flick right goes back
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
- [x] **Bib app for Android** (L, `app/`, Flutter + Kotlin): the phone's notifications and time to Bib, dismiss and
  music back; a background service; Bib's eyes as the icon. The link is paired and encrypted (confirmed on Bib)
- [x] iPhone: the web panel in Bluefy (weather, settings, the update over Bluetooth); it shares the iPhone's own link
- [x] **Weather** (M): the Bib app fetches the forecast (Open-Meteo) for a city and sends it; «Погода» on the keychain
  shows now, today, tomorrow and 24 hours, and still shows tomorrow the day after
- [x] **Torch** (S): the screen at full brightness while it is open; dragging never closes it, a level bar shows
- [x] **Notifications on the screen** (S–M): a bigger list, «удалить все», long titles in two lines
- [x] **Updates over Bluetooth** (L): from the Android app and the web panel, with transfer and installation shown
  separately on the phone and on Bib; a version that does not start is rolled back
- [x] **Updates found by themselves** (M): the app reads the newest versions from GitHub, offers them in a window with
  «Что нового» (skippable), sends Bib's firmware in one tap and updates itself (`tools/publish.py`, `tools/notes.json`)
- [x] **Web panel on a phone** (M): on GitHub Pages; shows nothing until Bib is connected; «Настройки» and
  «Обновление»; the cable only on a computer; its firmware is built from this code
- [x] **More in the app** (S–M): eyes like Bib's that look around, the keychain's battery, night mode hours; no raw log
- [x] **Firmware version on Bib** (S): at the foot of the settings panel
- [x] **Weather while the phone sleeps** (S): the forecast's age is checked on Bib's status too (not yet checked
  overnight)

## Improvement plan (review of 2026-12-21, in this order)

Found by reading the code and trying every page in the simulator; nothing here was tried on a keychain.

- [x] **0. Clean-up**
  - [x] The old Games page (nothing could open it) and the two eye styles no mood used (spiral, square)
  - [x] One tilt code for the ball, the maze and the alarm's maze (it was written three times)
  - [x] Coin and dice under «Toys», a row of the games (undone 2026-12-23: the owner wants them in the games' own list)
- [x] **1. Exits and accidental taps** (M; in the simulator, to be tried on a keychain)
  - [x] One way back everywhere: a pull down from the top goes back one step, the handle at the top shows it. By touch there
    was no way out of: the calendar (month, day, event), Ask, Music, Reaction, Torch, the alarm list and editor, Remote,
    and the notifications opened from a pop-up. Boba's bottom button is cracked, so there it matters most
  - [x] An event opened from Bib's face goes straight back to his face
  - [x] Remote: the same pull, straight down from the handle; the rim still scrolls
  - [x] Left on the button, a pull would be in the way: the alarm editor (its wheels are there); the gallery and the care
    page keep their flicks
  - [x] Settings panel -> Torch, Find phone, Bluetooth, About, the alarms: back to the panel, not to Bib's face or the menu
  - [x] A drag up or down on a short list must not open the row under the finger (alarms, a calendar day)
  - [x] Tower and runner: the pull that leaves must not drop a block or jump first
- [x] **2. Timer** (S-M; in the simulator, to be tried on a keychain)
  - [x] Rings until it is stopped, like the alarm (4 minutes at most, then 00:00 stays under his face), over the page: a game
    stands still under it. At night and with the volume at 0 it rings too, at night softer
  - [x] Quick choices: 1, 3, 5, 10 minutes
- [x] **3. Saved scores and small bugs** (S-M; in the simulator, to be tried on a keychain)
  - [x] Best scores (ball, reaction, tower, runner) and the maze's level survive a restart (NVS is nearly full: one small blob)
  - [x] Ball: a rim touch or a heart in the very moment the time runs out restarts the round or adds a point after «game over»
  - [x] Sound meter: two empty boxes instead of «--» with the microphone off (the big digits' font has no dash)
  - [x] Magic 8 ball: the hint covers a quick answer
  - [x] Rock paper scissors: «Scissors» / «Ножницы» barely fit; tic-tac-toe: the bottom chips touch the round edge
  - [x] Alarm editor: the bottom button drops the changes without a word
  - [x] Sea battle redraws 10 times a second with nothing happening; the care page twice a second (battery)
  - [x] Panel: old texts («about two minutes» for an update, «what's new (in Russian)», awake while the timer is open)
- [x] **4. Page slides** (M; measured on Boba: a slide gets about 6 frames on the calendar, 4-5 on a QR code; weather to be looked at by hand)
  - [x] Calendar months, days, events; notes; QR codes; weather towns: a short slide the way of the flick (towns and codes since step 5: the whole page slides over the old one, about 60 frames a second on Boba)
  - [x] Pop-ups slide away as they came; the alarm switch and the notes' boxes move instead of jumping
- [x] **5. Game animations** (M; not measured on the board yet)
  - [x] Tic-tac-toe: marks drawn in, a line through the three; rock paper scissors: fists shake, then the reveal
  - [x] Sea battle: a splash, a hit, a ship going down; ball: a burst and a sound for a heart, a proper end at the rim
  - [x] Maze: a small celebration, the time and the best time
  - [x] Bib peeks into the games and reacts to a win or a loss; «z» letters while he sleeps
- [x] **6. Improvements** (S-M each; simulator only, the app's buttons not tried on the phone)
  - [x] Clock: the date and the weekday in place of the digital time (it only repeated the hands)
  - [x] App, Stats: Feed and Play buttons (grey when he is full or tired; firmware from before never says so)
  - [x] The daily step goal and the morning weather greeting (both under «Next» below)

## Next (picked)

Now
- [x] Choose which apps' notifications reach Bib, in the Android app (app 1.4.0)
- [x] «Найти Биба» from the app, and «где телефон» on Bib (app 1.4.0, firmware 1.5.0)

Fixes
- [x] Battery drain: a short status every 30 s to the app and the panel; the microphone off with the screen (it kept
  the chip from sleeping); fewer wakeups on the app's link (not yet measured)
- [x] Phone calls on Bib with Android (switched on in the app; Android 12+): who calls, silence, decline; answered on the
  phone (2026-12: «answer» taken off, Bib cannot carry the sound). Not WhatsApp and the like
- [x] Android music: the track, its place and the volume on Bib; its buttons drive the playing app (app 1.6.0, firmware 1.7.0)
- [ ] Battery (2026-12-10, `backup/boba-battery-2026-12-10.csv`): the gauge's percent is not to be trusted (it fell 59 -> 20 % in 3 h
  at a steady drain), so compare hours between the same voltages: dark, 3.97 -> 3.80 V took 8.0 h and 3.80 -> 3.64 V 3.0 h, so a
  whole charge lasts roughly 18-20 h dark, at 80 % asleep and 26 wakeups/s. Built, not measured yet: the pocket lock by itself, and
  the app's link slower while dark (latency 9). Next, in this order:
  - [x] 1. The panel's own sleep (0x10) while dark, and its task no longer waking the chip 20 times a second (it was most of the 26).
    On Boba since 2026-12-24: that task now wakes once a second, three wakes by button logged no crash. The owner says he lights up well
    (touch, button, lifting). Measured by an unplugged night (`backup/boba-battery-2026-12-26.csv`, 10.7 h dark): 99 -> 82 % in
    ~9.6 h against 7.8 h on 1.20.1 (about a quarter longer), 12 wakeups/s against 26, asleep 84 %; only the top, 4.10 -> 3.94 V
    (the pocket lock and latency 9 in it gained nothing: 3.90 -> 3.64 V 8.9 h, 9.1 h before; `pwr 15` switches this step off)
  - [ ] 2. Which AXP2101 rails and chips can sleep or go off while dark. The schematic (2026-12-26): only DCDC1 (3.3 V: the chip,
    flash, panel, touch, accelerometer, codecs' digital side, amplifier) and ALDO1 (the codecs' analog side) go anywhere; DCDC2-4,
    ALDO2-4, BLDO1-2, CPUSLDO, DLDO1-2 are on and feed nothing. On Boba since 2026-12-26: those off for good; the touch chip asleep
    while dark in the pocket lock or face down (`pwr 31` switches that off; on a table it stays on, a tap wakes him).
    ALDO1 stays: off, the codecs could pull the shared I2C lines down. Left: a night face down against
    `backup/boba-battery-2026-12-26.csv`
  - [ ] 3. Lit time
- [x] **Animations** (M; asked 2026-12-24). Small, cheap changes only: nothing hard to build or slow on the board
  - [x] The tongue: he leans back and throws himself after it, it shoots out fast, sticks, comes back slack; food shrinks into
    him instead of vanishing (from your hand too); no blink meanwhile; the laser and the bubbles share it. On Boba since 2026-12-24
  - Looked over frame by frame (feeding, toys, gagging, hiccups, wishes, a drop, poke, stroke, sleep, waking, charging). Worth doing:
  - [x] The ball rolls as it goes (on Boba a refresh took ~31 ms with the toys out, 23-29 without: one short game; the owner says it looks good)
  - [x] Falling asleep: two heavy droops first (3 s; put face down he just shuts his eyes), a «z» only once they are shut
  - [x] Crumbs while he chews, in the colours of what he eats
  - [x] Gloomy (the rain) was slow on the board: ~100 ms a face frame against ~50, single ones up to 440 ms (2026-12-24; so in older logs
    too). The rain kept the eyes at full speed: now they rest as in other calm moods; half the drops, longer, 25 steps a second.
    On Boba: a face frame 102-137 -> ~50 ms, the worst 191-440 -> 71-108 ms, a refresh ~26 -> 9-13 ms

Phone and app
- [x] Brightness, sleep timer, Bluetooth name and privacy settings in the Android app (M); reactions too. Not tried on the phone
- [x] Camera shutter with the Android app: Bib sends the volume key over the app's link; works on the S25 (2026-12-10)
- [x] Calendar on Bib: the phone's events for last month, this one and the next (Android, calendars picked in the app), a month
  grid on Bib, a day's list, an event's card, the next event within the hour at the foot of his face (tap: the event;
  the timer's line under it: the timer). Works on Boba + the S25 (firmware 1.35.0, app 1.28.0)
- [x] Calendar reminders as on the phone: a card on Bib when an event's own reminder (1 day, 1 hour before...) comes,
  read from CalendarContract.Reminders (S–M). Works on Boba + the S25 (2026-12-10)

Bib
- [x] He greets you with the forecast in the morning (5:00-11:00, once, `ui/day.c`; can be switched off). Simulator only
- [x] Alarm clock with a wake-up face: built (see «Alarm clock» under Planned)
- [x] Daily step goal, 5000: he asks for a walk (16:00-20:00, under half made) and is happy when it is reached; can be
  switched off. Simulator only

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
- [x] No code to type for a far friend: introduced, the two Bibs swap a secret over the radio (no phone needed) and each
  tells its phone. Simulator and the library on a PC only; two keychains not tried. Friends from before introduce once more
- [x] Battery log in the app and the web panel: a chart and the drain per start (app 1.5.0)
- [x] «Спросить», step 1 (speech): hold a finger and speak to Bib; Bib records (16 kHz, 4-bit ADPCM, up to 8 s), sends it
  to the Android app, Android's own recognizer (segmented session: without it, it hears nothing) turns it into Russian
  text, Bib shows it. Works on Boba + the S25 (Android 17). Not on the iPhone.
- [x] Updates over Bluetooth no longer need room for the whole image: it goes to the spare slot as it arrives, through a
  256 KB ring in PSRAM (ota.c), checked before it is booted. Boba 1.11.9 -> 1.12.0 from Chrome on a PC worked (on the
  cable; not yet on battery, nor from an iPhone). Next maybe: resume a broken transfer instead of starting again
- Wi-Fi straight from Bib: tried on Boba (2026-12-01), does not fit as it is. A build with Wi-Fi has 23 KB internal RAM
  free instead of 47, esp_wifi_init fails with ESP_ERR_NO_MEM, and the image (2.55 MB) outgrows the PSRAM an update over
  Bluetooth needs. So «Спросить» goes through a phone
- [x] «Спросить», step 2: Claude Haiku 5.5 answers through a Cloudflare Worker (`worker/`: a password per person, 20 a day
  each, 50 in all); Bib thinks, then shows the question and the answer, scrollable; the last 3 exchanges are remembered
  for 10 minutes. Works on Boba + the S25 (2026-12-01)
- [ ] «Спросить»: still to try on the devices: a follow-up («а почему?»), scrolling a long answer, with the phone locked
  (the call may be held back) (S)
- [ ] «Спросить» on the iPhone web page: speech to text with Whisper on Workers AI, the page open; Bib sends recordings only
  to the Android app or the cable today (M)
- [x] Internal RAM: the menu's ~390 pre-drawn row images each had a small header in internal RAM (~16 KB); now in two
  PSRAM blocks. Boba: 47 KB free on Bib (was 33), 39 KB in noughts and crosses (was 11), back to 47 on Bib (was 19)
- [x] Games with the friend too: rock paper scissors and sea battle (5x5, ships 3+2+2), also with Bib; for one: the
  tower (tap to drop the swinging block) and the rim runner (Bib runs round the edge, tap to jump). Simulator only
- [x] Remote as a touchpad (the presenter's «указка» way is removed): the finger moves the pointer, faster for a
  quick stroke; round the rim scrolls; tap / double tap / tap-and-move = click / double click / drag; bottom = right
  click, held = leave. Not tried with a computer yet
- [x] Noughts and crosses between Boba and Biba: «биб / вдвоём / <друг>» under the board asks the other one; they see a
  card on their screen and answer «Да» (top button) or «Нет» (bottom). Simulator only, not tried on two keychains
- [x] App and Bib both new: the app updates first, then Bib by itself when the new app is opened (works from the update
  after the one that brings it; not tried on the phone)
- [x] Calling Bib: a soft three-note chime that starts quiet and grows over 15 s, the screen breathing between two warm
  colours (not heard on a keychain yet)
- [x] App: the notification picker shows each app's icon and groups them by category (not tried on the phone; check
  where real apps land and add words to BibNotifications.category)
- [x] Forget the friend: a «забыть» button in the «Друг» app, and on the web page
- [x] Web page: up to three lists (ticks both ways), weather for up to three towns, «Позвать Биба», the friend (tried
  against a pretend Bib only; the iPhone gets it when the page is published)
- [ ] Boba and Biba: reactions to coming close show only with the screen on (decide whether holding them together
  should wake it); set the signal levels from real readings (`friend` on the debug link prints rssi)
- [x] The update over Bluetooth often failed with «Не хватило памяти» (Biba, 1.3, worked on the fourth try): likely
  no ~1.8 MB block of PSRAM in one piece (Boba had 2.4 MB free in all). The image now comes in 64 KB pieces, and the
  menu no longer prepares rows for screens it never lists (0.6 MB). Not yet tried with a real update
- [x] PSRAM is mostly the menu's rows (2 MB, ~150 KB an app); `APPS_MAX` in shell.c is 40 now, 35 apps are in `apps[]`:
  raise it again before it is full
- [x] On a computer's cable Bib's USB port disappeared after the screen went dark: main.c now holds a no-light-sleep lock
  (`usb_power`) while the cable gives power

- [x] To-do / shopping list: written in the app, ticked on Bib (app 1.7.0, firmware 1.8.0)
- [x] Weather: up to three towns, swiped on Bib

- [x] Up to three named lists (app 1.8.0, firmware 1.9.0)
- [x] Pocket lock: a panel button; hold the circle to open (firmware 1.9.0)

## Needs checking

- [ ] Boba and Biba on the real devices: introduce them, the signal levels for room / close / touching
  (knobs near_room, near_close, near_touch), a feeling each way, next to the iPhone, the app and the remote; the battery
- [ ] Try on the real devices: the panel in Bluefy on Biba's iPhone (weather, update, notifications while it is open);
  the weather after a night
- [ ] Keep a copy of `backup/pip-app-signing.keystore` off this PC: without it the app cannot update itself
- [ ] Boba's cracked BOOT button (hardware), if not replaced yet

## Planned

- [ ] **Put Bib Shop into the repository** (S, later): `tools/bibshop.py` and `tools/bibshop.bat`, with its paragraph in
  `CLAUDE.md`. Kept only on the owner's PC for now (decided 2026-12-07), because the GitHub repository is public

- [ ] **«Спросить», next** (decided 2026-12-07), in this order
  - [x] 1. The answer comes in a word at a time on Bib (simulator only, not on a keychain yet)
  - [x] 2. Speech to text in the Worker: tested, **not switching** (2026-12-07, 9 questions spoken into Boba, in
    `out/whisper/`): the S25's recognizer got 9/9; Whisper large v3 turbo on Workers AI en 3/3, ru 3/3, et 1/3 (a prompt
    did not help); Deepgram nova-3 there has no Estonian. The phone's recognizer stays; check it for each new language
  - [ ] 3. Web search (Claude's tool, `max_uses` 1; $0.01 a search): raise the Worker's 12 s timeout, change the prompt's
    «no internet», show the source's name under the answer (S–M). Works on Boba; the name on its own small line since firmware 1.26.0;
    deployed 2026-12-07, not tried on Bib yet. Later maybe: the app sends the weather town, so «weather
    tomorrow» needs no town named
  - [ ] 4. A spoken answer: tap it to hear it. Built 2026-12-07 with the phone's own voice (free; decided instead of a
    paid service in the Worker), not tried on Bib yet: is it clear on that speaker, is there an Estonian voice? (L)
- [ ] **Idea: open an answer's source on the phone** (S–M): a tap on the site's name under an answer on Bib opens that
  page in the phone's browser. The Worker would send the full link too (only the name today), the app keeps it and Bib
  asks to open it
- [ ] **«Спросить», limits and paying, before selling** (not built yet; costs are estimates, not measured)
  - Drop the 50-a-day limit for all keychains together; count per keychain: questions, searches, spoken answers
  - First month from the keychain's first question: 600 questions (20 a day), 100 searches, 300 spoken (about $1.60 at most).
    Factory testing must not start it (a way to reset a keychain)
  - Then free: 30 questions a month, no search, 30 spoken (about $0.04)
  - Paid: 300 questions, 40 searches, 150 spoken a month (about $0.70 at most): €10 a year or €3 for 3 months, paid
    once, no auto-renewal; a payment page that carries the keychain's id, Stripe tells the Worker «paid until»
  - Log real tokens and searches per keychain; a spend limit in the Claude Console, budget alerts at Google; show what is
    left on Bib or in the app
  - Say on the box and the shop page what is free and for how long (name a period, e.g. 2 years)

- [x] **Three languages: English, Estonian, Russian** (L; done: see Languages in CLAUDE.md)
  - The app: a language setting in its own settings page, English by default (today everything is Russian).
  - Bib: the same three; the app sends the chosen language to Bib (its texts, the menu, the apps, the notices).
    Bib's fonts must carry Estonian letters (õ ä ö ü š ž: check `tools/fonts.sh`'s ranges) and the 92-byte
    `th_label` limit must still fit the longest of the three.
  - «Спросить»: the phone's recognizer listens in that language and the Worker answers in it (its `SYSTEM` prompt
    gets the language; the answer stays drawable by Bib's fonts).
  - The web panel and the release notes (`tools/notes.json`) in the three as well.
- [x] **The app's new look**: built from the canvas «Bib app — new design» (Claude artifact): home with Bib, weather and
  lists; one app settings page; the manual; light, dark or as the system. Left: the language choice (above), and the
  design's font (Onest) is not bundled yet: the app uses the phone's own.

- [x] **Smaller updates over Bluetooth** (M–L). Steps 1 and 2 are done: the image is sent zlib-packed (an update took 32 s for
  1.6 MB on the S25, 2026-12-06), so step 3 (delta patches) is **dropped** unless the image grows a lot. Measured 2026-12-05: the 1.6 MB image deflates to 947 KB (59 %); a bsdiff
  patch from 1.20.1 to 1.21.0 (that day's real changes) is 56 KB (3.5 %): at 1.20.1's 11 KB/s about 5 s instead of 2 min 25 s
  Order (decided 2026-12-05): 1, then 2, then 3 on top of it. If one update after step 1 already takes under a minute, leave 3
  for later and build an app instead
  1. Measure first what the 1.21.0 link settings gave (15–20 ms, 2M, MTU 247, no face drawing): Boba on USB for his log
     and the phone at the same time. If the link is fast already, steps 2 and 3 matter less
  2. Compressed image: `tools/publish.py` deflates it; `ota begin` gets the packed size, the raw size and the SHA of the
     raw image; `ota.c` inflates as it comes (the zlib already in the project, `espressif__zlib`) and writes sectors
     as now; the SHA and the `keypet` check stay on the raw image. About 41 % fewer bytes always. An older firmware
     cannot unpack: Bib says so in `@C` and the app/panel send it the whole image once
  3. Delta: `publish.py` keeps every published image (`backup/images/<ver>.bin`, out of git) and makes patches from the
     last few versions to the new one (bsdiff, its three streams repacked with zlib so Bib needs no bzip2), in
     `docs/firmware/`. `ota.c` applies a patch reading its own running slot (`esp_partition_read`) and writing the
     spare one, no RAM for the old image. The app asks Bib which image it runs (the SHA the app shows already,
     «1.20.1 · 96c2f1d5») and takes the patch with that base, else the whole (packed) image. The result is checked
     against the new image's SHA, so a wrong base can never install. The panel only picks the file and sends it
  - Small changes shrink 90–97 %; a big one (an LVGL or SDK upgrade, the fonts) makes a patch near full size: then the
    packed image is sent. Builds are not reproducible, so a base must be the exact binary that was published
- [x] **Alarm clock** (L): phases 0 and 1 are built and tried (alarms on Bib and in the app, the button, the maze, the sum,
  `overslept` in the mood tree, the next one at the panel's foot). Open from it, later: shake / steps as a way to switch off,
  the check-back, the panel, the history, the evening notice. The design as it was talked through, 2026-12-05: Bib's app «Будильник» and a
  new «Будильники» card in the Android app, above the lists
  - An alarm: on/off, time, days (every day, weekdays, weekend, chosen weekdays, or once), volume (5 steps), a tune (6, made
    like Bib's voice: no samples), how it is switched off, a name. Up to 8, kept in NVS `alm`. Local time, so a trip's
    time zone moves it. A missed one (Bib was off at that time) is shown, not rung later than 5 min after
  - The ring ignores night mode and Bib's own volume (night is exactly when it matters), wakes the screen (at least 60 %
    bright), breaks the pocket lock, and lies over every page like the update notice. It comes in softly and rises if
    asked («плавно», 30 s). New `voice_alarm(tune, vol, ramp)` next to `voice_shout`
  - Ways to switch it off, one per alarm. First version (decided 2026-12-05): the button (top = off, bottom = 5 min more,
    three times at most), the maze (tilt the ball out, a new maze each time: `maze.c`; 5/7/9 cells) and a sum (four
    answers, near misses among them; easy a+b, medium a×b, hard a×b+c; a wrong one brings a new sum, and 1/2/3 right in a
    row are needed). Later: shake N times (20/40/70), walk N steps (15/30/60, Bib carried off the table: `imu.c`)
  - Not solved: the tune goes on and gets louder (a step every minute), a new maze after a miss. After the limit (10 min by
    default, 5–30) he gives up and sulks; a hold of both buttons for 5 s is the emergency stop. After a win an optional
    check-back: no 15 steps in 5 min and it rings again
  - Bib: a new `overslept` aftertaste in the mood tree (grumpy when it took long or was snoozed), a yawn and wide eyes
    when it starts; the settings panel shows the next alarm
  - Wire: `alarm begin`, `alarm set <id> <on> <hhmm> <days> <vol> <tune> <how> <level> <ramp> <name>`, `alarm end`;
    `alarm test <tune> <vol>` (the app's play button, the user's own tap); in `@C` and `@A alarm` when changed on Bib; later
    `@A alarm_done <id> <how> <secs>` for a «за сколько встал» history. The same wire in the web panel (later)
  - Android app: a card with the next alarm («завтра 07:30, через 8 ч 20 мин») and a row per alarm (time, days, how, a
    switch); a page to edit one; an evening notice when an alarm is set and Bib is under 30 %
  - Risks: Bib has no real alarm backup. After a restart his clock is 1970 until the phone connects, so the board's RTC
    (on the I2C bus, not read yet) should be read at boot and set on every sync; the alarms say «время не получено» until
    then. Powered off or dead = no alarm: say so in the app
  - Phases: 0 read the board's RTC (the clock survives a restart); 1 the alarms, the app card and page, tunes, the
    button, the maze and the sum, louder while unsolved, the limit and the emergency stop (L); 2 shake, steps, the
    check-back (M); 3 the panel, the history, the evening notice (S–M)
  - Built 2026-12-05 (phases 0 and 1, not yet on the board): there is no RTC chip (I2C: only the codec, PMU, mics,
    touch, IMU), so the clock survives a soft restart through IDF's RTC registers and the time zone is kept in NVS `tz`;
    after a power loss nothing rings until the phone sets the time (`alarm_clock()`). `ui/alarm.c`, the wire as
    `alarm begin|add|end|list|test|now` (`add` in place of `set <id>`: the set is sent whole, in order), `@M` lines back.
    The emergency stop is the bottom button held 10 s (the top one is the PMU's and tells no release). Still open from
    this entry: `overslept` in the mood tree, `@C`, the yawn (the next alarm at the settings panel's foot is done, firmware 1.23.0,
    with a running timer's ring and time at the foot of Bib's face)
  - Changed after the first try on Boba (2026-12-06, firmware 1.22.0, app 1.18.0): the tunes are now «Биб» plus five real
    alarm sounds (struck resonators and beeps in `voice.c`, no samples); Bib's list shows the week's days (lit ones) and a
    small icon of the way, a tap on a row edits, a tap on its switch toggles; the name is in the editor and beside the clock
    while it rings; the app's choices are equal tiles (no checkmarks) with the name field on top and an «unsaved changes» ask
- [ ] **More settings** (pick). Done: About (name, battery, version) and a restart, in Bib's settings; the rest is open
  - Bib's reactions: shake, blow, sleep face down, bangs, charging = food (today only on the web panel) (S)
  - Set the time and date by hand, for when there is no iPhone (M)
  - About: Bluetooth name, battery %, free memory (the version is shown already) (S)
  - Restart, and reset Bib to a newborn (needs a confirm) (S)
- [ ] **Clearer buttons** (M–L)
  - Rule: top = select / action, bottom = back.
  - Show a short label next to a button wherever it does something else.
  - Exceptions to decide: Bib's screen (top = menu, bottom = meet), timer and stopwatch (bottom = reset),
    calls (bottom = decline), camera (bottom = cancel countdown), remote (bottom = previous slide / scroll).
  - The settings panel is touch only today: give it a way with the buttons too.
  - Both buttons are on the right edge, top one higher (check label positions on the real board).

## Ideas (not decided)

Two Bibs
- How they talk: **Bluetooth LE, not ESP-NOW** (decided for now)
  - ESP-NOW needs the Wi-Fi driver: a big share of the ~49 KB of free internal RAM (to measure), and its radio must
    stay on to hear the other Bib, which drains the battery; it also shares the radio with the iPhone link
  - BLE is already running: each Bib can put a small marker (who it is, its mood) in its broadcast and listen for the
    other's in short scans; the signal strength says how close it is. No pairing needed
  - Room: the advertising packet is full (flags, HID, appearance, name); the scan response has ~13 bytes free for
    manufacturer data, or use extended advertising
  - ESP-NOW is faster and reaches further: worth trying only if a two-Bib game needs it
- [ ] Each Bib its own eye colour, so Boba and Biba look different (S–M)

Everyday
- [ ] Pomodoro mode in the timer, with Bib reacting to work and breaks (S–M)
- [x] Hide or reorder menu apps from the settings (M): done, in the app, the panel and on Bib («Other», hidden apps)

Fun
- [ ] Spirit level using the motion sensor (S)
- [ ] A memory game (Simon): Bib shows a sequence of moods and sounds, repeat it (M)
- [ ] Bib's diary: his moods of the last days on the device (the history is already kept) (M)

Bigger
- [ ] iPhone version of the app (L; the unused `app/ios` scaffold is removed, `flutter create --platforms ios .` brings it back): Flutter screens reused, Bluetooth in Swift, built on GitHub's Macs; installed
  with a free Apple ID (renewed every 7 days) or TestFlight ($99 a year). Later
- [x] English / Russian language switch (L): done as the three languages above
- Wi-Fi features: automatic time, weather that changes Bib's mood: **dropped**, Wi-Fi does not fit (see 2026-12-01 above); the
  phone brings time and weather
