#include "fakephone.h"
#include "lvgl.h"
#include "phone.h"
#include "friend.h"
#include "ask.h"
#include "bib.h"
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const struct { const char *app, *title, *text; int h, m; } notes[] = {
    {"Telegram", "Аня", "Встречаемся в 7 у входа? Возьми зарядку, у меня телефон на нуле", 14, 27},
    {"Календарь", "Созвон через 15 мин", "Дизайн-ревью, переговорка 3", 13, 0},
    {"Почта", "Счёт за октябрь", "Во вложении счёт и акт за октябрь", 14, 31},
    {"Telegram", "Чат «Студия» 🎬", "Миша: короче, план на завтра — в 10:00 созвон по проекту №4, потом “финальный” монтаж. "
     "Не забудь скинуть исходники 👍 и обложку, а то опять будем сидеть до ночи. Если что-то не успеваешь — пиши заранее, "
     "перенесём. Всем спасибо за сегодня ✌️", 15, 2},
    {"LinkedIn", "Founder, Talent Partner из компании и ещё длинная подпись", "A senior developer I spoke to this week applied for a "
     "role and did two interviews", 23, 50}, /* a title longer than a line */
};
static const struct { const char *title, *artist; int dur; } tracks[] = {
    {"Nightcall", "Kavinsky", 258}, {"Midnight City", "M83", 244}, {"Resonance", "Home", 213}, {"Everything In Its Right Place", "Radiohead", 251},
};

static struct {
    int link, note, track, shots;
    bool app; /* the phone is the Android app, not an iPhone */
    uint32_t uid;
    bool playing, music;
    float pos, vol;
    uint32_t at;
    const char *last;
    int host;                          /* the fake computer: HOST_* */
    int clicks, rclicks, mx, my, moves, scroll, drags, held; /* what the remote sent it */
    const char *media;                 /* the last media key */
    bool noinput;                      /* the Android phone has not switched Bib's keys on */
    int shuffle, repeat;               /* the iPhone's modes */
} fp = {.vol = 0.5f, .last = ""};

static float pos_now(void) { return fp.pos + (fp.playing ? lv_tick_elaps(fp.at) / 1000.0f : 0); }

static void send_track(void)
{
    if (!fp.music || fp.link != PHONE_ON) { phone_track(NULL, NULL, 0, 0, false); return; }
    phone_track(tracks[fp.track].title, tracks[fp.track].artist, tracks[fp.track].dur, fp.pos, fp.playing);
}

static void on_command(int cmd, uint32_t uid)
{
    fp.last = phone_command_name(cmd);
    int n = sizeof tracks / sizeof tracks[0];
    switch (cmd) {
    case PHONE_NOTE_DISMISS: phone_note_gone(uid); break;
    case PHONE_CALL_ANSWER:
        if (fp.app) { phone_call_talk(uid, "Мама", 0); break; } /* the app: it goes on, on the loudspeaker */ /* fall through */
    case PHONE_CALL_DECLINE: phone_call(0, NULL, NULL); break;
    case PHONE_CALL_END:
    case PHONE_CALL_PHONE: phone_call_gone(); break;
    case PHONE_CALL_MUTE: break; /* the phone stops ringing; the call still waits */
    case PHONE_PLAY_PAUSE: fp.pos = pos_now(), fp.at = lv_tick_get(), fp.playing = !fp.playing, send_track(); break;
    case PHONE_NEXT:
    case PHONE_PREV: fp.track = (fp.track + (cmd == PHONE_NEXT ? 1 : n - 1)) % n, fp.pos = 0, fp.at = lv_tick_get(), send_track(); break;
    case PHONE_VOL_UP:
    case PHONE_VOL_DOWN: fp.vol = fmaxf(0, fminf(1, fp.vol + (cmd == PHONE_VOL_UP ? 1 : -1) / 16.0f)), phone_volume(fp.vol); break;
    case PHONE_SHUTTER: fp.shots++; break;
    case PHONE_SEEK: fp.pos = (float)uid, fp.at = lv_tick_get(), send_track(); break; /* the app: play from there */
    case PHONE_SHUFFLE: fp.shuffle = fp.shuffle ? 0 : 2, phone_queue(fp.shuffle, fp.repeat); break; /* an iPhone: off, all */
    case PHONE_REPEAT: fp.repeat = (fp.repeat + 2) % 3, phone_queue(fp.shuffle, fp.repeat); break; /* off, all, one */
    case PHONE_FIND_PHONE: if (fp.link == PHONE_ON) phone_find_ack(); break; /* the app answers */
    case PHONE_PAIR_OK:
        if (fp.host == HOST_PAIRING) { fp.host = HOST_ON, phone_host(HOST_ON, 0); break; } /* it was the computer asking */
        fp.link = PHONE_ON, phone_link(PHONE_ON, 0), phone_volume(fp.vol), send_track();
        break;
    case PHONE_PAIR_CANCEL:
        if (fp.host == HOST_PAIRING) { fp.host = HOST_OFF, phone_host(HOST_OFF, 0); break; }
        fp.link = PHONE_OFF, phone_link(PHONE_OFF, 0);
        break;
    }
}

