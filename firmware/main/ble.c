/* The iPhone link over BLE (NimBLE), with nothing to install on the phone.
   Bib advertises asking for Apple's notification and media services; the phone pairs once (numeric comparison: the
   same 6 digits on both screens) and bonds. Then, as a GATT client of the phone:
     ANCS  notifications and incoming calls -> phone_note / phone_call; dismiss, decline go back
     AMS   now playing (title, artist, duration, position, volume, shuffle, repeat) -> phone_track, phone_queue;
           play/pause, tracks, volume, the next shuffle and repeat modes go back
     CTS   the phone's clock and time zone -> the system clock (Bib's day and the clock app)
   Bib is also a tiny Bluetooth keyboard with two media keys (HID): iOS lists keyboards in Settings -> Bluetooth
   (a plain BLE device it would not show), and "volume up" is the Camera app's shutter.
   To a computer Bib is a mouse, page keys and media keys (a second HID service, last in the table so the iPhone's
   cached handles stay put): the remote app and the music app. Its report map has the keyboard only for the computer's
   connection; the phone reads a mouse alone, or iOS would hide its on-screen keyboard. Connections: the phone, the debug
   page and a computer; a second one that asks for encryption is the computer, a first one that turns out to have
   neither notifications nor music is a computer too, and a computer once seen is known by its address.
   Everything the UI sees goes through phone.h, like the simulator's fake phone. */
#include "lang.h"
#include "ask.h"
#include "bib.h"
#include "board.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "nvs.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "friend.h"
#include "phone.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "shell.h"
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

static const char *TAG = "ble";
void ble_store_config_init(void);

/* ---------- Apple's UUIDs ---------- */
static ble_uuid128_t ANCS, ANCS_NS, ANCS_CP, ANCS_DS, AMS, AMS_RC, AMS_EU;
static const ble_uuid16_t CTS = BLE_UUID16_INIT(0x1805), CTS_TIME = BLE_UUID16_INIT(0x2A2B), CTS_LOCAL = BLE_UUID16_INIT(0x2A0F),
                          CCCD = BLE_UUID16_INIT(0x2902);

static void trim_utf8(char *s) /* a string cut short must not end inside a character */
{
    int n = (int)strlen(s), i = n;
    while (i > 0 && ((unsigned char)s[i - 1] & 0xC0) == 0x80) i--;
    if (i > 0) {
        unsigned c = (unsigned char)s[i - 1];
        int need = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (n - (i - 1) < need) s[i - 1] = 0;
    }
}

static void uuid(ble_uuid128_t *u, const char *s) /* "7905F431-B5CE-..." -> little-endian bytes */
{
    u->u.type = BLE_UUID_TYPE_128;
    int n = 15;
    for (; *s && n >= 0; s++) {
        if (*s == '-') continue;
        unsigned v;
        sscanf(s, "%2x", &v);
        u->value[n--] = (uint8_t)v;
        s++;
    }
}

/* ---------- connection state ---------- */
static struct {
    uint8_t own_addr;
    uint16_t conn;
    bool connected, numcmp, ready; /* ready: discovery done, ANCS requests may go */
    uint16_t svc_start, svc_end; /* the service being looked at */
    uint16_t ns, cp, ds, rc, eu, ct, lt; /* characteristic value handles, 0 = not there */
    uint16_t cccd;
    int step, retries;
    bool is_phone; /* it said so (Appearance): never taken for a computer, however slow its services are */
    uint32_t call_uid;
} b = {.conn = BLE_HS_CONN_HANDLE_NONE};

static void advertise(void);
static void friend_seen(const struct ble_gap_disc_desc *d);
static void step(void);
static void key(uint8_t bits);
static uint16_t keys_to(void);
static void host_take(uint16_t conn);
static uint16_t pair_conn = BLE_HS_CONN_HANDLE_NONE; /* the connection the numeric comparison is for */

static void ui(void (*fn)(void *), void *arg) /* run UI code under the LVGL lock */
{
    ui_lock();
    fn(arg);
    ui_unlock();
}
static void ui_link_off(void *a) { (void)a; phone_link(ble_app_here() ? PHONE_ON : PHONE_OFF, 0); } /* the app may stand in */
static void ui_link_on(void *a) { (void)a; phone_link(PHONE_ON, 0); }
static void ui_link_pair(void *a) { phone_link(PHONE_PAIRING, *(uint32_t *)a); }

/* ---------- ANCS: notifications ---------- */
#define Q_MAX 24
static struct { uint32_t uid; uint8_t category; bool quiet; } q[Q_MAX]; /* waiting for their attributes */
static int q_n;
static bool fetching;
static uint8_t ds_buf[800];
static int ds_len;

static const char *app_name(const char *bundle) /* the apps people have; anything else by its last word */
{
    static const struct { const char *id, *name; tx_t tx; } known[] = { /* name NULL: .tx */
        {"ph.telegra.Telegraph", "Telegram", 0}, {"com.burbn.instagram", "Instagram", 0}, {"net.whatsapp.WhatsApp", "WhatsApp", 0},
        {"com.apple.MobileSMS", NULL, TX_APP_MESSAGES}, {"com.apple.mobilephone", NULL, TX_APP_PHONE}, {"com.apple.mobilemail", NULL, TX_APP_MAIL},
        {"com.apple.mobilecal", NULL, TX_APP_CALENDAR}, {"com.apple.reminders", NULL, TX_APP_REMINDERS}, {"com.google.Gmail", "Gmail", 0},
        {"com.vk.vkclient", "VK", 0}, {"com.apple.facetime", "FaceTime", 0}, {"com.spotify.client", "Spotify", 0},
    };
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++)
        if (!strcmp(bundle, known[i].id)) return known[i].name ? known[i].name : tr(known[i].tx);
    const char *dot = strrchr(bundle, '.');
    return dot ? dot + 1 : bundle;
}

static void ancs_fetch(void)
{
    if (fetching || !q_n || !b.cp || !b.ready) return;
    /* Get Notification Attributes: app id, title (64), message (480), date */
    uint8_t cmd[] = {0, 0, 0, 0, 0, 0, 1, 64, 0, 3, 480 & 255, 480 >> 8, 5};
    memcpy(&cmd[1], &q[0].uid, 4);
    fetching = true, ds_len = 0;
    if (ble_gattc_write_flat(b.conn, b.cp, cmd, sizeof cmd, NULL, NULL)) fetching = false;
}

typedef struct { uint32_t uid; uint8_t category; bool quiet; char app[64], title[66], text[482], date[20]; } note_t;

static void ui_note(void *a)
{
    note_t *n = a;
    if (n->category == 1) { /* an incoming call: the title is who is calling */
        b.call_uid = n->uid;
        phone_call(n->uid, n->title[0] ? n->title : tr(TX_CALL), tr(TX_INCOMING));
        return;
    }
    if (n->category == 2 && !n->quiet) bib_phone(BIB_CALL_MISSED); /* the iPhone says so itself; an answered call just goes */
    int h = 0, m = 0;
    if (strlen(n->date) >= 13) sscanf(n->date + 9, "%2d%2d", &h, &m); /* yyyyMMdd'T'HHmmSS */
    phone_note(n->uid, app_name(n->app), n->title[0] ? n->title : app_name(n->app), n->text, h, m, n->quiet);
}

static void ancs_data(const uint8_t *d, int len) /* Data Source: replies may span notifications */
{
    if (ds_len + len > (int)sizeof ds_buf) ds_len = 0;
    memcpy(ds_buf + ds_len, d, len);
    ds_len += len;
    if (ds_len < 5 || ds_buf[0] != 0) return;
    static note_t n;
    memset(&n, 0, sizeof n);
    memcpy(&n.uid, ds_buf + 1, 4);
    int pos = 5, got = 0;
    while (got < 4 && pos + 3 <= ds_len) {
        int id = ds_buf[pos], alen = ds_buf[pos + 1] | ds_buf[pos + 2] << 8;
        if (pos + 3 + alen > ds_len) return; /* the rest is still coming */
        char *dst = id == 0 ? n.app : id == 1 ? n.title : id == 3 ? n.text : id == 5 ? n.date : NULL;
        size_t cap = id == 0 ? sizeof n.app : id == 1 ? sizeof n.title : id == 3 ? sizeof n.text : sizeof n.date;
        if (dst) {
            int c = alen < (int)cap - 1 ? alen : (int)cap - 1;
            memcpy(dst, ds_buf + pos + 3, c);
            dst[c] = 0;
            trim_utf8(dst);
        }
        pos += 3 + alen, got++;
    }
    if (got < 4) return;
    ds_len = 0, fetching = false;
    if (q_n && q[0].uid == n.uid) {
        n.category = q[0].category, n.quiet = q[0].quiet;
        memmove(&q[0], &q[1], sizeof q[0] * --q_n);
        ui(ui_note, &n);
    }
    ancs_fetch();
}

static void ui_gone(void *a)
{
    uint32_t uid = *(uint32_t *)a;
    if (uid == b.call_uid) phone_call_gone(), b.call_uid = 0;
    phone_note_gone(uid);
}

static void ancs_source(const uint8_t *d, int len) /* Notification Source: event, flags, category, count, uid */
{
    if (len < 8) return;
    uint32_t uid;
    memcpy(&uid, d + 4, 4);
    if (d[0] == 2) { ui(ui_gone, &uid); return; } /* removed */
    if (d[0] != 0 || q_n >= Q_MAX) return;        /* only new ones */
    if (d[2] != 1 && phone_privacy() == PHONE_PRIV_OFF) return; /* notifications off: their contents never leave the phone; calls (category 1) still ring */
    q[q_n++] = (typeof(q[0])){uid, d[2], (d[1] & 0x04) != 0}; /* pre-existing: into the list without a banner */
    ancs_fetch();
}

