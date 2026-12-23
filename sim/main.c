/* Headless recorder for the KeyPet UI: deterministic runs saved to PNG/GIF/MP4 through ffmpeg.
   The interactive simulator is the web one (sim/web).

   bibsim --out a.gif [--secs 4] [--fps 30] [--events "0.5:k2 1:d100,200 1.3:m300,200 1.5:u 2:a0,0,-1"]
   events: <sec>:k<key>         bib_key
                 d<x>,<y>       finger down    m<x>,<y> move    u  up
                 2<x>,<y>       a second finger down or moved (while the first is down), 2u up
                 a<ax>,<ay>,<az> accelerometer (g, device axes), held until changed
                 S / W[g]       toggle shaking / walking on top of it (W0.6: a hard walk, 0.6 g bounce)
                 V<db>          room noise at about this many dB SPL; Q toggles someone blowing on the mic
                 J<pct>[+]      the battery level, + while charging
                 p<id>          side button (0 PWR, 1 BOOT)
                 n<name>        pin a mood by name, e.g. nrage (A turns the automatic mood back on)
                 T<hours>       jump the wall clock (the run starts at 2026-10-10 12:00 UTC)
                 F / G          feed at once / play (Fg: «Кормить», three foods to pick; Fc<i> a finger takes food i and lets
                                go where it was; Y1 drags the chosen one (or food 0 while picking) onto his face, Y0 to
                                the rim; status feed=<off|pick|on>:<bites>:<food, a+b+c while picking>:<ok|full>)
                 Gg / Gc<i>     «Играть»: three toys (ball, laser, bubbles); a finger taps toy i; Gt taps the toy in play
                                (the dot, the highest bubble), Gf flicks the ball at his face; status play=<mode>:<catches>:<ok|no>:
                                <his own bumps and pops>
                 h / g          hiccups now / a daydream now (as if left alone for daydream_s); status dream=0|1 hic=0|1
                                wish=<none|food|toy> (the daydream's cloud)
                 ^<need>,<v>    set a need: 0 food, 1 energy, 2 fun, 3 love, 4 walk (0..1)
                 o<app>         open an app (clock, care, timer, torch, ball, notify, music, camera)
                 P / B          top (PWR) / bottom (BOOT) side button; B<s> holds the bottom one s seconds
                 K<knob>=<v>    set a mood-tree knob (pet_knobs[] in ui/pet.c), e.g. Kmeet_shy=1
                 R[name]        a rare card now (stoned or pinkeye; random without a name)
                 L<0..3> N C<0..4> M<0|1>  the fake phone: link off/pairing/iPhone/Android app, a notification, a call (0 missed,
                                1 rings, 2 answered on the phone, 3 a long name, 4 a long talk answered on Bib), music
                 X<0|1|2>       a fake computer for the remote: gone, asks to pair, paired and back
                 Z[<step>,<pct>] "Обновление" on top (the panel is about to flash); 1 receiving, 2 installing
                 E<0|1>         energy saving off/on
                 =<en|et|ru>    the language (English at first); status lang=
                 (--gallery a.bibp,b.bibp  photos in the gallery; open it with ogallery; status gal=<grid|view>:<n>/<all>:<fit|zoom@x,y>)
                 %<ball>,<reaction ms>,<tower>,<runner>,<maze 0..3>  the best scores as kept before the restart;
                                status best=<the five, by commas>:<times kept since>
                 &<0|1|3|4>     QR codes from the phone: none, a link, three, the longest; status qr=<shown>/<all>
                 s<0|1|2|3>     the calendar from the phone (September to November): none, a sample (one in 30 min), 401
                                (one too many), one under way; status cal=<cal_report()> cfoot=<the face's foot, _ for spaces>
                                csum=<what Bib answered: crc32 events>
                 #<menu>|<other>|<hidden>  the menu as the phone arranges it, e.g. #games,clock|noise|remote (# alone: as it
                                comes); status menu=<list, - the menu>:<row>:<its rows>
                 f<0|1>         «Найти Биба» from the phone: stop / call
                 l<0|1|2|3>     «Список» from the phone: empty, five things, eighteen, three named lists; w3: two towns of weather
                 r<sides>       open the dice and throw one (r20; r100: the d100)
                 $              the maze's ball onto the mark: solved
                 w<1|2>         a forecast from the phone (rainy, snowy)
                 b<dBm> e<n> i<0|1> j<mood> c z   the other Bib (Biba): here at this signal (b alone: gone), sends a
                                feeling, is stroked, its mood, looks to be introduced (cold: an older Bib, no keys),
                                the two were introduced before
                 I<mode>        notification privacy (PHONE_PRIV_*: what a banner may show)
                 H<0|1>         the Android phone has not (1) switched Bib's keys on: the camera says so
                 t<title>       a notification with this title (%XX bytes, so Russian gets through any shell)
                 qi<k> qa qd qm<v> qr<r>  a game with Biba: it asks (k: 0 noughts, 1 rock paper scissors, 2 sea
                                battle), takes Bib's invitation, says no or leaves, moves, answers Bib's move
                 y<0|1|2>       the phones' relay for a far friend: none, up, Biba on it too
                 v<0..6>        «Спросить»: the phone app: 0 not there, 1 answers (default), 2 the text only (an app
                                without the AI), 3 no internet, 4 a long answer, 5 the day's limit, 6 no answer
                 O<f>,<0|1>     switch one of the things he reacts to (BIB_F_*) off or on
                 !<hhmm>,<how>[,<level>[,<limit>[,<days>[,<name>]]]]  the phone sets one alarm (!+… adds one; how: 0 button, 1 maze, 2 sums;
                                days: a bitmask from Monday, 127 every day by default, 0 once); !n<how>[,<level>[,<limit>]]
                                rings one now; status alarm=<alarm_report()> alarms=<on>/<all>
   .png saves the last frame. Prints bib's status at the end. --wav out.wav also records Bib's voice (16 kHz mono). */