static void on_host(int what, int dx, int dy)
{
    static const char *media[] = {"play_pause", "track_next", "track_prev", "vol_up", "vol_down"};
    if (what == HOST_CLICK) fp.clicks++;
    else if (what == HOST_RIGHT) fp.rclicks++;
    else if (what == HOST_DOWN) fp.drags++, fp.held = 1;
    else if (what == HOST_UP) fp.held = 0;
    else if (what == HOST_MOVE) fp.mx += dx, fp.my += dy, fp.moves++;
    else if (what == HOST_SCROLL) fp.scroll += dy;
    else if (what >= HOST_PLAY_PAUSE && what <= HOST_VOL_DOWN) fp.media = media[what - HOST_PLAY_PAUSE];
}

static void bt_query(phone_bt_t *s) /* the Bluetooth page: the pretend phone and computer */
{
    s->n = 0;
    snprintf(s->name, sizeof s->name, "Bib");
    if (fp.link == PHONE_ON) s->peer[s->n++] = (phone_peer_t){.role = fp.app ? PEER_APP : PEER_PHONE, .encrypted = true, .ready = true, .ancs = true};
    if (fp.host == HOST_ON) s->peer[s->n++] = (phone_peer_t){.role = PEER_COMPUTER, .encrypted = true};
}
static void bt_act(int what)
{
    if (what == BT_FORGET_ALL) { fp.last = "bt forget"; return; }
    if (what == BT_OFF) fake_phone('L', 0), fake_host(0); /* the radio off: every link goes */
}

static int input_ready(void) { return fp.link != PHONE_ON || !fp.app ? -1 : !fp.noinput; }

void fake_phone_init(void) { phone_on_command(on_command), phone_on_host(on_host), phone_on_bt(bt_query, bt_act), phone_on_input(input_ready); }

void fake_host(int arg) /* X0 gone, X1 a computer asks to pair (the code on screen), X2 a paired one is back */
{
    if (arg && !phone_bt_on()) return; /* nobody can reach a radio that is off */
    fp.host = arg == 1 ? HOST_PAIRING : arg == 2 ? HOST_ON : HOST_OFF;
    phone_host(fp.host, 135790);
}

const char *fake_host_report(void)
{
    static char s[200];
    snprintf(s, sizeof s, "host=%s clicks=%d rclicks=%d mx=%d my=%d scroll=%d media=%s drags=%d held=%d",
             fp.host == HOST_ON ? "on" : fp.host == HOST_PAIRING ? "pairing" : "off", fp.clicks, fp.rclicks, fp.mx, fp.my,
             fp.scroll, fp.media ? fp.media : "-", fp.drags, fp.held);
    return s;
}
const char *fake_phone_last(void) { return fp.last; }
const char *fake_music_report(void)
{
    static char s[48];
    float pos = fp.pos + (fp.playing ? lv_tick_elaps(fp.at) / 1000.0f : 0);
    snprintf(s, sizeof s, "music=%d:%d:%d:%d", fp.playing, (int)pos, fp.shuffle, fp.repeat);
    return s;
}
int fake_phone_shots(void) { return fp.shots; }