static void ancs_action(uint32_t uid, uint8_t action) /* 1 negative: clear, decline */
{
    if (!b.cp) return;
    uint8_t cmd[6] = {2, 0, 0, 0, 0, action};
    memcpy(&cmd[1], &uid, 4);
    ble_gattc_write_flat(b.conn, b.cp, cmd, sizeof cmd, NULL, NULL);
}

/* ---------- AMS: now playing ---------- */
static struct { char title[64], artist[48]; float dur, pos; bool playing; float vol; int shuffle, repeat; } np = {.shuffle = -1, .repeat = -1};

static void ui_track(void *a)
{
    (void)a;
    phone_track(np.title[0] ? np.title : NULL, np.artist, (int)np.dur, np.pos, np.playing);
}
static void ui_volume(void *a) { (void)a; phone_volume(np.vol); }
static void ui_queue(void *a) { (void)a; phone_queue(np.shuffle, np.repeat); }

static void ams_update(const uint8_t *d, int len) /* entity, attribute, flags, value */
{
    if (len < 3) return;
    char v[80];
    int n = len - 3 < (int)sizeof v - 1 ? len - 3 : (int)sizeof v - 1;
    memcpy(v, d + 3, n);
    v[n] = 0;
    if (d[0] == 0 && d[1] == 1) { /* player: "state,rate,elapsed" */
        int state = 0;
        float rate = 0, elapsed = 0;
        sscanf(v, "%d,%f,%f", &state, &rate, &elapsed);
        np.playing = state == 1, np.pos = elapsed;
    } else if (d[0] == 0 && d[1] == 2) {
        np.vol = strtof(v, NULL);
        ui(ui_volume, NULL);
        return;
    } else if (d[0] == 1 && (d[1] == 2 || d[1] == 3)) { /* the queue: shuffle, repeat (0 off, 1 one, 2 all) */
        *(d[1] == 2 ? &np.shuffle : &np.repeat) = atoi(v);
        ui(ui_queue, NULL);
        return;
    } else if (d[0] == 2 && d[1] == 0) snprintf(np.artist, sizeof np.artist, "%.47s", v), trim_utf8(np.artist);
    else if (d[0] == 2 && d[1] == 2) snprintf(np.title, sizeof np.title, "%.63s", v), trim_utf8(np.title);
    else if (d[0] == 2 && d[1] == 3) np.dur = strtof(v, NULL);
    ui(ui_track, NULL);
}

/* ---------- commands from the UI (called in the LVGL task) ---------- */
static bool app_phone; /* the Bib app (Android) on the debug link stands in for the iPhone */
void ble_app_phone(bool on) { app_phone = on; }
bool ble_app_here(void) { return app_phone && ble_debug_on(); }

static void command(int cmd, uint32_t uid)
{
    if ((cmd == PHONE_SHUFFLE || cmd == PHONE_REPEAT) && !app_phone) { /* AMS: Advance Shuffle Mode 8, Advance Repeat Mode 7 */
        uint8_t rc = cmd == PHONE_SHUFFLE ? 8 : 7;
        if (b.rc) ble_gattc_write_flat(b.conn, b.rc, &rc, 1, NULL, NULL);
        return;
    }
    if (cmd == PHONE_CALL_MUTE) key(0x02); /* volume down: a phone that listens to Bib's keys silences its ringer (the app does it otherwise) */
    if (cmd >= PHONE_FIND_PHONE) { /* only the app can do these (seeking too); a web page ignores them */
        if (ble_debug_on()) {
            char t[48];
            snprintf(t, sizeof t, "@A %s %u\n", phone_command_name(cmd), (unsigned)uid);
            debug_put(t);
        }
        return;
    }
    if (app_phone && cmd <= PHONE_VOL_DOWN) { /* dismiss, a call declined, music: back to the app */
        char t[48];
        snprintf(t, sizeof t, "@A %s %u\n", phone_command_name(cmd), (unsigned)uid);
        debug_put(t);
        return;
    }
    static const uint8_t remote[] = {[PHONE_PLAY_PAUSE] = 2, [PHONE_NEXT] = 3, [PHONE_PREV] = 4, [PHONE_VOL_UP] = 5, [PHONE_VOL_DOWN] = 6};
    switch (cmd) {
    case PHONE_NOTE_DISMISS: ancs_action(uid, 1); break;
    case PHONE_CALL_DECLINE: ancs_action(uid, 1); break;
    case PHONE_PLAY_PAUSE:
    case PHONE_NEXT:
    case PHONE_PREV:
    case PHONE_VOL_UP:
    case PHONE_VOL_DOWN:
        if (b.rc) ble_gattc_write_flat(b.conn, b.rc, &remote[cmd], 1, NULL, NULL);
        break;
    case PHONE_PAIR_OK:
    case PHONE_PAIR_CANCEL:
        if (b.numcmp) {
            struct ble_sm_io io = {.action = BLE_SM_IOACT_NUMCMP, .numcmp_accept = cmd == PHONE_PAIR_OK};
            ble_sm_inject_io(pair_conn, &io);
            b.numcmp = false;
        }
        break;
    case PHONE_SHUTTER: key(0x01); break; /* volume up */
    }
}

/* ---------- CTS: the clock ---------- */
static int cts_tz = -10000;
static int on_read(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    uint8_t v[10] = {0};
    uint16_t n = 0;
    if (!err->status && attr) ble_hs_mbuf_to_flat(attr->om, v, sizeof v, &n);
    if (!err->status && arg == &b.lt && n >= 2) cts_tz = ((int8_t)v[0] + v[1]) * 15; /* zone and DST, in 15 min units */
    if (!err->status && arg == &b.ct && n >= 7) {
        struct tm t = {.tm_year = (v[0] | v[1] << 8) - 1900, .tm_mon = v[2] - 1, .tm_mday = v[3], .tm_hour = v[4], .tm_min = v[5], .tm_sec = v[6]};
        int zone = cts_tz > -10000 ? cts_tz : tz_min;
        struct timeval tv = {.tv_sec = mktime(&t) - zone * 60}; /* the phone tells local time; the system keeps UTC */
        settimeofday(&tv, NULL);
        tz_set(zone);
        ESP_LOGI(TAG, "time from the iPhone: %04d-%02d-%02d %02d:%02d, UTC%+d min", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, zone);
    }
    if (err->status != BLE_HS_EDONE) step();
    return 0;
}

/* ---------- who we have met: computers and phones, by identity address, kept in NVS ---------- */
#define HOSTS_MAX 4
static ble_addr_t hosts[HOSTS_MAX]; /* computers seen before (identity addresses), newest first, kept in NVS */
static int hosts_n;
static ble_addr_t phones[HOSTS_MAX]; /* and phones: the ones with notifications or music */
static int phones_n;

static bool addr_in(uint16_t conn, const ble_addr_t *list, int n)
{
    struct ble_gap_conn_desc d;
    if (ble_gap_conn_find(conn, &d)) return false;
    for (int i = 0; i < n; i++)
        if (!ble_addr_cmp(&list[i], &d.peer_id_addr)) return true;
    return false;
}

static bool addr_add(uint16_t conn, ble_addr_t *list, int *n, const char *key) /* true if it is new */
{
    struct ble_gap_conn_desc d;
    if (ble_gap_conn_find(conn, &d) || addr_in(conn, list, *n)) return false;
    memmove(&list[1], &list[0], sizeof list[0] * (HOSTS_MAX - 1));
    list[0] = d.peer_id_addr;
    if (*n < HOSTS_MAX) (*n)++;
    nvs_handle_t h;
    if (nvs_open("keypet", NVS_READWRITE, &h) != ESP_OK) return true;
    if (nvs_set_blob(h, key, list, sizeof list[0] * (size_t)*n) == ESP_OK) nvs_commit(h);
    nvs_close(h);
    return true;
}

static bool phone_known(uint16_t conn) { return addr_in(conn, phones, phones_n); }

/* ---------- guests: the Bib app and the web pages ----------
   Their channel (the debug service) takes only a paired, encrypted link that the owner confirmed on Bib by the code. A
   guest says so first, on the knock characteristic (no pairing needed for that), so that Bib does not take it for the
   iPhone or a computer and leaves the pairing to it. The app's phone is remembered by address: Android may connect to
   it by itself (it lists a HID service), and it must get the mouse-only map, or it would hide its on-screen keyboard. */
static ble_addr_t guest_addrs[HOSTS_MAX];
static int guests_n;
static uint8_t guest[8]; /* per connection handle: 1 a web page, 2 the app */

static bool is_guest(uint16_t c) { return (c < 8 && guest[c]) || addr_in(c, guest_addrs, guests_n); }

/* ---------- discovery, one GATT procedure after another ---------- */
static int on_written(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    step();
    return 0;
}

static int on_svc(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_svc *svc, void *arg)
{
    if (!err->status && svc) b.svc_start = svc->start_handle, b.svc_end = svc->end_handle;
    if (err->status) step(); /* done (or not found) */
    return 0;
}

static int on_chr(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_chr *c, void *arg)
{
    if (!err->status && c) {
        const ble_uuid_t *u = &c->uuid.u;
        if (!ble_uuid_cmp(u, &ANCS_NS.u)) b.ns = c->val_handle;
        else if (!ble_uuid_cmp(u, &ANCS_CP.u)) b.cp = c->val_handle;
        else if (!ble_uuid_cmp(u, &ANCS_DS.u)) b.ds = c->val_handle;
        else if (!ble_uuid_cmp(u, &AMS_RC.u)) b.rc = c->val_handle;
        else if (!ble_uuid_cmp(u, &AMS_EU.u)) b.eu = c->val_handle;
        else if (!ble_uuid_cmp(u, &CTS_TIME.u)) b.ct = c->val_handle;
        else if (!ble_uuid_cmp(u, &CTS_LOCAL.u)) b.lt = c->val_handle;
    }
    if (err->status) step();
    return 0;
}