#include "fakephone.h"
#include <stdarg.h>
#include "mic.h"
#include "lvgl.h"
#include "pet.h"
#include "phone.h"
#include "bib.h"
#include "shell.h"
#include "voice.h"
#include "weather.h"
#include "todo.h"
#include "qr.h"
#include "cal.h"
#include "day.h"
#include "gallery.h"
#include "friend.h"
#include "games.h"
#include "ask.h"
#include "alarm.h"
#include "play.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define S 466

static uint16_t fb[S * S];
static uint8_t rgb[S * S * 3];
static struct { bool down; int x, y; } ptr, ptr2; /* ptr2: a second finger (2<x>,<y>, 2u), for the gallery's pinch */
static struct { bool on; float t, dur, hold; int x0, y0, x1, y1; } drag; /* Y, Fc, G: a finger taking food or a toy somewhere */
static void finger(int x0, int y0, int x1, int y1, float dur, float hold) /* moves for dur s, lets go after hold s */
{
    drag.on = true, drag.t = 0, drag.x0 = x0, drag.y0 = y0, drag.x1 = x1, drag.y1 = y1, drag.dur = dur, drag.hold = hold;
}
static float acc[3] = {0, 1, 0}; /* held upright, screen facing you */
static float boot_hold; /* s until the held bottom key is let go */
static bool shaking, walking;
static float walk_g; /* W<g>: the bounce of a walk, 0.35 g if not given */
static float room_db = -1; /* V<db>: the pretend mic hears white noise this loud; < 0: no mic */
static bool blowing;

/* the pretend microphone: white noise for the room, plus loud low rumble while someone blows */
static void fake_mic(float dt)
{
    if (room_db < 0) return;
    static int16_t buf[4096];
    static float rumble;
    int n = (int)(dt * 16000);
    n = n > 4096 ? 4096 : n;
    float a = powf(10, (room_db - 96) / 20) * 1.732f * 32768; /* uniform noise of that RMS */
    for (int i = 0; i < n; i++) {
        float x = a * (rand() / (float)RAND_MAX * 2 - 1);
        rumble += ((rand() / (float)RAND_MAX * 2 - 1) * 30000 - rumble) * 0.04f; /* noise low-passed near 100 Hz */
        if (blowing) x += rumble * 2.5f;
        buf[i] = (int16_t)fmaxf(-32768, fminf(32767, x));
    }
    mic_feed(buf, n, 16000);
}
static double clock_jump; /* s */
#define START 1791633600LL /* 2026-10-10 12:00 UTC: runs are reproducible */

static bool flushed; /* LVGL redrew something this frame: what the panel would be sent */
static int sim_scores; /* times the best scores were kept */
static void scores_kept(const void *data, size_t size) { (void)data, (void)size, sim_scores++; }
static float refr;    /* such frames a second: the status's refr= (ffps= is Bib's own face frames) */
static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px) { (void)a; (void)px; flushed = true; lv_display_flush_ready(d); }

static void read_cb(lv_indev_t *i, lv_indev_data_t *d)
{
    (void)i;
    d->point.x = ptr.x;
    d->point.y = ptr.y;
    d->state = ptr.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    gal_touch2(ptr.down && ptr2.down, ptr2.x, ptr2.y);
}

/* RGB565 (byte-swapped, as the board's panel takes it) -> RGB24, with the round glass masked and a grey bezel around it */
static void to_rgb(void)
{
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            float dx = x + 0.5f - S / 2.0f, dy = y + 0.5f - S / 2.0f;
            float in = bib_display_on() ? fminf(fmaxf(S / 2.0f - sqrtf(dx * dx + dy * dy) + 0.5f, 0), 1) : 0; /* off: all bezel-dark */
            uint16_t c = (uint16_t)(fb[y * S + x] << 8 | fb[y * S + x] >> 8);
            float r = ((c >> 11) & 31) * 255 / 31, g = ((c >> 5) & 63) * 255 / 63, b = (c & 31) * 255 / 31;
            uint8_t *o = &rgb[(y * S + x) * 3];
            o[0] = (uint8_t)(r * in + 42 * (1 - in));
            o[1] = (uint8_t)(g * in + 42 * (1 - in));
            o[2] = (uint8_t)(b * in + 48 * (1 - in));
        }
}