void fake_phone(char kind, int arg)
{
    if (kind == 'L') {
        if (arg && !phone_bt_on()) return;
        fp.app = arg == 3;
        fp.link = arg == 1 ? PHONE_PAIRING : arg >= 2 ? PHONE_ON : PHONE_OFF;
        phone_link(fp.link, 482913);
        if (fp.link == PHONE_ON) phone_volume(fp.vol), send_track();
        if (fp.link == PHONE_ON && !fp.app) phone_queue(fp.shuffle, fp.repeat); /* only an iPhone tells its modes */
    } else if (kind == 'H') {
        fp.noinput = arg != 0; /* the Android phone has (0) or has not (1) switched Bib's keys on */
    } else if (fp.link != PHONE_ON) {
        return; /* a phone that is not connected tells us nothing */
    } else if (kind == 'N') {
        int k = fp.note++ % (int)(sizeof notes / sizeof notes[0]);
        phone_note(++fp.uid, notes[k].app, notes[k].title, notes[k].text, notes[k].h, notes[k].m, false);
    } else if (kind == 'C') {
        if (arg == 1) phone_call(++fp.uid, "Мама", "мобильный");
        else if (arg == 2) phone_call_gone(); /* answered on the phone */
        else if (arg == 3) phone_call(++fp.uid, "Александра Константинопольская", "+372 5555 5555");
        else if (arg == 4) phone_call_talk(++fp.uid, "Александра Константинопольская", 3754);
        else phone_call(0, NULL, NULL);
    } else if (kind == 'M') {
        fp.music = arg != 0;
        fp.playing = fp.music, fp.pos = fp.music ? 102 : 0, fp.at = lv_tick_get();
        send_track();
    }
}

/* ---------- the other Bib ---------- */
static const uint8_t self_id[3] = {0xB0, 0xBA, 0x01}, biba_id[3] = {0xB1, 0xBA, 0x02};
static struct {
    bool here;
    int rssi, mood, flags, out, seq, got, got_seq;
    int phase, num, moves, cell, kind, reply, ack; /* its side of a game: 1 inviting, 2 playing, 3 off */
    int phase2, num2, moves2, cell2, reply2;       /* Bib's, as last heard */
    float since; /* ms since Bib last listened */
    int far;     /* the phones' relay: 0 none, 1 up, 2 the friend on it too */
    uint8_t far_said[FRIEND_MARKER];
    float far_since;
    bool old;     /* a Bib from before the keys: none of its own */
    int bib_key;  /* which parts of Bib's key it has heard */
} ff = {.mood = BIB_HAPPY, .since = 1e9f}; /* Bib listens at once */

static void biba_hears(const uint8_t *ours);
/* a pretend key exchange, as symmetric as the real one: the secret is both public keys XORed */
static uint8_t bib_pub[FRIEND_KEY];
static bool fake_keypair(uint8_t pub[FRIEND_KEY])
{
    for (int i = 0; i < FRIEND_KEY; i++) pub[i] = bib_pub[i] = 0x11;
    return true;
}
static bool fake_agree(const uint8_t their[FRIEND_KEY], uint8_t secret[FRIEND_SECRET])
{
    for (int i = 0; i < FRIEND_SECRET; i++) secret[i] = bib_pub[i] ^ their[i];
    return true;
}
static void biba_far_hears(const uint8_t *ours) /* Bib's marker, through the phones */
{
    if (ff.far == 2) biba_hears(ours);
}

void fake_friend(char kind, const char *arg)
{
    friend_self(self_id);
    friend_on_crypto(fake_keypair, fake_agree);
    if (kind == 'b') ff.here = *arg != 0, ff.rssi = atoi(arg);
    else if (kind == 'e') ff.out = atoi(arg), ff.seq = ff.seq % 15 + 1;
    else if (kind == 'i') ff.flags = atoi(arg) ? ff.flags | FRIEND_F_PETTED : ff.flags & ~FRIEND_F_PETTED;
    else if (kind == 'j' && bib_find_mood(arg) >= 0) ff.mood = bib_find_mood(arg);
    else if (kind == 'c') ff.flags |= FRIEND_F_MEETING, ff.old = !strcmp(arg, "old");
    else if (kind == 'z') friend_pair(biba_id, "Biba");
    else if (kind == 'y') ff.far = atoi(arg), ff.far_said[0] = 0, friend_on_far(biba_far_hears), friend_far(ff.far > 0, ff.far == 2);
    else if (kind == 'q') { /* a game: i it asks, a it takes Bib's invitation, d says no or leaves, m<cell> moves */
        if (*arg == 'i') ff.phase = 1, ff.num = ff.num % 15 + 1, ff.moves = ff.cell = ff.reply = ff.ack = 0, ff.kind = atoi(arg + 1);
        else if (*arg == 'a') ff.phase = 2, ff.num = ff.num2, ff.moves = ff.cell = ff.reply = ff.ack = 0;
        else if (*arg == 'd') ff.phase = 3, ff.num = ff.num2 ? ff.num2 : ff.num;
        else if (*arg == 'm') ff.moves = (ff.moves + 1) & 15, ff.cell = atoi(arg + 1);
        else if (*arg == 'r') ff.reply = atoi(arg + 1); /* its answer to Bib's newest move (a shot: 1 miss 2 hit 3 sunk) */
    }
}