static int on_dsc(uint16_t conn, const struct ble_gatt_error *err, uint16_t chr, const struct ble_gatt_dsc *d, void *arg)
{
    if (!err->status && d && !b.cccd && !ble_uuid_cmp(&d->uuid.u, &CCCD.u)) b.cccd = d->handle;
    if (err->status) step();
    return 0;
}

static bool find_svc(const ble_uuid_t *u)
{
    b.svc_start = b.svc_end = 0;
    return !ble_gattc_disc_svc_by_uuid(b.conn, u, on_svc, NULL);
}
static bool find_chrs(void) { return b.svc_start && !ble_gattc_disc_all_chrs(b.conn, b.svc_start, b.svc_end, on_chr, NULL); }
static bool find_cccd(uint16_t val, uint16_t end)
{
    b.cccd = 0;
    return val && !ble_gattc_disc_all_dscs(b.conn, val, end, on_dsc, NULL);
}
static bool subscribe(void)
{
    static const uint8_t on[2] = {1, 0};
    return b.cccd && !ble_gattc_write_flat(b.conn, b.cccd, on, 2, on_written, NULL);
}

static uint16_t ancs_end, ams_end;
static struct ble_npl_callout again; /* runs in the host task, like the GATT callbacks */
static void step(void);
static void look_again(struct ble_npl_event *ev) { (void)ev; if (b.connected) b.step = 0, step(); }

static void step(void)
{
    for (;;) {
        bool started = false;
        switch (b.step++) {
        case 0: started = find_svc(&ANCS.u); break;
        case 1: ancs_end = b.svc_end, started = find_chrs(); break;
        case 2: started = find_svc(&AMS.u); break;
        case 3: ams_end = b.svc_end, started = find_chrs(); break;
        case 4: started = find_svc(&CTS.u); break;
        case 5: started = find_chrs(); break;
        /* Data Source before Notification Source, as Apple asks: no reply may be missed */
        case 6: started = find_cccd(b.ds, ancs_end); break;
        case 7: started = subscribe(); break;
        case 8: started = find_cccd(b.ns, ancs_end); break;
        case 9: started = subscribe(); break;
        case 10: started = find_cccd(b.eu, ams_end); break;
        case 11: started = subscribe(); break;
        case 12: { /* the player's state and volume */
            static const uint8_t player[] = {0, 1, 2};
            started = b.eu && !ble_gattc_write_flat(b.conn, b.eu, player, sizeof player, on_written, NULL);
            break;
        }
        case 13: { /* the track's artist, title and duration */
            static const uint8_t track[] = {2, 0, 2, 3};
            started = b.eu && !ble_gattc_write_flat(b.conn, b.eu, track, sizeof track, on_written, NULL);
            break;
        }
        case 14: { /* the queue's shuffle and repeat modes */
            static const uint8_t queue[] = {1, 2, 3};
            started = b.eu && !ble_gattc_write_flat(b.conn, b.eu, queue, sizeof queue, on_written, NULL);
            break;
        }
        case 15: started = b.lt && !ble_gattc_read(b.conn, b.lt, on_read, &b.lt); break;
        case 16: started = b.ct && !ble_gattc_read(b.conn, b.ct, on_read, &b.ct); break;
        case 17:
            if (!b.ns && !b.eu && !b.ct && b.retries++ < 3) { /* nothing at all: the phone was not ready to be asked yet */
                ESP_LOGW(TAG, "no services found, looking again in 2 s");
                ble_npl_callout_reset(&again, ble_npl_time_ms_to_ticks32(2000));
                return;
            }
            if (!b.ns && !b.eu && !b.is_phone) { /* no notifications and no music: a computer, for the remote; the phone's place is free */
                uint16_t c = b.conn;
                b = (typeof(b)){.own_addr = b.own_addr, .conn = BLE_HS_CONN_HANDLE_NONE};
                ui(ui_link_off, NULL);
                host_take(c);
                return;
            }
            ESP_LOGI(TAG, "iPhone ready: ANCS %s, AMS %s, CTS %s", b.ns && b.ds && b.cp ? "yes" : "no", b.eu && b.rc ? "yes" : "no", b.ct ? "yes" : "no");
            if (addr_add(b.conn, phones, &phones_n, "phones")) /* a new phone: it may have read the computer's keys */
                ble_svc_gatt_changed(0x0001, 0xFFFF);
            b.ready = true;
            ui(ui_link_on, NULL);
            ancs_fetch(); /* what queued up while we were looking around */
            return;
        default: return;
        }
        if (started) return; /* its callback comes back here */
    }
}

/* ---------- our own services: a two-key HID keyboard, the battery, who we are ---------- */
static const uint8_t report_map[] = {
    0x05, 0x0C,       /* usage page: consumer */
    0x09, 0x01,       /* usage: consumer control */
    0xA1, 0x01,       /* collection: application */
    0x85, 0x01,       /*   report id 1 */
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02, /* two 1-bit buttons */
    0x09, 0xE9,       /*   volume up: the Camera app's shutter */
    0x09, 0xEA,       /*   volume down */
    0x81, 0x02,       /*   input */
    0x95, 0x06, 0x81, 0x03, /* padding to a byte */
    0xC0,
};
/* The computer's, in its own service: a mouse with three buttons, x, y and a wheel (relative, report id 1), a keyboard
   (id 2: modifiers, reserved, six keys) and media keys (id 3: one consumer usage). The phone gets the mouse alone. */
#define MOUSE_MAP                                                                                                        \
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, /* generic desktop: mouse, application */                                      \
        0x85, 0x01,                     /*   report id 1 */                                                            \
        0x09, 0x01, 0xA1, 0x00,         /*   pointer, physical */                                                      \
        0x05, 0x09, 0x19, 0x01, 0x29, 0x03, /* buttons 1..3 */                                                         \
        0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x03, /* + padding */ \
        0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, /* x, y, wheel: -127..127, relative */                         \
        0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x03, 0x81, 0x06, 0xC0, 0xC0
static const uint8_t mouse_map[] = {MOUSE_MAP};
static const uint8_t host_map[] = {
    MOUSE_MAP,
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, /* generic desktop: keyboard, application */
    0x85, 0x02,                         /*   report id 2 */
    0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, /* modifiers */
    0x95, 0x01, 0x75, 0x08, 0x81, 0x01, /*   reserved byte */
    0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, /* six keys */
    0xC0,
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, /* consumer control, application */
    0x85, 0x03,                         /*   report id 3 */
    0x15, 0x00, 0x26, 0xFF, 0x03, 0x19, 0x00, 0x2A, 0xFF, 0x03, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00, /* one usage */
    0xC0,
};
#define HOST_REPORT(id) ((void *)(intptr_t)(id)) /* the access callback's arg in the computer's service: its report id */
static uint16_t report_handle, battery_handle, mouse_handle, keys_handle, media_handle;
static uint16_t host_conn = BLE_HS_CONN_HANDLE_NONE; /* the computer */

static int read_flat(struct ble_gatt_access_ctxt *ctxt, const void *v, int n)
{
    return os_mbuf_append(ctxt->om, v, n) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
}

static int hid_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    uint16_t id = ble_uuid_u16(ctxt->chr ? ctxt->chr->uuid : ctxt->dsc->uuid);
    static const uint8_t info[4] = {0x11, 0x01, 0x00, 0x02}, ref[2] = {1, 1}, zero = 0, protocol = 1;
    static const uint8_t pnp[7] = {0x02, 0x5E, 0x04, 0x01, 0x00, 0x01, 0x00}; /* USB vendor id space, product 1, v1 */
    static const uint8_t still[8] = {0}, host_ref[3][2] = {{1, 1}, {2, 1}, {3, 1}};
    static const int still_n[3] = {4, 8, 2}; /* mouse, keyboard, media */
    int rid = (int)(intptr_t)arg; /* 0: the phone's service */
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR || ctxt->op == BLE_GATT_ACCESS_OP_WRITE_DSC) return 0; /* control point */
    switch (id) {
    case 0x2A4A: return read_flat(ctxt, info, 4);                            /* HID information */
    case 0x2A4B:                                                             /* report map */
        if (!rid) return read_flat(ctxt, report_map, sizeof report_map);
        /* the keys go to everyone but a phone we know (a keyboard on an iPhone hides its on-screen one). macOS reads this
           once, at pairing, and keeps it even when told the services changed: a computer must not get the short one */
        return phone_known(conn) || is_guest(conn) ? read_flat(ctxt, mouse_map, sizeof mouse_map) : read_flat(ctxt, host_map, sizeof host_map);
    case 0x2A4D: return rid ? read_flat(ctxt, still, still_n[rid - 1]) : read_flat(ctxt, &zero, 1); /* the report: nothing pressed */
    case 0x2908: return read_flat(ctxt, rid ? host_ref[rid - 1] : ref, 2);   /* report reference: id, input */
    case 0x2A4E: return read_flat(ctxt, &protocol, 1);                        /* protocol mode: report */
    case 0x2A50: return read_flat(ctxt, pnp, 7);                              /* PnP id */
    case 0x2A29: return read_flat(ctxt, "KeyPet", 6);                         /* manufacturer */
    case 0x2A19: {                                                            /* battery level */
        int pct = shell_battery_level(NULL);
        uint8_t v = pct < 0 ? 100 : (uint8_t)pct;
        return read_flat(ctxt, &v, 1);
    }
    }
    return BLE_ATT_ERR_UNLIKELY;
}

static int dbg_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg);
static int knock_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg);
static int ota_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg);
static ble_uuid128_t OTA, OTA_RX;
static ble_uuid128_t DBG, DBG_RX, DBG_TX, KNOCK, KNOCK_RX;
static uint16_t dbg_tx;