static void cal_sim(int k);
static void run_event(const char *ev)
{
    int x, y;
    if (ev[0] == 'k') bib_key(ev[1]);
    else if (ev[0] == 'u') ptr.down = false;
    else if (ev[0] == '2' && ev[1] == 'u') ptr2.down = false;
    else if (ev[0] == '2' && sscanf(ev + 1, "%d,%d", &x, &y) == 2) ptr2.down = true, ptr2.x = x, ptr2.y = y;
    else if (ev[0] == 'S') shaking = !shaking;
    else if (ev[0] == 'V') room_db = (float)atof(ev + 1);
    else if (ev[0] == 'Q') blowing = !blowing, room_db = room_db < 0 ? 30 : room_db;
    else if (ev[0] == 'J') shell_battery(atoi(ev + 1), strchr(ev, '+') != NULL);
    else if (ev[0] == 'W') walking = !walking, walk_g = (float)atof(ev + 1);
    else if (ev[0] == 'p') shell_button(atoi(ev + 1)), shell_button_up(atoi(ev + 1));
    else if (ev[0] == 'n' && bib_find_mood(ev + 1) >= 0) bib_set_mood(bib_find_mood(ev + 1));
    else if (ev[0] == 'A') bib_auto(true);
    else if (ev[0] == 'U') bib_wake_up();
    else if (ev[0] == 'D') bib_dev(atoi(ev + 1) != 0); /* D1: developer mode on */
    else if (ev[0] == 'o') shell_open(ev + 1);
    else if (ev[0] == 'B') { /* pressed, and let go now or after B<s> seconds */
        shell_button(BIB_BTN_BOOT);
        if ((boot_hold = (float)atof(ev + 1)) <= 0) shell_button_up(BIB_BTN_BOOT);
    }
    else if (ev[0] == 'P') shell_button(BIB_BTN_PWR);
    else if (ev[0] == 'Z') { /* Z: the notice; Z<step>,<percent>: and how far the update over Bluetooth is */
        int step, pct;
        shell_updating();
        if (sscanf(ev + 1, "%d,%d", &step, &pct) == 2) shell_update_progress(step, pct);
    }
    else if (ev[0] == 'f') shell_find(atoi(ev + 1) != 0);
    else if (ev[0] == 'l') { /* the phone's notes: l1 a short list, l2 a long one, l3 three, l4 two of every kind, l40 ten, l4x an exam's answer, l0 none */
        static const char *const things[] = {"Молоко", "Хлеб из пекарни на углу, тот самый с семечками", "Позвонить маме", "Корм коту",
                                             "Батарейки"};
        int n = ev[1] == '2' ? 18 : ev[1] == '1' ? 5 : 0;
        todo_begin();
        if (ev[1] == '3') { /* three named lists */
            static const char *const names[] = {"Покупки", "Дела по дому", "Идеи"};
            for (int k = 0, id = 1; k < 3; k++) {
                todo_name(names[k]);
                for (int i = 0; i < 3 - k; i++) todo_add((uint32_t)id++, false, things[(i + k) % 5]);
            }
        } else if (ev[1] == '4') { /* a note of every kind of line, then a second, then a full set of ten */
            if (ev[2] == 'x') { /* an exam's answer: a heading and a long paragraph, in pieces as the wire brings it */
                todo_name("Eksam");
                todo_add(1, TODO_PLAIN, "Kontekstivaba grammatika");
                todo_add(2, TODO_PLAIN, "Kontekstivabaks grammatikaks (KVG) nimetatakse nelikut G = (V, T, P, S), kus V on ");
                todo_more("muutujate lõplik hulk, T on terminalide lõplik hulk, P on tuletusreeglite lõplik hulk (iga tuletusreegel on ");
                todo_more("kujul A → α, kus A ∈ V ning α ∈ (V ∪ T)*) ja S ∈ V on stardisümbol.");
                todo_add(3, TODO_BULLET, "ℕ ⊆ ℤ ⊆ ℚ ⊆ ℝ, ∀x ∃y: x ≤ y, ⌈x⌉ ≠ ⌊x⌋, x₁ + x² ⇒ λ");
                todo_add(4, TODO_NUMBER, "muutujad V");
                todo_add(5, TODO_NUMBER, "terminalid T");
                todo_add(6, TODO_NUMBER, "tuletusreeglid P ja stardisümbol S");
                todo_end();
                return;
            }
            todo_name("Поездка");
            todo_add(1, TODO_PLAIN, "Выезжаем в субботу в 8 утра, ключи у соседки на втором этаже.");
            todo_add(2, TODO_PLAIN, "");
            todo_add(3, TODO_BULLET, "паспорт");
            todo_add(4, TODO_BULLET, "зарядка и наушники");
            todo_add(5, TODO_OPEN, "Полить цветы");
            todo_add(6, TODO_DONE, "Забронировать отель у моря, с завтраком и парковкой");
            todo_name("Покупки");
            todo_add(7, TODO_OPEN, "Молоко");
            todo_add(8, TODO_DONE, "Хлеб");
            for (int k = 2; k < (ev[2] == '0' ? 10 : 2); k++) {
                char t[16];
                snprintf(t, sizeof t, "Note %d", k + 1);
                todo_name(t);
                todo_add((uint32_t)(10 + k), TODO_PLAIN, t);
            }
        } else
            for (int i = 0; i < n; i++) todo_add((uint32_t)i + 1, i == 2, things[i % 5]);
        todo_end();
    }
    else if (ev[0] == 'E') bib_eco(atoi(ev + 1) != 0);
    else if (ev[0] == '#') shell_menu_set(ev + 1);
    else if (ev[0] == '%') { /* the scores kept before the restart */
        int v[5] = {0};
        sscanf(ev + 1, "%d,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3], &v[4]);
        scores_t s = {(uint16_t)v[0], (uint16_t)v[1], (uint16_t)v[2], (uint16_t)v[3], (uint16_t)v[4], {0}};
        scores_restore(&s, sizeof s);
    }
    else if (ev[0] == '&') { /* codes from the phone: &1 a link, &3 a link, a Wi-Fi and a contact, &4 the longest, &0 none */
        static const char *const codes[] = {"Bib|https://github.com/maska12271/Bib-KeyPet", "Wi-Fi|WIFI:T:WPA;S:Home;P:test-password-123;;",
                                            "Контакт|MECARD:N:Test Person;TEL:+37250000000;EMAIL:test@example.com;;"};
        int n = atoi(ev + 1);
        qr_begin();
        if (n == 4) {
            static char longest[8 + QR_DATA + 1] = "Long|https://example.com/";
            size_t at = strlen(longest);
            while (at < 5 + QR_DATA) longest[at] = (char)('a' + at % 26), at++;
            longest[at] = 0;
            qr_add(longest);
        } else
            for (int i = 0; i < n && i < 3; i++) qr_add(codes[i]);
        qr_end();
    }
    else if (ev[0] == 's') cal_sim(atoi(ev + 1));
    else if (ev[0] == '=' && lang_of(ev + 1) >= 0) shell_language(lang_of(ev + 1));
    else if (ev[0] == 'r') apps_dice_roll(atoi(ev + 1));
    else if (ev[0] == '$') apps_maze_solve(); /* the maze's ball onto the mark */
    else if (ev[0] == 'w') { /* a forecast as the phone sends it: w1 a rainy day, w2 a snowy one */
        char s[420];
        long long at = START + (int64_t)0;
        if (atoi(ev + 1) == 2) snprintf(s, sizeof s, "%lld -12 73 -15 -9 73 80 -18 -11 3 10 13,-12,73;14,-11,71;15,-12,75;16,-13,95;17,-14,56;18,-14,45;19,-14,51;20,-15,65;21,-15,3;22,-15,100;23,-16,102;0,-16,173;1,-16,171;2,-17,100;3,-17,100;4,-17,103;5,-18,145;6,-18,100;7,-17,102;8,-16,3;9,-15,2;10,-13,0;11,-12,71;12,-11,73 Тарту", at);
        else snprintf(s, sizeof s, "%lld 9 61 6 11 61 82 4 8 2 30 13,10,61;14,10,63;15,11,80;16,10,3;17,9,2;18,8,0;19,8,100;20,7,100;21,7,102;22,7,103;23,6,161;0,6,151;1,6,100;2,5,100;3,5,102;4,5,103;5,4,103;6,4,145;7,4,2;8,5,2;9,6,3;10,7,61;11,8,80;12,8,3;sun0958-1555 Санкт-Петербург", at);
        weather_set(s);
        if (atoi(ev + 1) == 3) { /* two towns: the rainy one, then a snowy one */
            snprintf(s, sizeof s, "%lld -12 73 -15 -9 73 80 -18 -11 3 10 - Тарту", at);
            weather_set_town(1, s);
        }
    }
    else if (ev[0] == 'L' || ev[0] == 'N' || ev[0] == 'C' || ev[0] == 'M' || ev[0] == 'H') fake_phone(ev[0], atoi(ev + 1)); /* the fake iPhone */
    else if (ev[0] == 'T') clock_jump += atof(ev + 1) * 3600;
    else if (ev[0] == 'F' && ev[1] == 'c') { /* a finger takes food i of the three and lets go there */
        int tx, ty;
        if (bib_feed_pos(atoi(ev + 2), &tx, &ty)) finger(tx, ty, tx, ty, 0.6f, 0.8f);
    }
    else if (ev[0] == 'F') ev[1] == 'g' ? bib_feed_start() : bib_action(BIB_ACT_FEED); /* Fg: «Кормить» */
    else if (ev[0] == 'Y') { /* the finger takes the food and drags it onto his face (Y1) or to the rim (Y0) */
        int tx, ty;
        if (bib_feed_pos(-1, &tx, &ty) || bib_feed_pos(0, &tx, &ty))
            finger(tx, ty, ev[1] == '0' ? 80 : S / 2, ev[1] == '0' ? 380 : S / 2, 0.6f, 0.8f);
    }
    else if (ev[0] == 'h') bib_hiccups();  /* hiccups now */
    else if (ev[0] == 'g') bib_daydream(); /* as if nothing had happened for a while */
    else if (ev[0] == '^') { /* ^<need>,<v>: set a need (0 food, 1 energy, 2 fun, 3 love, 4 walk), 5: the steps today */
        pet_t *p = bib_pet();
        float *v[5] = {&p->food, &p->energy, &p->fun, &p->love, &p->walk};
        int i = atoi(ev + 1);
        if (i >= 0 && i < 5 && strchr(ev, ',')) *v[i] = strtof(strchr(ev, ',') + 1, NULL);
        if (i == 5 && strchr(ev, ',')) p->steps_today = atoi(strchr(ev, ',') + 1);
    }
    else if (ev[0] == 'G' && ev[1] == 'g') bib_play_start(); /* «Играть» */
    else if (ev[0] == 'G' && ev[1] && strchr("ctf", ev[1])) { /* a finger on a toy: Gc<i> taps toy i on the picker, Gt taps the
                                                                 toy in play, Gf flicks the ball at his face */
        int tx, ty;
        if (!play_pos(ev[1] == 'c' ? atoi(ev + 2) : -1, &tx, &ty)) return;
        if (ev[1] == 'f') finger(tx, ty, tx + (S / 2 - tx) / 3, ty + (S / 2 - ty) / 3, 0.08f, 0.08f);
        else finger(tx, ty, tx, ty, 0, 0.1f);
    }
    else if (ev[0] == 'G') bib_action(BIB_ACT_PLAY);
    else if (ev[0] == 'R') pet_rare_now(bib_pet(), bib_find_mood(ev + 1));
    else if (ev[0] == 'K' && strchr(ev, '=')) {
        char name[32];
        snprintf(name, sizeof name, "%.*s", (int)(strchr(ev, '=') - ev - 1), ev + 1);
        float *k = pet_knob(name);
        if (k) *k = (float)atof(strchr(ev, '=') + 1);
        else fprintf(stderr, "no knob %s\n", name);
    }
    else if (ev[0] == 'a' && sscanf(ev + 1, "%f,%f,%f", &acc[0], &acc[1], &acc[2]) == 3) {}
    else if (ev[0] == 'X') fake_host(atoi(ev + 1));
    else if (strchr("beijczqy", ev[0])) fake_friend(ev[0], ev + 1);
    else if (ev[0] == 'x') { /* night as the app sets it: x1 / x0 by hand; xs<from>,<to> the schedule on (xs alone: off); xp<pct> */
        if (ev[1] == 's') {
            int f = 23, t = 7;
            bool on = sscanf(ev + 2, "%d,%d", &f, &t) == 2;
            apps_night(on, f, t);
        } else if (ev[1] == 'p') apps_night_level(atoi(ev + 2));
        else apps_night_set(atoi(ev + 1) != 0);
    }
    else if (ev[0] == 'v') fake_voice_phone(atoi(ev + 1)); /* «Спросить»: the pretend phone */
    else if (ev[0] == '!') { /* alarms, as the phone sends them */
        int v[5] = {0, 0, 1, 10, 127};
        char line[96];
        if (ev[1] == 'n') {
            int k = sscanf(ev + 2, "%d,%d,%d", &v[0], &v[2], &v[3]);
            if (k < 1) return;
            snprintf(line, sizeof line, "now %d %d %d", v[0], v[2], v[3]);
            alarm_command(line, NULL);
        } else if (sscanf(ev + 1 + (ev[1] == '+'), "%d,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3], &v[4]) >= 2) {
            static char set[ALARM_MAX][96];
            static int set_n;
            if (ev[1] != '+') set_n = 0;
            const char *name = ev;
            for (int c = 0; c < 5 && name; c++) name = strchr(name + 1, ','); /* a sixth field: its name */
            if (set_n < ALARM_MAX)
                snprintf(set[set_n++], sizeof set[0], "add 1 %d %d 3 0 %d %d 1 %d%s%s", v[0], v[4], v[1], v[2], v[3], name ? " " : "", name ? name + 1 : "");
            alarm_command("begin", NULL);
            for (int i = 0; i < set_n; i++) alarm_command(set[i], NULL);
            alarm_command("end", NULL);
        }
    }
    else if (ev[0] == 'I') phone_set_privacy(atoi(ev + 1)); /* notification privacy, PHONE_PRIV_* */
    else if (ev[0] == 't') { /* a notification with a given title, to see what is kept secret */
        static uint32_t uid = 900;
        char title[48];
        size_t n = 0;
        unsigned byte;
        for (const char *p = ev + 1; *p && n < sizeof title - 1; p++) {
            if (*p == '%' && sscanf(p + 1, "%2x", &byte) == 1) title[n++] = (char)byte, p += 2;
            else title[n++] = *p;
        }
        title[n] = 0;
        phone_note(++uid, "App", title, "", 12, 0, false);
    }
    else if (ev[0] == 'O' && strchr(ev, ',')) bib_feature(atoi(ev + 1), atoi(strchr(ev, ',') + 1) != 0); /* O7,0: no friend */
    else if ((ev[0] == 'd' || ev[0] == 'm') && sscanf(ev + 1, "%d,%d", &x, &y) == 2) {
        ptr.x = x;
        ptr.y = y;
        ptr.down = ev[0] == 'd' || ptr.down;
    } else fprintf(stderr, "bad event: %s\n", ev);
}

static int sim_bright = 80, sim_saves; /* the panel's brightness, and how often the settings were kept */
static int sim_brightness(void) { return sim_bright; }
static void sim_set_brightness(int pct) { sim_bright = pct; }
static void sim_save(void) { sim_saves++; }
static int sim_restarts;

/* «Календарь»: the set as the app sends it, the times local (the run's zone is UTC) */
static char cal_sum[48] = "-";
static void cal_answer(const char *line)
{
    if (sscanf(line, "@A cal %40[^\n]", cal_sum) == 1)
        for (char *c = cal_sum; *c; c++) if (*c == ' ') *c = ':';
}
static void cal_line(const char *fmt, ...)
{
    char s[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    cal_command(s, cal_answer);
}
static void cal_sim(int k)
{
    const long long sep1 = 1788220800LL, oct1 = 1790812800LL, dec1 = 1796083200LL, t = START, h = 3600, d = 86400; /* 2026-09-01, 10-01, 12-01 */
    cal_line("begin %lld %lld", sep1, dec1);
    if (k == 1) {
        cal_line("add %lld %lld 0 039be5 Lunch with Anna|Kompressor, Rataskaevu 3", t + h / 2, t + 3 * h / 2);
        cal_line("add %lld %lld 1 8e24aa Mum's birthday|", t - 12 * h, t + 12 * h);
        cal_line("add %lld %lld 0 33b679 Gym|", t + 6 * h, t + 15 * h / 2);
        cal_line("add %lld %lld 0 f4511e Лекция: физика|Ülikooli 18, ruum 139", t + d - 3 * h, t + d - 3 * h / 2);
        cal_line("add %lld %lld 0 d50000 Exam|", t + 4 * d - 2 * h, t + 4 * d - h);
        cal_line("add %lld %lld 0 7986cb A very long meeting title that will not fit on one line at all, and then some|"
                 "Somewhere far away, on a street with a long name", t + 2 * d - 2 * h, t + 2 * d);
        cal_line("add %lld %lld 1 f6bf26 Trip to Tartu|", oct1 + 19 * d, oct1 + 22 * d);
        cal_line("add %lld %lld 0 e67c73 Concert|", sep1 + 22 * d + 19 * h, sep1 + 22 * d + 21 * h);
        cal_line("add %lld %lld 0 039be5 Dentist|", oct1 + 35 * d + 14 * h, oct1 + 35 * d + 15 * h);
    } else if (k == 2)
        for (int i = 0; i <= CAL_MAX; i++) cal_line("add %lld %lld 0 039be5 Event %d|", oct1 + i * 3 * h, oct1 + i * 3 * h + h, i);
    else if (k == 3)
        cal_line("add %lld %lld 0 0b8043 Meeting|", t - h / 2, t + 3 * h / 4);
    else if (k == 4) { /* reminders two seconds in: two at once, then (after them) none for the past one */
        cal_line("add %lld %lld 0 0b8043 Врач хирург (ноготь, консультация)|Ravi 18", t + 602, t + 602 + h);
        cal_line("rem 1440 10");
        cal_line("add %lld %lld 0 039be5 Gym|", t + d + 2 * h + 2, t + d + 3 * h);
        cal_line("rem 1560");
        cal_line("add %lld %lld 1 8e24aa Mum's birthday|", t + 12 * h, t + 36 * h);
        cal_line("rem -540");
    }
    cal_line("end");
}
static void sim_restart(void) { sim_restarts++; }
static int sim_force = -1; /* the torch's full, the night's dim */
static void sim_bright_force(int pct) { sim_force = pct; }

/* the gallery: photo blobs from files (--gallery a.bibp,b.bibp,...), the first one the newest */
static uint8_t *sim_gal[GAL_MAX];
static uint32_t sim_gal_len[GAL_MAX];
static int sim_gal_n;
static int sim_gal_count(void) { return sim_gal_n; }
static uint32_t sim_gal_size(int i) { return sim_gal_len[i]; }
static bool sim_gal_read(int i, uint32_t off, void *buf, uint32_t n)
{
    if (i < 0 || i >= sim_gal_n || off > sim_gal_len[i] || n > sim_gal_len[i] - off) return false;
    memcpy(buf, sim_gal[i] + off, n);
    return true;
}
static const gal_host_t sim_gal_host = {sim_gal_count, sim_gal_size, sim_gal_read};

static void sim_gal_load(char *list)
{
    for (char *f = strtok(list, ","); f && sim_gal_n < GAL_MAX; f = strtok(NULL, ",")) {
        FILE *fp = fopen(f, "rb");
        if (!fp) { fprintf(stderr, "no photo %s\n", f); continue; }
        fseek(fp, 0, SEEK_END);
        long n = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        uint8_t *d = malloc((size_t)n);
        if (d && fread(d, 1, (size_t)n, fp) == (size_t)n) sim_gal[sim_gal_n] = d, sim_gal_len[sim_gal_n++] = (uint32_t)n;
        fclose(fp);
    }
    gal_host(&sim_gal_host);
}

int main(int argc, char **argv)
{
    const char *out = NULL, *wav = NULL;
    char *photos = NULL;
    char *events = NULL;
    float secs = 4;
    int fps = 30;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--out")) out = argv[i + 1];
        else if (!strcmp(argv[i], "--secs")) secs = atof(argv[i + 1]);
        else if (!strcmp(argv[i], "--fps")) fps = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--events")) events = argv[i + 1];
        else if (!strcmp(argv[i], "--wav")) wav = argv[i + 1];
        else if (!strcmp(argv[i], "--gallery")) photos = argv[i + 1];
        else { fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
    }
    if (argc == 2 && !strcmp(argv[1], "--list")) { /* every mood, and fail if one has no table entry */
        for (int i = 0; i < BIB_MOOD_COUNT; i++) {
            if (!bib_mood_name(i)) { fprintf(stderr, "mood %d has no entry\n", i); return 1; }
            puts(bib_mood_name(i));
        }
        return 0;
    }
    if (!out) { fprintf(stderr, "usage: bibsim --out file.png|gif|mp4 [--secs N] [--fps N] [--events ...]\n"); return 2; }

    lv_init();
    if (photos) sim_gal_load(photos);
    lv_rand_set_seed(1);
    voice_init(16000);
    static int16_t audio[16000 * 120];
    int audio_n = 0;
    lv_display_t *disp = lv_display_create(S, S);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED); /* as the board draws: the same code paths */
    lv_display_set_buffers(disp, fb, NULL, sizeof fb, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_cb);
    shell_create();
    apps_settings_host(sim_brightness, sim_set_brightness, sim_save, sim_bright_force);
    scores_on_save(scores_kept);
    apps_version("1.4.0");
    apps_on_restart(sim_restart);
    fake_phone_init();
    fake_voice_init();
    shell_battery(82, false); /* a pretend battery */

    const char *ext = strrchr(out, '.');
    bool png = ext && !strcmp(ext, ".png");
    const char *vf = ext && !strcmp(ext, ".gif") ? "-vf \"split[a][b];[a]palettegen[p];[b][p]paletteuse\""
                     : png                      ? ""
                                                : "-pix_fmt yuv420p";
    char cmd[1024];
#ifdef _WIN32 /* cmd.exe takes single quotes literally, and a text-mode pipe corrupts the frames */
#define FF_OUT "\"%s\""
#define FF_MODE "wb"
#else
#define FF_OUT "'%s'"
#define FF_MODE "w"
#endif
    snprintf(cmd, sizeof cmd, "ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgb24 -s %dx%d -r %d -i - %s " FF_OUT, S, S,
             fps, vf, out);
    FILE *ff = popen(cmd, FF_MODE);
    if (!ff) { perror("ffmpeg"); return 1; }

    int frames = (int)lroundf(secs * fps);
    char *save = NULL, *ev = events ? strtok_r(events, " ", &save) : NULL;
    uint32_t now = 0;
    double busy = 0;
    for (int f = 0; f <= frames; f++) {
        uint32_t t = (uint32_t)((double)f * 1000 / fps);
        float dt = (t - now) / 1000.0f, ts = t / 1000.0f;
        lv_tick_inc(t - now);
        now = t;
        while (ev && atof(ev) * 1000 <= now) {
            run_event(strchr(ev, ':') ? strchr(ev, ':') + 1 : ev);
            ev = strtok_r(NULL, " ", &save);
        }
        if (drag.on) { /* grabs it, drags it for dur s, lets go at hold s */
            float k = drag.dur > 0 ? fminf(1, (drag.t += dt) / drag.dur) : (drag.t += dt, 1);
            ptr.x = (int)(drag.x0 + (drag.x1 - drag.x0) * k), ptr.y = (int)(drag.y0 + (drag.y1 - drag.y0) * k), ptr.down = true;
            if (drag.t >= drag.hold) drag.on = false, ptr.down = false;
        }
        float sx = shaking ? 2.5f * sinf(ts * 2 * 3.14159f * 7) : 0;
        float wy = walking ? (walk_g ? walk_g : 0.35f) * sinf(ts * 2 * 3.14159f * 1.8f) : 0; /* along gravity: held upright */
        shell_imu(acc[0] + sx, acc[1] + wy, acc[2], dt > 0 ? dt : 1.0f / fps);
        if (boot_hold > 0 && (boot_hold -= dt) <= 0) shell_button_up(BIB_BTN_BOOT);
        fake_friend_tick(dt);
        fake_mic(dt);
        shell_time(START + (int64_t)(ts + clock_jump), 0);
        clock_t c0 = clock();
        lv_timer_handler();
        static int refr_n;
        static float refr_t;
        refr_n += flushed, flushed = false;
        if (ts - refr_t >= 1) refr = refr_n / (ts - refr_t), refr_n = 0, refr_t = ts; /* redrawn frames a second */
        int want = (int)((int64_t)t * 16000 / 1000) - audio_n; /* the voice, in step with the frames */
        if (want > 0 && audio_n + want <= (int)(sizeof audio / 2)) voice_render(audio + audio_n, want), audio_n += want;
        busy += (double)(clock() - c0) / CLOCKS_PER_SEC;
        if (!png || f == frames) {
            to_rgb();
            fwrite(rgb, 1, sizeof rgb, ff);
        }
    }
    if (wav) { /* 16-bit mono WAV */
        FILE *f = fopen(wav, "wb");
        uint32_t data = (uint32_t)audio_n * 2, riff = 36 + data, fmt = 16, rate = 16000, bps = 32000;
        uint16_t pcmfmt = 1, ch = 1, align = 2, bits = 16;
        fwrite("RIFF", 1, 4, f), fwrite(&riff, 4, 1, f), fwrite("WAVEfmt ", 1, 8, f), fwrite(&fmt, 4, 1, f);
        fwrite(&pcmfmt, 2, 1, f), fwrite(&ch, 2, 1, f), fwrite(&rate, 4, 1, f), fwrite(&bps, 4, 1, f);
        fwrite(&align, 2, 1, f), fwrite(&bits, 2, 1, f), fwrite("data", 1, 4, f), fwrite(&data, 4, 1, f);
        fwrite(audio, 2, (size_t)audio_n, f);
        fclose(f);
    }
    bib_info_t in;
    bib_get_info(&in);
    printf("%s: %d frames, UI work %.2f ms/frame on this Mac\n", out, frames + 1, busy * 1000 / (frames + 1));
    printf("pet: hour=%d food=%.2f energy=%.2f fun=%.2f love=%.2f walk=%.2f day_mood=%.2f\n", in.hour, in.food, in.energy,
           in.fun, in.love, in.walk, in.day_mood);
    pet_why_t why;
    int base = pet_mood_why(bib_pet(), 0, &why);
    int al_on, al_all;
    alarm_counts(&al_on, &al_all);
    char cfoot[96];
    snprintf(cfoot, sizeof cfoot, "%s", *cal_foot() ? cal_foot() : "-");
    for (char *c = cfoot; *c; c++) if (*c == ' ') *c = '_';
    printf("status: mood=%s reaction=%s steps=%d face_down=%d asleep=%d auto=%d screen=%s phone=%s shots=%d base=%s why=%d.%d display=%d eco=%d mic=%d bright=%d vol=%d sleep=%d saves=%d dice=%s tally=%s rt=%s bnow=%d night=%d wx=%s notes=%d secret=%d ring=%s list=%s lock=%d bton=%d %s %s %s xo=%s %s ask=%s %s feed=%s play=%s puke=%s dream=%d wish=%s hic=%d %s ffps=%.0f refr=%.0f calm=%d alarm=%s alarms=%d/%d tfoot=%s pfoot=%s lang=%s restarts=%d menu=%s qr=%s gal=%s cal=%s cfoot=%s csum=%s best=%d,%d,%d,%d,%d:%d mazes=%d/%d/%d/%d day=%s\n",
           in.mood, in.reaction, in.steps, in.face_down, in.asleep, in.auto_mood, shell_where(),
           *fake_phone_last() ? fake_phone_last() : "-", fake_phone_shots(), bib_mood_name(base), why.kind, why.which, bib_display_on(), bib_eco_on(), bib_mic_wanted(),
           sim_bright, (int)lroundf(voice_volume() * 100), bib_power_after(), sim_saves, *apps_dice_report() ? apps_dice_report() : "-", apps_dice_tally(), *apps_reaction_report() ? apps_reaction_report() : "-", sim_force >= 0 ? sim_force : sim_bright, apps_night_now(), weather_report(), phone_note_count(), phone_secret_count(), phone_find_state(), todo_report(), shell_locked(), phone_bt_on(),
           fake_host_report(), friend_report(), fake_friend_report(), apps_xo_report(), games_report(), ask_report(), fake_voice_report(), bib_feed_report(), play_report(), bib_puke_report(), bib_dreaming(), (const char *[]){"none", "food", "toy"}[bib_wish()], bib_hiccupping(), fake_music_report(), bib_face_fps(), refr, shell_calm(), alarm_report(), al_on, al_all, *apps_timer_foot() ? apps_timer_foot() : "-", apps_panel_foot(), lang_code(), sim_restarts, shell_menu_report(), qr_report(), gal_report(), cal_report(), cfoot, cal_sum, scores.ball, scores.reaction, scores.tower, scores.runner, scores.maze, sim_scores, scores.maze_t[0], scores.maze_t[1], scores.maze_t[2], scores.maze_t[3], day_report());
    return pclose(ff) ? 1 : 0;
}