static void biba_marker(uint8_t m[FRIEND_MARKER])
{
    const uint8_t plain[FRIEND_MARKER] = {'p', biba_id[0], biba_id[1], biba_id[2], (uint8_t)ff.mood, (uint8_t)ff.flags,
                                          (uint8_t)(ff.out ? ff.seq << 4 | ff.out : 0), (uint8_t)(ff.got_seq << 4)};
    memcpy(m, plain, sizeof plain);
    if (ff.phase == 1 && ff.phase2 == 2 && ff.num2 == ff.num) ff.phase = 2; /* Bib took its invitation */
    if (ff.phase) {
        m[0] = 'g', m[4] = (uint8_t)(ff.phase << 4 | ff.num), m[5] = (uint8_t)(ff.moves << 4 | ff.reply);
        m[6] = (uint8_t)(ff.kind << 4 | ff.ack), m[7] = (uint8_t)ff.cell;
    }
}

static void biba_hears(const uint8_t *ours)
{
    if (ours[0] == 'g') {
        int was = ff.moves2;
        ff.phase2 = ours[4] >> 4, ff.num2 = ours[4] & 15, ff.moves2 = ours[5] >> 4, ff.reply2 = ours[5] & 15, ff.cell2 = ours[7];
        if (ff.phase == 1 && ff.phase2 != 2) ff.kind = ours[6] >> 4; /* Bib's invitation names the game */
        if (ff.moves2 != was && ff.phase == 2) ff.ack = ff.moves2, ff.reply = 0; /* it takes each of Bib's moves at once */
        if (ff.phase == 1 && ff.phase2 == 2 && ff.num2 == ff.num) ff.phase = 2;
        if (ff.phase == 1 && ff.phase2 == 3 && ff.num2 == ff.num) ff.phase = 0; /* turned down */
        if (ff.phase == 1 && ff.phase2 == 1) ff.phase = 2, ff.num = ff.num2; /* both asked: Biba's id is the higher */
        return;
    }
    ff.phase2 = 0; /* and it hears ours: a feeling for it, its own one got */
    int f = ours[6] & 15, seq = ours[6] >> 4;
    if (f && seq != ff.got_seq) ff.got = f, ff.got_seq = seq;
    if (ff.out && ours[7] >> 4 == ff.seq) ff.out = 0;
}

static void biba_far_tick(float dt) /* as a real one: what changed at once, a game again every 15 s */
{
    if (!ff.far) return;
    friend_far(true, ff.far == 2);
    if (ff.far != 2) return;
    uint8_t m[FRIEND_MARKER];
    biba_marker(m);
    ff.far_since += dt;
    if (memcmp(m, ff.far_said, sizeof m) || (m[0] == 'g' && ff.far_since >= 15)) {
        memcpy(ff.far_said, m, sizeof m), ff.far_since = 0;
        friend_far_heard(m);
    }
}

void fake_friend_tick(float dt)
{
    int every, window;
    friend_self(self_id);
    biba_far_tick(dt);
    friend_listen(&every, &window);
    if (!phone_bt_on()) every = 0; /* the radio off: Bib hears nothing */
    ff.since += dt * 1000;
    if (!every || ff.since < every) return;
    ff.since = 0;
    if (!ff.here) return;
    uint8_t m[FRIEND_MARKER], ours[FRIEND_MARKER];
    biba_marker(m);
    friend_heard(m, FRIEND_MARKER, ff.rssi, "Biba");
    if (ff.flags & FRIEND_F_MEETING && !ff.old) /* and the parts of its key */
        for (int part = 0; part < FRIEND_KEY / 16; part++) {
            uint8_t k[FRIEND_AIR] = {'k', biba_id[0], biba_id[1], biba_id[2], (uint8_t)part};
            for (int i = 0; i < 16; i++) k[5 + i] = (uint8_t)(0x22 + 16 * part + i);
            friend_heard(k, FRIEND_AIR, ff.rssi, "Biba");
        }
    uint8_t air[FRIEND_AIR];
    if (friend_air(air) == FRIEND_AIR) ff.bib_key |= 1 << air[4];
    if (friend_marker(ours) == FRIEND_MARKER) biba_hears(ours);
    else ff.phase2 = 0;
}