#define HOST_INPUT(id, handle) /* an input report of the computer's service, with its reference (id, input) */             \
    {.uuid = BLE_UUID16_DECLARE(0x2A4D), .access_cb = hid_access, .arg = HOST_REPORT(id), .val_handle = &handle,            \
     .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_READ_ENC,                                        \
     .descriptors = (struct ble_gatt_dsc_def[]){{.uuid = BLE_UUID16_DECLARE(0x2908), .att_flags = BLE_ATT_F_READ | BLE_ATT_F_READ_ENC, \
                                                 .access_cb = hid_access, .arg = HOST_REPORT(id)}, {0}}}
static const struct ble_gatt_svc_def services[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = BLE_UUID16_DECLARE(0x1812),
     .characteristics = (struct ble_gatt_chr_def[]){
         {.uuid = BLE_UUID16_DECLARE(0x2A4A), .access_cb = hid_access, .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC},
         {.uuid = BLE_UUID16_DECLARE(0x2A4B), .access_cb = hid_access, .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC},
         {.uuid = BLE_UUID16_DECLARE(0x2A4D), .access_cb = hid_access, .val_handle = &report_handle,
          .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_READ_ENC,
          .descriptors = (struct ble_gatt_dsc_def[]){{.uuid = BLE_UUID16_DECLARE(0x2908), .att_flags = BLE_ATT_F_READ | BLE_ATT_F_READ_ENC,
                                                      .access_cb = hid_access}, {0}}},
         {.uuid = BLE_UUID16_DECLARE(0x2A4C), .access_cb = hid_access, .flags = BLE_GATT_CHR_F_WRITE_NO_RSP},
         {.uuid = BLE_UUID16_DECLARE(0x2A4E), .access_cb = hid_access, .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE_NO_RSP},
         {0}}},
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = BLE_UUID16_DECLARE(0x180F),
     .characteristics = (struct ble_gatt_chr_def[]){
         {.uuid = BLE_UUID16_DECLARE(0x2A19), .access_cb = hid_access, .val_handle = &battery_handle,
          .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY}, {0}}},
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &DBG.u,
     .characteristics = (struct ble_gatt_chr_def[]){
         {.uuid = &DBG_RX.u, .access_cb = dbg_access, /* only a paired link, confirmed by the code on both screens */
          .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN},
         {.uuid = &DBG_TX.u, .access_cb = dbg_access, .val_handle = &dbg_tx, .flags = BLE_GATT_CHR_F_NOTIFY}, {0}}},
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = BLE_UUID16_DECLARE(0x180A),
     .characteristics = (struct ble_gatt_chr_def[]){
         {.uuid = BLE_UUID16_DECLARE(0x2A50), .access_cb = hid_access, .flags = BLE_GATT_CHR_F_READ},
         {.uuid = BLE_UUID16_DECLARE(0x2A29), .access_cb = hid_access, .flags = BLE_GATT_CHR_F_READ}, {0}}},
    /* last: the computer's (added after the rest so the handles the iPhone has cached do not move) */
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = BLE_UUID16_DECLARE(0x1812),
     .characteristics = (struct ble_gatt_chr_def[]){
         {.uuid = BLE_UUID16_DECLARE(0x2A4A), .access_cb = hid_access, .arg = HOST_REPORT(1), .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC},
         {.uuid = BLE_UUID16_DECLARE(0x2A4B), .access_cb = hid_access, .arg = HOST_REPORT(1), .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC},
         HOST_INPUT(1, mouse_handle),
         HOST_INPUT(2, keys_handle),
         HOST_INPUT(3, media_handle),
         {.uuid = BLE_UUID16_DECLARE(0x2A4C), .access_cb = hid_access, .arg = HOST_REPORT(1), .flags = BLE_GATT_CHR_F_WRITE_NO_RSP},
         {.uuid = BLE_UUID16_DECLARE(0x2A4E), .access_cb = hid_access, .arg = HOST_REPORT(1), .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE_NO_RSP},
         {0}}},
    /* the knock: a guest says it is one before pairing (nothing else here, and nothing to read) */
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &KNOCK.u,
     .characteristics = (struct ble_gatt_chr_def[]){
         {.uuid = &KNOCK_RX.u, .access_cb = knock_access, .flags = BLE_GATT_CHR_F_WRITE}, {0}}},
    /* the update's data (ota.c): only the paired link, confirmed on Bib */
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &OTA.u,
     .characteristics = (struct ble_gatt_chr_def[]){
         {.uuid = &OTA_RX.u, .access_cb = ota_access,
          .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN}, {0}}},
    {0},
};

static void key(uint8_t bits) /* press, then release */
{
    uint16_t c = keys_to();
    if (c == BLE_HS_CONN_HANDLE_NONE || !report_handle) return;
    uint8_t up = 0;
    ble_gatts_notify_custom(c, report_handle, ble_hs_mbuf_from_flat(&bits, 1));
    ble_gatts_notify_custom(c, report_handle, ble_hs_mbuf_from_flat(&up, 1));
}

/* ---------- the computer: the remote's pages, pointer and scroll, the music app's media keys ---------- */
static void ui_host_on(void *a) { (void)a; phone_host(HOST_ON, 0); }
static void ui_host_off(void *a) { (void)a; phone_host(HOST_OFF, 0); }
static void ui_host_pair(void *a) { phone_host(HOST_PAIRING, *(uint32_t *)a); }


