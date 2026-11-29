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
- [x] **Night mode** (S–M): the moon in the settings; 23:00–07:00 by default (hours on the web panel): screen at
  20 %, no sound, no notification pop-ups (they are still kept). Dragging the brightness undoes the dim till morning
- [x] **Pip app for Android** (L, `app/`, Flutter + Kotlin): the phone's notifications and time to Pip, dismiss and
  music back; a background service; Pip's eyes as the icon. The link is paired and encrypted (confirmed on Pip)
- [x] iPhone: the web panel in Bluefy (weather, settings, the update over Bluetooth); it shares the iPhone's own link
- [ ] iPhone version of the app (needs a Mac or a cloud build): weather in the background
- [x] **Weather** (M): the Pip app fetches the forecast (Open-Meteo) for a city and sends it; «Погода» on the keychain
  shows now, today, tomorrow and 24 hours, and still shows tomorrow the day after
- [x] **Torch** (S): the screen at full brightness while it is open; dragging never closes it, a level bar shows

## Planned

- [ ] **More settings** (pick)
  - Pip's reactions: shake, blow, sleep face down, bangs, charging = food (today only on the web panel) (S)
  - Notifications: shown / hidden until opened / off (S)
  - Set the time and date by hand, for when there is no iPhone (M)
  - About: Bluetooth name, firmware version, battery %, free memory (S)
  - Forget paired phone and computers (exists in the Bluetooth app) (S)
  - Restart, and reset Pip to a newborn (needs a confirm) (S)
- [ ] **Clearer buttons** (M–L)
  - Rule: top = select / action, bottom = back.
  - Show a short label next to a button wherever it does something else.
  - Exceptions to decide: Pip's screen (top = menu, bottom = meet), timer and stopwatch (bottom = reset),
    calls (bottom = decline), camera (bottom = cancel countdown), remote (bottom = previous slide / scroll).
  - The settings panel is touch only today: give it a way with the buttons too.
  - Both buttons are on the right edge, top one higher (check label positions on the real board).

## Leftovers

- [ ] `docs/firmware/firmware.js` is still the original author's 1.1.0: the panel's «Прошить» button would put it
  back over this version. Rebuild it from this code (`tools/release.sh` is bash: needs a Windows way), or remove
  the button (S)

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
- [ ] Two Pips meet: they notice each other over Bluetooth and react (happy, shy, jealous), more when close (M–L)
- [ ] Send a feeling: pick an emotion on one, the other Pip shows it (M)
- [ ] Noughts and crosses between two Pips, each on its own screen (L)
- [ ] Each Pip its own eye colour, so Boba and Biba look different (S–M)

Everyday
- [ ] Alarm clock using the speaker; Pip wakes up with you (M)
- [ ] Pomodoro mode in the timer, with Pip reacting to work and breaks (S–M)
- [ ] Daily steps goal: Pip asks for a walk and is happy when it is reached (steps are counted already) (S–M)
- [ ] Hide or reorder menu apps from the settings (M)

Fun
- [ ] Spirit level using the motion sensor (S)
- [ ] A memory game (Simon): Pip shows a sequence of moods and sounds, repeat it (M)
- [ ] Pip's diary: his moods of the last days on the device (the history is already kept) (M)

Bigger
- [ ] Connect an Android phone: notifications, music, time (L; today only iPhone, through Apple's own Bluetooth
  services, so Android needs a companion app or a different link)
- [x] The app finds new versions on GitHub: Pip's firmware in one tap, and updates itself
- [x] Update the firmware over Bluetooth, no cable: from the Android app (a file) and the panel (its own firmware) (L)
- [ ] English / Russian language switch (L)
- [ ] Wi-Fi features: automatic time, weather that changes Pip's mood (L, costs battery)