const char *fake_friend_report(void)
{
    static char r[48];
    snprintf(r, sizeof r, "peer=%d pg=%d.%d.%d.%d pk=%d", ff.got, ff.phase2, ff.moves2, ff.cell2, ff.reply2, ff.bib_key);
    return r;
}

/* ---------- «Спросить»: the phone hears the recording a second later, the AI answers two after that ---------- */
static struct { int bytes, samples, mode; } fv = {.mode = 1}; /* mode: see fake_voice_phone */

static void fake_later(lv_timer_cb_t cb, int ms) { lv_timer_set_repeat_count(lv_timer_create(cb, ms, NULL), 1); }

static void fake_answer(lv_timer_t *t)
{
    (void)t;
    if (fv.mode == 3) { ask_line("error нет интернета на телефоне"); return; }
    if (fv.mode == 5) { ask_line("error на сегодня твои вопросы кончились"); return; }
    ask_line("part Погоду я отсюда не вижу: интернета у меня нет. ");
    ask_line("part Загляни в «Погоду» в меню, там всё есть.");
    if (fv.mode == 4) {
        ask_line("part  А ещё лучше посмотри в окно: если люди под зонтами, бери зонт и ты, а если в шортах, ");
        ask_line("part то и тебе можно. Я бы сходил с тобой, только положи меня в карман поглубже, чтобы не промок.");
    }
    if (fv.mode == 7) ask_line("part  ¦ ilmateenistus.ee");
    ask_line("done");
}

static void fake_heard(lv_timer_t *t)
{
    (void)t;
    if (fv.mode != 2) ask_line("think");
    ask_line("heard привет, Биб, какая завтра погода");
    if (fv.mode != 2 && fv.mode != 6) fake_later(fake_answer, 2000);
}

static bool fake_voice(const uint8_t *adpcm, int bytes, int samples)
{
    (void)adpcm;
    if (!fv.mode) return false;
    fv.bytes = bytes, fv.samples = samples;
    fake_later(fake_heard, 1000);
    return true;
}

/* the answer read aloud: three seconds of a tone, the fourth packet lost once so that it is asked for again */
static struct { uint8_t data[3 * ASK_RATE / 2]; int at; bool lost; lv_timer_t *t; } fs;

static void fake_say_send(lv_timer_t *t)
{
    (void)t;
    for (int k = 0; k < 12 && fs.at < (int)sizeof fs.data; k++) {
        uint8_t p[244] = {(uint8_t)fs.at, (uint8_t)(fs.at >> 8), (uint8_t)(fs.at >> 16), 0};
        int n = (int)sizeof fs.data - fs.at < 240 ? (int)sizeof fs.data - fs.at : 240;
        memcpy(p + 4, fs.data + fs.at, (size_t)n);
        fs.at += n;
        if (fs.at == 4 * 240 && !fs.lost) { fs.lost = true; continue; }
        int again = ask_say_data(p, n + 4);
        if (again >= 0) fs.at = again;
    }
}

static void fake_say_begin(lv_timer_t *t)
{
    (void)t;
    if (fv.mode == 8) { ask_line("nosay нет голоса на телефоне"); return; }
    static int16_t pcm[3 * ASK_RATE];
    for (int i = 0; i < 3 * ASK_RATE; i++) pcm[i] = (int16_t)((i / 20 & 1 ? 6000 : -6000));
    ask_adpcm(pcm, 3 * ASK_RATE, fs.data);
    fs.at = 0, fs.lost = false;
    char line[24];
    snprintf(line, sizeof line, "say %d", (int)sizeof fs.data);
    ask_line(line);
    fs.t = lv_timer_create(fake_say_send, 20, NULL);
}

static void fake_say(bool start)
{
    if (fs.t) lv_timer_delete(fs.t), fs.t = NULL;
    if (start) fake_later(fake_say_begin, 400);
}

void fake_voice_init(void) { ask_on_send(fake_voice), ask_on_say(fake_say); }
void fake_voice_phone(int mode) { fv.mode = mode; }
const char *fake_voice_report(void)
{
    static char r[40];
    snprintf(r, sizeof r, "vsent=%d/%d", fv.bytes, fv.samples);
    return r;
}