static void hosts_load(void)
{
    nvs_handle_t h;
    size_t n = sizeof hosts;
    if (nvs_open("keypet", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_blob(h, "hosts", hosts, &n) == ESP_OK) hosts_n = (int)(n / sizeof hosts[0]);
    n = sizeof phones;
    if (nvs_get_blob(h, "phones", phones, &n) == ESP_OK) phones_n = (int)(n / sizeof phones[0]);
    n = sizeof guest_addrs;
    if (nvs_get_blob(h, "apps", guest_addrs, &n) == ESP_OK) guests_n = (int)(n / sizeof guest_addrs[0]);
    nvs_close(h);
}

static void host_remember(uint16_t conn) { addr_add(conn, hosts, &hosts_n, "hosts"); }

/* The computer's pace. Lit: 15..20 ms between packets, a pointer that keeps up with the hand; with nothing to send
   Bib may skip 20 of them (latency), what he sends still goes at the next one. Below 13.75 ms (11) the S3's own radio
   refuses any request (HCI 0x12, measured with two links up), so the old 7.5 ms never reached the computer. Dark: 90..120 ms. The computer
   reconnects by itself and keeps the link all day: at 15 ms and no latency the chip never got a gap to light-sleep in. */
static bool dark_now;
static int host_dark = -1; /* the pace last asked for: 1 dark, 0 lit, -1 none yet */
/* for measuring (debug "hostpace <m>", answers "@Q <m>"): 0 never ask (the computer's own pace), 1 dark 90..120 ms with
   latency 4, 2 dark 90..120 ms without latency, 3 drop the computer's link while dark */
static int host_mode = 1;
static void host_pace(void)
{
    if (host_conn == BLE_HS_CONN_HANDLE_NONE || host_dark == dark_now || !host_mode) return;
    host_dark = dark_now;
    if (dark_now && host_mode == 3) {
        ESP_LOGI(TAG, "dark: the computer's link dropped");
        ble_gap_terminate(host_conn, BLE_ERR_REM_USER_CONN_TERM);
        return;
    }
    struct ble_gap_upd_params p = {.itvl_min = dark_now ? 72 : 12, .itvl_max = dark_now ? 96 : 16,
                                   .latency = dark_now ? (host_mode == 1 ? 4 : 0) : 20, .supervision_timeout = 600};
    int e = ble_gap_update_params(host_conn, &p);
    if (e) { /* asked again when the link's update in flight ends */
        host_dark = -1;
        ESP_LOGW(TAG, "the computer's %s pace refused (%d)", dark_now ? "dark" : "lit", e);
    }
}
int ble_try_pace(int conn, int min, int max, int latency, int timeout)
{
    struct ble_gap_upd_params p = {.itvl_min = min, .itvl_max = max, .latency = latency, .supervision_timeout = timeout};
    return ble_gap_update_params(conn, &p);
}
int ble_host_mode(int m)
{
    if (m >= 0 && m <= 3) host_mode = m, host_dark = -1, host_pace();
    return host_mode;
}

static void host_take(uint16_t conn)
{
    host_conn = conn;
    ESP_LOGI(TAG, "a computer connected: Bib is its remote");
    host_remember(conn); /* next time it is known at once, before it reads the report map */
    host_dark = -1, host_pace();
    ui(ui_host_on, NULL);
    advertise(); /* the debug page may still come */
}

static void host_report(uint16_t handle, const uint8_t *r, int n)
{
    ble_gatts_notify_custom(host_conn, handle, ble_hs_mbuf_from_flat(r, (uint16_t)n));
}

static void mouse(int buttons, int dx, int dy, int wheel)
{
    uint8_t r[4] = {(uint8_t)buttons, (uint8_t)(int8_t)dx, (uint8_t)(int8_t)dy, (uint8_t)(int8_t)wheel};
    host_report(mouse_handle, r, 4);
}

static void press_media(uint16_t usage) /* a media key, down and up */
{
    uint8_t r[2] = {usage & 255, usage >> 8};
    host_report(media_handle, r, 2);
    r[0] = r[1] = 0;
    host_report(media_handle, r, 2);
}

static int clamp127(int v) { return v > 127 ? 127 : v < -127 ? -127 : v; }

/* HOST_SCROLL > 0 is the page going down. A notch "up" (+1) does that under macOS's natural scrolling, its default;
   with natural scrolling off (and on Windows) make this -1. */
#define WHEEL_SIGN 1

static int held; /* the mouse buttons held for a drag */

static void host_cmd(int what, int dx, int dy) /* from the UI: the remote and the music apps */
{
    if (host_conn == BLE_HS_CONN_HANDLE_NONE || !mouse_handle) return;
    switch (what) {
    case HOST_CLICK: mouse(1, 0, 0, 0), mouse(0, 0, 0, 0); break;
    case HOST_RIGHT: mouse(2, 0, 0, 0), mouse(0, 0, 0, 0); break;
    case HOST_DOWN: held = 1, mouse(held, 0, 0, 0); break; /* a drag: every move below carries the button */
    case HOST_UP: held = 0, mouse(held, 0, 0, 0); break;
    case HOST_SCROLL:
        for (int w = dy * WHEEL_SIGN; w; w -= clamp127(w)) mouse(held, 0, 0, clamp127(w));
        break;
    case HOST_MOVE:
        while (dx || dy) { /* a report moves at most 127 px each way */
            int sx = clamp127(dx), sy = clamp127(dy);
            mouse(held, sx, sy, 0);
            dx -= sx, dy -= sy;
        }
        break;
    case HOST_PLAY_PAUSE: press_media(0xCD); break;
    case HOST_TRACK_NEXT: press_media(0xB5); break;
    case HOST_TRACK_PREV: press_media(0xB6); break;
    case HOST_VOL_UP: press_media(0xE9); break;
    case HOST_VOL_DOWN: press_media(0xEA); break;
    }
}

/* ---------- the debug link: docs/debug.html in Chrome (Web Bluetooth), the panel, the Android app ----------
   A second connection. Who is who: one that writes to the debug service within 4 s of connecting is the debug
   page; otherwise it is the phone (or the phone is already here, so it is the page). */
static volatile uint32_t app_rx; /* writes from the page or the app */
static uint16_t dbg_conn = BLE_HS_CONN_HANDLE_NONE, pending = BLE_HS_CONN_HANDLE_NONE;
static uint16_t pending2 = BLE_HS_CONN_HANDLE_NONE; /* came while the phone was here: the debug page or a computer */
static int64_t dbg_last; /* when the debug page last wrote (a page on the phone's own link pings while open) */
static struct ble_npl_callout claim;
static void advertise(void);

static void phone_take(uint16_t conn)
{
    ble_npl_callout_stop(&claim);
    pending = BLE_HS_CONN_HANDLE_NONE;
    if (b.connected && b.conn != conn) { /* the phone's place is taken: ask this one to encrypt, then it says who it is */
        pending2 = conn;
        ble_gap_security_initiate(conn);
        return;
    }
    b = (typeof(b)){.own_addr = b.own_addr, .conn = conn, .connected = true};
    q_n = 0, fetching = false;
    ESP_LOGI(TAG, "connected");
    ble_gattc_exchange_mtu(b.conn, NULL, NULL);
    ble_gap_security_initiate(b.conn); /* bonded: just encrypts; new: the pairing dialog on the phone */
    advertise();                       /* the debug page may still come */
}
static void claim_phone(struct ble_npl_event *ev) { (void)ev; if (pending != BLE_HS_CONN_HANDLE_NONE) phone_take(pending); }

/* Who is it: every Apple device states its kind in GAP's Appearance (category = value >> 6: 1 phone, 2 computer).
   Guessing from the order they connect in mixed them up when the iPhone and the Mac came back within a second, and
   a phone taken for a computer is never asked for its notifications. Without an answer: the phone's place if it is
   free (the services found then decide), a computer if not. */
static void decide(uint16_t c, int cat)
{
    bool slot = c == b.conn || !b.connected;
    if (cat > 1 || (cat != 1 && !slot)) { /* anything that is not a phone: a Mac calls itself a "media player" (0x0280) */
        if (c == b.conn) b = (typeof(b)){.own_addr = b.own_addr, .conn = BLE_HS_CONN_HANDLE_NONE}, ui(ui_link_off, NULL);
        host_take(c);
        return;
    }
    if (!slot) { ESP_LOGW(TAG, "a second phone: left alone"); return; }
    if (c != b.conn) {
        b = (typeof(b)){.own_addr = b.own_addr, .conn = c, .connected = true};
        q_n = 0, fetching = false;
        ble_gattc_exchange_mtu(c, NULL, NULL);
        advertise();
    }
    b.is_phone = cat == 1;
    b.step = 0, b.retries = 0;
    step();
}

static uint16_t who_done = BLE_HS_CONN_HANDLE_NONE;
static int on_who(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    if (!err->status && attr) {
        uint16_t v = 0;
        ble_hs_mbuf_to_flat(attr->om, &v, sizeof v, NULL);
        ESP_LOGI(TAG, "it says it is %s (appearance 0x%04x)", v >> 6 == 1 ? "a phone" : v >> 6 ? "not a phone: the computer" : "nothing", v);
        who_done = conn;
        decide(conn, v >> 6);
    } else if (who_done != conn) decide(conn, -1); /* no answer */
    if (err->status) who_done = BLE_HS_CONN_HANDLE_NONE;
    return 0;
}

static void who_is(uint16_t c)
{
    if (ble_gattc_read_by_uuid(c, 1, 0xFFFF, BLE_UUID16_DECLARE(0x2A01), on_who, NULL)) decide(c, -1);
}

/* The same question asked the moment it connects, before any pairing (Appearance needs no encryption): a new
   computer then pairs as a computer, instead of being shown the iPhone's pairing screen. */
static int8_t kind[8]; /* what each connection said it is: Appearance category, 0 not yet */
static int kind_of(uint16_t c) { return c < 8 ? kind[c] : 0; }

static void as_computer(uint16_t c) /* not the phone after all: out of the phone's place, then it pairs or encrypts */
{
    if (c != pending) return;
    ble_npl_callout_stop(&claim);
    pending = BLE_HS_CONN_HANDLE_NONE, pending2 = c;
    ble_gap_security_initiate(c);
}

static int on_who_early(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    if (err->status || !attr || conn >= 8) return 0;
    uint16_t v = 0;
    ble_hs_mbuf_to_flat(attr->om, &v, sizeof v, NULL);
    kind[conn] = (int8_t)(v >> 6 ? v >> 6 : -1);
    ESP_LOGI(TAG, "connecting: %s (appearance 0x%04x)", v >> 6 == 1 ? "a phone" : v >> 6 ? "not a phone: the computer" : "it does not say", v);
    if (v >> 6 > 1) as_computer(conn);
    return 0;
}

static void welcome(uint16_t c) /* a guest: not the phone, not the computer; no claim, no discovery */
{
    if (c == pending) ble_npl_callout_stop(&claim), pending = BLE_HS_CONN_HANDLE_NONE;
    if (c == pending2) pending2 = BLE_HS_CONN_HANDLE_NONE;
}

static int knock_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR || conn >= 8) return 0;
    char who[8] = "";
    uint16_t n = 0;
    ble_hs_mbuf_to_flat(ctxt->om, who, sizeof who - 1, &n);
    bool app = !strncmp(who, "app", 3);
    /* a web page on a link that already has its owner changes nothing: Bluefy on the iPhone shares the phone's own link
       (iOS keeps one per device), Chrome on Android the app's */
    if (!app && ((b.connected && conn == b.conn) || guest[conn] == 2 || phone_known(conn))) {
        ESP_LOGI(TAG, "a knock: a web page on the %s's link", guest[conn] == 2 ? "app" : "phone");
        return 0;
    }
    guest[conn] = app ? 2 : 1;
    welcome(conn);
    ESP_LOGI(TAG, "a knock: the %s", guest[conn] == 2 ? "app" : "web page");
    return 0;
}

static void ui_guest_done(void) /* the pairing screen away; the phone's state as it really is */
{
    ui(b.connected ? ui_link_on : ui_link_off, NULL);
}

static int ota_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR || conn != dbg_conn) return 0; /* the app that asked for the update */
    static uint8_t d[512];
    uint16_t n = 0;
    ble_hs_mbuf_to_flat(ctxt->om, d, sizeof d, &n);
    dbg_last = esp_timer_get_time();
    if (ota_active()) {
        ota_data(d, n);
        return 0;
    }
    if (photos_active()) { /* a photo for the gallery comes the same way */
        photos_data(d, n);
        return 0;
    }
    int again = ask_say_data(d, n); /* no update running: the sound of an answer (ask.h) */
    if (again >= 0) {
        char t[32];
        snprintf(t, sizeof t, "@A say resend %d\n", again);
        debug_put(t);
    }
    return 0;
}

static int dbg_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return 0;
    app_rx++;
    if (conn < 8 && guest[conn] == 2) addr_add(conn, guest_addrs, &guests_n, "apps"); /* paired by now: its address is known */
    if (conn == pending) ble_npl_callout_stop(&claim), pending = BLE_HS_CONN_HANDLE_NONE;
    if (conn == pending2) pending2 = BLE_HS_CONN_HANDLE_NONE;
    dbg_last = esp_timer_get_time();
    if (dbg_conn != conn) {
        dbg_conn = conn;
        ESP_LOGI(TAG, "debug page connected");
        advertise();
    }
    static char line[400]; /* a notification from the app is the longest */
    static int len;
    uint8_t d[256];
    uint16_t n = 0;
    ble_hs_mbuf_to_flat(ctxt->om, d, sizeof d, &n);
    for (int i = 0; i < n; i++) {
        if (d[i] == '\n') line[len] = 0, debug_line(line), len = 0;
        else if (len < (int)sizeof line - 1) line[len++] = (char)d[i];
    }
    return 0;
}

/* Android keeps a link at 30..50 ms between wakeups. Ours may wait: 90..120 ms, and with nothing to say Bib skips up
   to 3 of them. What the phone sends then arrives within half a second; Bib's own lines at the next one. An update
   asks the phone for speed itself, and gets this back by the "app" line of the next connection. */
static bool app_fast;            /* an update or a photo is coming: the pace is theirs */
static void app_pace(int latency)
{
    uint16_t c = dbg_conn;
    if (c == BLE_HS_CONN_HANDLE_NONE || (b.connected && c == b.conn) || c == host_conn) return;
    struct ble_gap_upd_params p = {.itvl_min = 72, .itvl_max = 96, .latency = (uint16_t)latency, .supervision_timeout = 600};
    int e = ble_gap_update_params(c, &p);
    if (e) ESP_LOGW(TAG, "the app's slow pace refused (%d)", e);
}
void ble_relaxed(void) { app_fast = false, app_pace(3); }

/* The screen off and the phone quiet: Bib skips up to 9 packets, so he wakes for the radio about once a second and what
   the phone sends arrives within 1.2 s. Lit, or with a run of lines coming (a calendar, notes: one a packet), 3 again.
   An update the phone did not take is asked for again after half a minute. */
#define APP_LAT_DARK 9
void ble_app_tick(void)
{
    static uint32_t seen;
    static int64_t busy_till, asked_at;
    static int asked = -1, lines;
    int64_t now = esp_timer_get_time();
    uint32_t rx = app_rx;
    lines = lines * 3 / 4 + (int)(rx - seen) * 4, seen = rx; /* 4 a line, fading in some seconds */
    if (lines >= 8) busy_till = now + 8000000;
    if (!ble_app_here() || app_fast) { asked = -1; return; }
    int want = !bib_display_on() && now > busy_till && (power_bits() & PWR_RADIO) ? APP_LAT_DARK : 3;
    struct ble_gap_conn_desc d;
    if (ble_gap_conn_find(dbg_conn, &d) || d.conn_latency == want) return;
    if (want == asked && now - asked_at < 30000000) return;
    asked = want, asked_at = now;
    app_pace(want);
}

/* An update: the link that sends it as fast as Bib can take it (15..20 ms, no skipped wakeups: Android then picks 15,
   and less the radio refuses, see host_pace; 15..30 ms on the iPhone's own link, Apple's rule), the 2M radio and the longest packets the air allows. A failed update gives the
   app's link its slow pace back (ble_relaxed); a finished one restarts Bib anyway. */
void ble_update_pace(bool fast)
{
    uint16_t c = dbg_conn;
    if (c == BLE_HS_CONN_HANDLE_NONE) return;
    if (!fast) { ble_relaxed(); return; }
    app_fast = true;
    bool iphone = b.connected && c == b.conn;
    struct ble_gap_upd_params p = {.itvl_min = 12, .itvl_max = iphone ? 24 : 16, .latency = 0,
                                   .supervision_timeout = 400};
    int e1 = ble_gap_update_params(c, &p);
    int e2 = ble_gap_set_prefered_le_phy(c, BLE_GAP_LE_PHY_2M_MASK, BLE_GAP_LE_PHY_2M_MASK, BLE_GAP_LE_PHY_CODED_ANY);
    int e3 = ble_gap_set_data_len(c, 251, 2120);
    ESP_LOGI(TAG, "update: link %u asked for speed (%d %d %d)", c, e1, e2, e3);
}

/* Whose camera the shutter's key goes to: the Android app's link while the app stands in for the phone (Android reads
   our HID service over that same link), else the iPhone's. */
static uint16_t keys_to(void) { return ble_app_here() ? dbg_conn : b.connected ? b.conn : BLE_HS_CONN_HANDLE_NONE; }

/* Does the phone listen to our keys? Android does only once "Input device" is switched on for Bib in its Bluetooth
   settings; it then subscribes to the HID report. -1: not asked (an iPhone does it by itself), 0 no, 1 yes. */
static bool keys_on[8]; /* per connection: subscribed to the HID report */
int ble_input_ready(void)
{
    uint16_t c = dbg_conn;
    if (!ble_app_here() || c >= 8) return -1;
    return keys_on[c];
}

void ble_input_report(void) /* tell the app how it stands (it shows what to switch on) */
{
    if (!ble_app_here()) return;
    char t[24];
    snprintf(t, sizeof t, "@A input %d\n", ble_input_ready());
    debug_put(t);
}

bool ble_debug_on(void)
{
    uint16_t c = dbg_conn;
    if (c != BLE_HS_CONN_HANDLE_NONE && b.connected && c == b.conn && !ota_active() && esp_timer_get_time() - dbg_last > 90000000LL) {
        dbg_conn = BLE_HS_CONN_HANDLE_NONE; /* a page on the phone's link that stopped pinging: closed, or in the background */
        ESP_LOGI(TAG, "debug page left (quiet)");
    }
    return dbg_conn != BLE_HS_CONN_HANDLE_NONE;
}

int ble_debug_mtu(void) { uint16_t c = dbg_conn; return c == BLE_HS_CONN_HANDLE_NONE ? 23 : ble_att_mtu(c); }

void ble_debug_send(const char *s, int n) /* notifications as big as the link allows; waits when the buffers are full */
{
    uint16_t c = dbg_conn;
    if (c == BLE_HS_CONN_HANDLE_NONE) return;
    int mtu = ble_att_mtu(c) - 3;
    if (mtu < 20) mtu = 20;
    for (int at = 0; at < n;) {
        int k = n - at < mtu ? n - at : mtu;
        struct os_mbuf *om = ble_hs_mbuf_from_flat(s + at, (uint16_t)k);
        int rc = om ? ble_gatts_notify_custom(c, dbg_tx, om) : BLE_HS_ENOMEM;
        if (rc == BLE_HS_ENOMEM || rc == BLE_HS_EBUSY) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
        if (rc) return; /* gone */
        at += k;
    }
}

/* ---------- GAP ---------- */
static int gap_event(struct ble_gap_event *e, void *arg)
{
    switch (e->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (e->connect.status) { advertise(); break; }
        if (e->connect.conn_handle < 8) kind[e->connect.conn_handle] = 0, guest[e->connect.conn_handle] = 0, keys_on[e->connect.conn_handle] = false;
        if (is_guest(e->connect.conn_handle)) { advertise(); break; } /* the app we know: it encrypts by itself */
        ble_gattc_read_by_uuid(e->connect.conn_handle, 1, 0xFFFF, BLE_UUID16_DECLARE(0x2A01), on_who_early, NULL);
        if (b.connected || pending != BLE_HS_CONN_HANDLE_NONE) { /* the debug page (it writes to us) or a computer */
            pending2 = e->connect.conn_handle;
            ble_gap_security_initiate(pending2); /* bonded: it just encrypts, then says who it is */
            advertise();
            break;
        }
        pending = e->connect.conn_handle; /* the phone, unless it turns out to be the debug page */
        ble_npl_callout_reset(&claim, ble_npl_time_ms_to_ticks32(4000));
        advertise();
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        if (e->disconnect.conn.conn_handle == dbg_conn) {
            dbg_conn = BLE_HS_CONN_HANDLE_NONE;
            ESP_LOGI(TAG, "debug page left");
            ota_disconnected();
            photos_disconnected();
            if (app_phone && !b.connected) app_phone = false, ui(ui_link_off, NULL); /* the app was the phone */
            if (!b.connected || e->disconnect.conn.conn_handle != b.conn) { advertise(); break; }
            /* the phone's own link (a page in Bluefy was on it): the phone is gone as well, below */
        }
        if (e->disconnect.conn.conn_handle < 8 && guest[e->disconnect.conn.conn_handle] && e->disconnect.conn.conn_handle != b.conn &&
            e->disconnect.conn.conn_handle != host_conn) { /* a guest that left before saying anything */
            guest[e->disconnect.conn.conn_handle] = 0;
            ui_guest_done();
            advertise();
            break;
        }
        if (e->disconnect.conn.conn_handle == pending) { ble_npl_callout_stop(&claim), pending = BLE_HS_CONN_HANDLE_NONE; advertise(); break; }
        if (e->disconnect.conn.conn_handle == pending2) { pending2 = BLE_HS_CONN_HANDLE_NONE; advertise(); break; }
        if (e->disconnect.conn.conn_handle == host_conn) {
            host_conn = BLE_HS_CONN_HANDLE_NONE;
            ESP_LOGI(TAG, "the computer left");
            ui(ui_host_off, NULL);
            advertise();
            break;
        }
        ESP_LOGI(TAG, "disconnected (%d)", e->disconnect.reason);
        b.connected = false, b.conn = BLE_HS_CONN_HANDLE_NONE;
        ui(ui_link_off, NULL);
        advertise();
        break;
    case BLE_GAP_EVENT_DISC: friend_seen(&e->disc); break; /* a short listen for the other Bib (friend.h) */
    case BLE_GAP_EVENT_CONN_UPDATE: { /* what the other side made of a request for new connection parameters */
        struct ble_gap_conn_desc d;
        if (!ble_gap_conn_find(e->conn_update.conn_handle, &d))
            ESP_LOGI(TAG, "link %u: %s, itvl %u lat %u", e->conn_update.conn_handle,
                     e->conn_update.status ? "update refused" : "updated", d.conn_itvl, d.conn_latency);
        if (e->conn_update.conn_handle == host_conn && host_dark < 0) host_pace(); /* ours came while this one was going */
        break;
    }
    case BLE_GAP_EVENT_PHY_UPDATE_COMPLETE:
        ESP_LOGI(TAG, "link %u: radio %s", e->phy_updated.conn_handle, e->phy_updated.tx_phy == BLE_GAP_LE_PHY_2M ? "2M" : "1M");
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (e->subscribe.attr_handle == report_handle && e->subscribe.conn_handle < 8) {
            keys_on[e->subscribe.conn_handle] = e->subscribe.cur_notify;
            ESP_LOGI(TAG, "the phone %s our keys", e->subscribe.cur_notify ? "listens to" : "stopped listening to");
            if (e->subscribe.conn_handle == dbg_conn) ble_input_report();
        }
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION: {
        bool computer = false;
        if (is_guest(e->passkey.conn_handle)) welcome(e->passkey.conn_handle);
        else {
            computer = e->passkey.conn_handle == pending2 || kind_of(e->passkey.conn_handle) > 1;
            if (computer) as_computer(e->passkey.conn_handle);
            else if (e->passkey.conn_handle == pending) phone_take(pending);
        }
        pair_conn = e->passkey.conn_handle;
        if (e->passkey.params.action == BLE_SM_IOACT_NUMCMP) { /* both screens show it; the top button confirms */
            b.numcmp = true;
            uint32_t code = e->passkey.params.numcmp;
            ui(computer ? ui_host_pair : ui_link_pair, &code);
        } else if (e->passkey.params.action == BLE_SM_IOACT_DISP) { /* the other side asks to type ours */
            struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = esp_random() % 1000000};
            ble_sm_inject_io(e->passkey.conn_handle, &io);
            uint32_t code = io.passkey;
            ui(computer ? ui_host_pair : ui_link_pair, &code);
        }
        break;
    }
    case BLE_GAP_EVENT_ENC_CHANGE: {
        uint16_t c = e->enc_change.conn_handle;
        if (c == host_conn) { if (is_guest(c)) ui_guest_done(); break; } /* the computer again */
        if (is_guest(c) && guest[c] == 1 && !e->enc_change.status && !b.connected && phone_known(c)) {
            guest[c] = 0; /* Bluefy on our iPhone opened the link: the phone's way below (notifications, music) */
            pending = c;
            ESP_LOGI(TAG, "the web page came on the phone's link");
        } else if (is_guest(c)) {
            welcome(c);
            ui_guest_done();
            ESP_LOGI(TAG, "guest: %s", e->enc_change.status ? "pairing failed" : "paired and encrypted");
            break;
        }
        if (e->enc_change.status) {
            ESP_LOGI(TAG, "encryption failed");
            if (c == b.conn) ui(ui_link_off, NULL);
            if (c == pending2) pending2 = BLE_HS_CONN_HANDLE_NONE, ui(ui_host_off, NULL);
            break;
        }
        if (c == pending) phone_take(pending); /* the debug page never asks for encryption */
        if (c == pending2) pending2 = BLE_HS_CONN_HANDLE_NONE;
        ESP_LOGI(TAG, "encryption on");
        if (kind_of(c) > 0) decide(c, kind_of(c)); /* it said so when it connected */
        else who_is(c);                         /* a phone or a computer: it says so itself */
        break;
    }
    case BLE_GAP_EVENT_REPEAT_PAIRING: { /* the phone forgot us: forget it too and pair again */
        struct ble_gap_conn_desc d;
        if (!ble_gap_conn_find(e->repeat_pairing.conn_handle, &d)) ble_store_util_delete_peer(&d.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_NOTIFY_RX: {
        uint8_t d[256];
        uint16_t n = 0;
        ble_hs_mbuf_to_flat(e->notify_rx.om, d, sizeof d, &n);
        uint16_t h = e->notify_rx.attr_handle;
        if (h == b.ns) ancs_source(d, n);
        else if (h == b.ds) ancs_data(d, n);
        else if (h == b.eu) ams_update(d, n);
        break;
    }
    }
    return 0;
}

/* As a keyboard (the HID service and the keyboard appearance) named Bib, which iOS lists in Settings -> Bluetooth;
   the scan response asks for ANCS. */
/* ---------- the Bluetooth switch and its page (phone.c phone_bt_*): who is on which link, forgetting everyone ---------- */
static bool up, quiet, off; /* the host started; off the air: asleep in energy saving, or switched off in the settings */
static void air(void);

static void bt_peer(phone_bt_t *s, uint16_t c, int role)
{
    struct ble_gap_conn_desc d;
    if (c == BLE_HS_CONN_HANDLE_NONE || s->n >= 5 || ble_gap_conn_find(c, &d)) return;
    phone_peer_t *p = &s->peer[s->n++];
    *p = (phone_peer_t){.role = role, .encrypted = d.sec_state.encrypted};
    if (role == PEER_PHONE) p->ready = b.ready, p->ancs = b.ns && b.ds && b.cp;
}

static void bt_query(phone_bt_t *s)
{
    memset(s, 0, sizeof *s);
    bt_peer(s, b.conn, PEER_PHONE);
    bt_peer(s, host_conn, PEER_COMPUTER);
    if (ble_app_here()) bt_peer(s, dbg_conn, PEER_APP);
    bt_peer(s, pending, PEER_UNKNOWN);
    bt_peer(s, pending2, PEER_UNKNOWN);
    snprintf(s->name, sizeof s->name, "%s", ble_name());
}

static void bt_act(int what)
{
    if (what == BT_ON || what == BT_OFF) { off = what == BT_OFF, air(); return; }
    /* forget everyone: every link down, every bond, and who was a phone or a computer */
    const uint16_t cs[] = {b.conn, host_conn, dbg_conn, pending, pending2};
    for (unsigned i = 0; i < sizeof cs / sizeof cs[0]; i++)
        if (cs[i] != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(cs[i], BLE_ERR_REM_USER_CONN_TERM);
    ble_store_clear();
    hosts_n = phones_n = guests_n = 0;
    nvs_handle_t h;
    if (nvs_open("keypet", NVS_READWRITE, &h) == ESP_OK) nvs_erase_key(h, "hosts"), nvs_erase_key(h, "phones"), nvs_erase_key(h, "apps"), nvs_commit(h), nvs_close(h);
    ESP_LOGI(TAG, "forgot every bonded device");
}

/* The name phones and computers list. At most 18 bytes (18 Latin letters, 9 Cyrillic): the advertising packet holds it
   beside the flags, HID and the appearance, 31 bytes in all. */
#define BT_NAME_MAX 18
static char bt_name[BT_NAME_MAX + 1] = "Bib";
const char *ble_name(void) { return bt_name; }

static void name_clean(char *out, const char *in) /* printable, no quotes (it goes into JSON), trimmed, cut whole letters */
{
    char t[64];
    int n = 0;
    for (; *in && n < (int)sizeof t - 1; in++)
        if ((unsigned char)*in >= 0x20 && *in != '"' && *in != '\\' && *in != 0x7F) t[n++] = *in;
    t[n] = 0;
    char *s = t;
    while (*s == ' ') s++;
    n = (int)strlen(s);
    if (n > BT_NAME_MAX) {
        n = BT_NAME_MAX;
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--; /* not in the middle of a letter */
    }
    while (n > 0 && s[n - 1] == ' ') n--;
    s[n] = 0;
    strcpy(out, *s ? s : "Bib");
}

static void advertise(void);

void ble_set_name(const char *name)
{
    name_clean(bt_name, name);
    ble_svc_gap_device_name_set(bt_name); /* what a connected phone reads */
    nvs_handle_t h;
    if (nvs_open("keypet", NVS_READWRITE, &h) == ESP_OK) nvs_set_str(h, "btname", bt_name), nvs_commit(h), nvs_close(h);
    if (up) advertise(); /* the new name on the air */
    ESP_LOGI(TAG, "Bluetooth name: %s", bt_name);
}

/* ---------- Boba and Biba (friend.h): our marker in the scan response, the other Bib's heard in short listens ----------
   No link between them: each answers scan requests with its marker, and listens (actively, so it gets the other's scan
   response) for a moment every few seconds, as friend_listen says; nothing at all unless they were introduced, the app
   is looking, and the feature is on. While every connection is taken we advertise without accepting one, so the other
   Bib still sees us. */
static uint8_t fmark[FRIEND_AIR]; /* the marker on the air (copied in the LVGL task, read when advertising) */
static int fmark_n;
static bool adv_nonconn;
static struct ble_npl_callout listen_co;
static int64_t listened_at;
static int listen_burst; /* ms: one longer listen asked for (back on the air after saving energy) */
static struct { ble_addr_t a; char name[BT_NAME_MAX + 1]; } seen[4]; /* the name is in the advert, the marker in its reply */
static int seen_n;

static int rsp_build(uint8_t *rsp) /* asking for ANCS (iOS shows the pairing for it), then the marker: 30 of 31 bytes */
{
    int n = 0;
    if (fmark_n <= FRIEND_MARKER) { /* half a key (being introduced, a moment at a time) needs the room */
        rsp[n++] = 17, rsp[n++] = 0x15;
        memcpy(rsp + n, ANCS.value, 16), n += 16;
    }
    if (fmark_n) {
        rsp[n++] = (uint8_t)(3 + fmark_n), rsp[n++] = 0xFF, rsp[n++] = 0xFF, rsp[n++] = 0xFF; /* the test company id */
        memcpy(rsp + n, fmark, (size_t)fmark_n), n += fmark_n;
    }
    return n;
}

static void friend_aired(void) /* the LVGL task, from friend.c: the marker changed */
{
    fmark_n = friend_air(fmark);
    if (!up || quiet || off) return;
    uint8_t rsp[31];
    ble_gap_adv_rsp_set_data(rsp, rsp_build(rsp));
}

static void friend_seen(const struct ble_gap_disc_desc *d)
{
    struct ble_hs_adv_fields f;
    if (ble_hs_adv_parse_fields(&f, d->data, d->length_data)) return;
    int slot = -1;
    for (int i = 0; i < 4; i++)
        if (!ble_addr_cmp(&seen[i].a, &d->addr)) slot = i;
    if (f.name && f.name_len) {
        if (slot < 0) slot = seen_n++ % 4, seen[slot].a = d->addr;
        int k = f.name_len < BT_NAME_MAX ? f.name_len : BT_NAME_MAX;
        memcpy(seen[slot].name, f.name, (size_t)k), seen[slot].name[k] = 0;
    }
    if (f.mfg_data_len < 2 + FRIEND_MARKER || f.mfg_data[0] != 0xFF || f.mfg_data[1] != 0xFF) return;
    ui_lock();
    friend_heard(f.mfg_data + 2, f.mfg_data_len - 2, d->rssi, slot >= 0 ? seen[slot].name : NULL);
    ui_unlock();
}

static void listen_tick(struct ble_npl_event *ev) /* each second: is a listen due? */
{
    (void)ev;
    int every, window;
    ui_lock();
    friend_listen(&every, &window);
    ui_unlock();
    int64_t now = esp_timer_get_time() / 1000;
    if (every && listen_burst > window) window = listen_burst;
    if (every && up && !quiet && !off && !ota_active() && (now - listened_at >= every || listen_burst) && !ble_gap_disc_active()) {
        struct ble_gap_disc_params p = {.itvl = 96, .window = 96}; /* 60 ms of 60 ms: all ears for the whole listen; active */
        int rc = ble_gap_disc(b.own_addr, window, &p, gap_event, NULL);
        if (rc) ESP_LOGW(TAG, "listening failed: %d", rc);
        listened_at = now, listen_burst = 0;
    }
    ble_npl_callout_reset(&listen_co, ble_npl_time_ms_to_ticks32(every && every < 1000 ? (uint32_t)every : 1000));
}

static void air(void) /* back on the air, or off it with every link down, as quiet and off say */
{
    if (!up) return;
    if (!quiet && !off) {
        advertise();
        listen_burst = 1000; /* a longer listen at once: is the friend here? */
        ble_npl_callout_reset(&listen_co, 1);
        ESP_LOGI(TAG, "advertising again");
        return;
    }
    ble_gap_disc_cancel();
    ble_gap_adv_stop();
    const uint16_t cs[] = {b.conn, host_conn, dbg_conn, pending, pending2}; /* the iPhone reconnects by itself when we are back */
    for (unsigned i = 0; i < sizeof cs / sizeof cs[0]; i++)
        if (cs[i] != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(cs[i], BLE_ERR_REM_USER_CONN_TERM);
    ESP_LOGI(TAG, "off the air: %s", off ? "switched off" : "asleep");
}

static bool adv_slow; /* dark with PWR_RADIO: every 250..300 ms instead of the stack's 30..60 ms (the friend still hears us) */
void ble_dark(bool dark)
{
    bool slow = dark && (power_bits() & PWR_RADIO);
    dark_now = dark, host_pace();
    if (slow == adv_slow) return;
    adv_slow = slow;
    if (ble_gap_adv_active()) ble_gap_adv_stop(), advertise(); /* again, at the new pace */
}

/* debug "links": every connection with its interval (1.25 ms units), latency and who it is, and the advertising pace */
void ble_links(char *out, int size)
{
    int n = snprintf(out, size, "@L adv=%d slow=%d", ble_gap_adv_active(), adv_slow);
    for (uint16_t h = 0; h < 16 && n < size; h++) {
        struct ble_gap_conn_desc d;
        if (ble_gap_conn_find(h, &d)) continue;
        const char *who = h == host_conn ? "computer" : h == dbg_conn ? "debug" : b.connected && h == b.conn ? "phone" : "other";
        n += snprintf(out + n, size - n, " [%u %s itvl=%u lat=%u]", h, who, d.conn_itvl, d.conn_latency);
    }
    if (n < size) snprintf(out + n, size - n, "\n");
}

void ble_quiet(bool q)
{
    quiet = q;
    air();
}

static void advertise(void)
{
    if (quiet || off) return; /* a link that just went down would call us back on air */
    uint8_t adv[31] = {2, 0x01, 0x06,       /* flags: general discoverable, LE only */
                       3, 0x03, 0x12, 0x18, /* services: HID */
                       3, 0x19, 0xC1, 0x03}; /* appearance: keyboard */
    size_t n = 11, len = strlen(bt_name);     /* then the name, complete: BT_NAME_MAX keeps it inside the 31 bytes */
    adv[n++] = (uint8_t)(len + 1), adv[n++] = 0x09;
    memcpy(adv + n, bt_name, len), n += len;
    uint8_t rsp[31];
    ble_gap_adv_set_data(adv, (int)n);
    ble_gap_adv_rsp_set_data(rsp, rsp_build(rsp));
    if (ble_gap_adv_active()) {
        if (!adv_nonconn) return;
        ble_gap_adv_stop(); /* a connection may be free again: try to accept one */
    }
    struct ble_gap_adv_params p = {.conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN,
                                   .itvl_min = adv_slow ? 400 : 0, .itvl_max = adv_slow ? 480 : 0}; /* 0.625 ms units; 0: the stack's */
    int rc = ble_gap_adv_start(b.own_addr, NULL, BLE_HS_FOREVER, &p, gap_event, NULL);
    adv_nonconn = false;
    if (rc == BLE_HS_ENOMEM) { /* every connection taken: scannable only, the friend still hears us */
        p.conn_mode = BLE_GAP_CONN_MODE_NON;
        rc = ble_gap_adv_start(b.own_addr, NULL, BLE_HS_FOREVER, &p, gap_event, NULL);
        adv_nonconn = rc == 0;
    }
    if (rc) ESP_LOGW(TAG, "advertising failed: %d", rc);
}

/* Bump when the services table changes: phones and computers bonded to the old one are told once (Service Changed, on
   their next connection) to look at our services again instead of trusting the handles they cached. */
#define GATT_LAYOUT 4 /* 2: the computer's keyboard and media reports; 3: the knock service; 4: updates */

static void gatt_layout_check(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open("keypet", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_get_u8(h, "gatt", &v);
    if (v != GATT_LAYOUT) {
        ble_svc_gatt_changed(0x0001, 0xFFFF);
        if (nvs_set_u8(h, "gatt", GATT_LAYOUT) == ESP_OK) nvs_commit(h);
        ESP_LOGI(TAG, "services changed (%d -> %d): bonded peers will look again", v, GATT_LAYOUT);
    }
    nvs_close(h);
}

static void on_sync(void)
{
    ble_hs_id_infer_auto(0, &b.own_addr);
    uint8_t addr[6];
    if (ble_hs_id_copy_addr(BLE_ADDR_PUBLIC, addr, NULL) == 0) friend_self(addr); /* the low 3 bytes: who this Bib is */
    ble_npl_callout_reset(&listen_co, ble_npl_time_ms_to_ticks32(2000));
    gatt_layout_check();
    advertise();
    ESP_LOGI(TAG, "advertising as %s", bt_name);
}

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void ble_start(void)
{
    uuid(&ANCS, "7905F431-B5CE-4E99-A40F-4B1E122D00D0");
    uuid(&ANCS_NS, "9FBF120D-6301-42D9-8C58-25E699A21DBD");
    uuid(&ANCS_CP, "69D1D8F3-45E1-49A8-9821-9BBDFDAAD9D9");
    uuid(&ANCS_DS, "22EAC6E9-24D6-4BB5-BE44-B36ACE7C7BFB");
    uuid(&AMS, "89D3502B-0F36-433A-8EF4-C502AD55F8DC");
    uuid(&AMS_RC, "9B3C81D8-57B1-4A8A-B8DF-0E56F7CA51C2");
    uuid(&AMS_EU, "2F7CABCE-808D-411F-9A0C-BB92BA96C102");
    uuid(&DBG, "50495044-4247-4B45-5950-455400000001");
    uuid(&DBG_RX, "50495044-4247-4B45-5950-455400000002");
    uuid(&DBG_TX, "50495044-4247-4B45-5950-455400000003");
    uuid(&KNOCK, "50495044-4247-4B45-5950-455400000010");
    uuid(&KNOCK_RX, "50495044-4247-4B45-5950-455400000011");
    uuid(&OTA, "50495044-4247-4B45-5950-455400000020");
    uuid(&OTA_RX, "50495044-4247-4B45-5950-455400000021");
    if (nimble_port_init() != ESP_OK) { ESP_LOGE(TAG, "NimBLE did not start"); return; }
    ble_npl_callout_init(&again, nimble_port_get_dflt_eventq(), look_again, NULL);
    ble_npl_callout_init(&claim, nimble_port_get_dflt_eventq(), claim_phone, NULL);
    ble_npl_callout_init(&listen_co, nimble_port_get_dflt_eventq(), listen_tick, NULL);
    ui_lock();
    friend_on_marker(friend_aired);
    ui_unlock();
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_YESNO; /* numeric comparison: secure, and one button press */
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    nvs_handle_t h;
    size_t n = sizeof bt_name;
    if (nvs_open("keypet", NVS_READONLY, &h) == ESP_OK) { /* renamed before: the name it was given */
        char saved[BT_NAME_MAX + 1];
        if (nvs_get_str(h, "btname", saved, &n) == ESP_OK) name_clean(bt_name, saved);
        nvs_close(h);
    }
    ble_svc_gap_device_name_set(bt_name);
    ble_svc_gap_device_appearance_set(0x03C1); /* keyboard */
    if (ble_gatts_count_cfg(services) || ble_gatts_add_svcs(services)) ESP_LOGE(TAG, "HID services did not register");
    ble_store_config_init(); /* bonds in NVS: pair once */
    phone_on_command(command);
    phone_on_bt(bt_query, bt_act);
    phone_on_host(host_cmd);
    hosts_load(); /* the computers we know */
    off = !phone_bt_on(); /* left switched off last time */
    nimble_port_freertos_init(host_task);
    up = true;
}
