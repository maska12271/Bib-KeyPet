/* «Gallery» on the board (ui/gallery.h): the photos are kept in the "storage" partition from 2 MB, one in each of 32 slots
   of 640 KB. A slot starts with its record (a 4 KB sector, written last, so a photo cut short is never one) and holds the
   photo's blob after it. The Bib app sends a photo the way an update is sent (ota.c): a ring in PSRAM, the update
   characteristic's [offset][bytes] packets, acks, and a writer that erases and writes a sector at a time.
     "gal list"                    -> "@G item <id> <bytes>" for each photo, the newest first, then "@G end <n> <max>"
     "gal put <id> <bytes> <crc>"  -> "@G ready <ATT MTU>" or "@G error <why>"; then the packets, "@G ack <bytes in>",
                                      "@G resend <offset>", and at the end (the CRC-32 of the blob checked) "@G done <id>"
     "gal del <id>"                -> "@G gone <id>"        "gal abort" stops one coming */
#include "board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gallery.h"
#include "shell.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "photos";
#define AT (2u * 1024 * 1024)
#define SECTOR 4096u
#define RECORD_MAGIC 0x4C414742u /* "BGAL" */
#define PIECE 65536u
#define PIECES 2u
#define RING (PIECE * PIECES)
#define SLACK (48u * 1024) /* acks stop this far short of a full ring: more than the app keeps in flight (24 KB) */
#define ACK_EVERY 8192
#define IDLE_MS 20000
#define SECTORS_A_TURN 16

typedef struct { uint32_t magic, id, seq, size, crc, check; } rec_t;
static uint32_t check_of(const rec_t *r) { return r->magic ^ r->id ^ (r->seq * 3) ^ (r->size * 5) ^ (r->crc * 7) ^ 0xB1BB1Bu; }

static struct { bool used; uint32_t id, seq, size; } slot[GAL_MAX];
static int order[GAL_MAX], count; /* slots, the newest first */

static struct {
    uint8_t *piece[PIECES];
    uint32_t id, size, crc, seq;
    int slot;
    volatile uint32_t got, written; /* bytes in (the Bluetooth task), bytes written to flash (the photo task) */
    uint32_t sum;
    volatile bool receiving, gap, abort, busy;
    int64_t last;
    TaskHandle_t task;
} rx;

static const esp_partition_t *part(void)
{
    static const esp_partition_t *p;
    if (!p) p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    return p;
}

static size_t at_of(int s) { return AT + (size_t)s * GAL_SLOT; }

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
    char t[96];
    va_list a;
    va_start(a, fmt);
    vsnprintf(t, sizeof t - 1, fmt, a);
    va_end(a);
    strcat(t, "\n");
    debug_put(t);
}

static void reorder(void)
{
    count = 0;
    for (int s = 0; s < GAL_MAX; s++) {
        if (!slot[s].used) continue;
        int k = count++;
        while (k > 0 && slot[order[k - 1]].seq < slot[s].seq) order[k] = order[k - 1], k--;
        order[k] = s;
    }
}

static int h_count(void) { return count; }
static uint32_t h_size(int i) { return i >= 0 && i < count ? slot[order[i]].size : 0; }
static bool h_read(int i, uint32_t off, void *buf, uint32_t n)
{
    if (i < 0 || i >= count || off > slot[order[i]].size || n > slot[order[i]].size - off || !part()) return false;
    return esp_partition_read(part(), at_of(order[i]) + SECTOR + off, buf, n) == ESP_OK;
}
static const gal_host_t host = {h_count, h_size, h_read};

void photos_load(void) /* at the start: which slots hold a photo, and the gallery is told where they are */
{
    gal_host(&host);
    const esp_partition_t *p = part();
    if (!p || p->size < AT + (size_t)GAL_MAX * GAL_SLOT) return;
    for (int s = 0; s < GAL_MAX; s++) {
        rec_t r;
        slot[s].used = esp_partition_read(p, at_of(s), &r, sizeof r) == ESP_OK && r.magic == RECORD_MAGIC && r.check == check_of(&r) &&
                       r.size >= 64 && r.size <= GAL_BLOB;
        if (slot[s].used) slot[s].id = r.id, slot[s].seq = r.seq, slot[s].size = r.size;
    }
    reorder();
    ESP_LOGI(TAG, "%d photos", count);
}

bool photos_active(void) { return rx.busy; }

/* ---------- coming in ---------- */

static void drop(void)
{
    for (unsigned i = 0; i < PIECES; i++) free(rx.piece[i]), rx.piece[i] = NULL;
}

static void failed(const char *why)
{
    ESP_LOGW(TAG, "photo failed: %s", why);
    say("@G error %s", why);
    rx.receiving = false;
    drop();
    ble_update_pace(false);
    rx.busy = false;
}

static uint8_t *in_ring(uint32_t at) { at %= RING; return rx.piece[at / PIECE] + at % PIECE; }

static bool pending(void)
{
    uint32_t k = rx.got - rx.written;
    return k >= SECTOR || (k && rx.got == rx.size);
}

static const char *write_some(void)
{
    for (uint32_t from = rx.written; rx.written - from < SECTORS_A_TURN * SECTOR && pending();) {
        uint32_t at = rx.written, k = rx.got - at;
        if (k > SECTOR) k = SECTOR;
        size_t to = at_of(rx.slot) + SECTOR + at;
        if (esp_partition_erase_range(part(), to, SECTOR) != ESP_OK || esp_partition_write(part(), to, in_ring(at), k) != ESP_OK) return "flash";
        rx.sum = esp_rom_crc32_le(rx.sum, in_ring(at), k);
        rx.written = at + k;
    }
    return NULL;
}

static const char *commit(void) /* all written and right: the record, and the photo is there */
{
    if (rx.sum != rx.crc) return "damaged";
    rec_t r = {RECORD_MAGIC, rx.id, rx.seq, rx.size, rx.crc, 0};
    r.check = check_of(&r);
    if (esp_partition_write(part(), at_of(rx.slot), &r, sizeof r) != ESP_OK) return "flash";
    ui_lock();
    slot[rx.slot].used = true, slot[rx.slot].id = rx.id, slot[rx.slot].seq = rx.seq, slot[rx.slot].size = rx.size;
    reorder();
    gal_changed();
    ui_unlock();
    return NULL;
}

static void photo_task(void *arg)
{
    (void)arg;
    uint32_t acked = 0;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pending() ? 0 : pdMS_TO_TICKS(150));
        if (rx.abort) { failed("stopped"); break; }
        const char *why = write_some();
        if (why) { failed(why); break; }
        int64_t idle = (esp_timer_get_time() - rx.last) / 1000;
        uint32_t got = rx.got, room = rx.written + RING - SLACK, ackable = got < room ? got : room;
        if (rx.gap && got - rx.written <= RING - SLACK) rx.gap = false, say("@G resend %u", (unsigned)got), acked = got;
        else if (ackable > acked && (ackable - acked >= ACK_EVERY || idle > 300 || (idle > 1500 && idle % 1500 < 150)))
            say("@G ack %u", (unsigned)ackable), acked = ackable;
        if (rx.written == rx.size) {
            rx.receiving = false;
            say("@G ack %u", (unsigned)got);
            why = commit();
            if (why) { failed(why); break; }
            ESP_LOGI(TAG, "photo %u kept: %u bytes, slot %d", (unsigned)rx.id, (unsigned)rx.size, rx.slot);
            say("@G done %u", (unsigned)rx.id);
            drop();
            ble_update_pace(false);
            rx.busy = false;
            break;
        }
        if (idle > IDLE_MS) { failed("timeout"); break; }
    }
    rx.task = NULL;
    vTaskDelete(NULL);
}

static void put(const char *args)
{
    unsigned id, size, crc;
    if (rx.busy || ota_active()) { say("@G error busy"); return; }
    if (sscanf(args, "%u %u %x", &id, &size, &crc) != 3 || !part()) { say("@G error bad-request"); return; }
    if (size < 64 || size > GAL_BLOB) { say("@G error too-big"); return; }
    bool charging;
    int pct = shell_battery_level(&charging);
    if (!charging && pct >= 0 && pct < 15) { say("@G error battery"); return; }
    int s = -1;
    uint32_t seq = 0;
    for (int k = 0; k < GAL_MAX; k++) {
        if (slot[k].used && slot[k].id == id) { say("@G error exists"); return; }
        if (slot[k].used && slot[k].seq >= seq) seq = slot[k].seq + 1;
        if (!slot[k].used && s < 0) s = k;
    }
    if (s < 0) { say("@G error full"); return; }
    bool ok = true;
    for (unsigned i = 0; i < PIECES && ok; i++) ok = (rx.piece[i] = heap_caps_malloc(PIECE, MALLOC_CAP_SPIRAM)) != NULL;
    if (!ok) { drop(); say("@G error memory"); return; }
    if (esp_partition_erase_range(part(), at_of(s), SECTOR) != ESP_OK) { drop(); say("@G error flash"); return; } /* no record: not a photo */
    rx.id = id, rx.size = size, rx.crc = crc, rx.slot = s, rx.seq = seq, rx.sum = 0;
    rx.got = rx.written = 0, rx.gap = rx.abort = false;
    rx.last = esp_timer_get_time();
    rx.busy = rx.receiving = true;
    if (xTaskCreate(photo_task, "photo", 4096, NULL, 4, &rx.task) != pdPASS) { failed("memory"); return; }
    ESP_LOGI(TAG, "receiving photo %u: %u bytes into slot %d", id, size, s);
    say("@G ready %d", ble_debug_mtu());
    ble_update_pace(true);
}

void photos_data(const uint8_t *d, int n) /* from the Bluetooth host task: only copy */
{
    if (!rx.receiving || n <= 4) return;
    uint32_t at = d[0] | d[1] << 8 | d[2] << 16 | (uint32_t)d[3] << 24, k = (uint32_t)n - 4;
    rx.last = esp_timer_get_time();
    if (at != rx.got) {
        if (at > rx.got) rx.gap = true;
        return;
    }
    if (k > rx.size - at) k = rx.size - at;
    if (at + k - rx.written > RING) { rx.gap = true; return; }
    for (uint32_t done = 0; done < k;) {
        uint32_t to = (at + done) % RING, part_n = PIECE - to % PIECE < k - done ? PIECE - to % PIECE : k - done;
        memcpy(rx.piece[to / PIECE] + to % PIECE, d + 4 + done, part_n);
        done += part_n;
    }
    rx.got = at + k;
    if (rx.task && (rx.got % SECTOR < k || rx.got == rx.size)) xTaskNotifyGive(rx.task);
}

void photos_disconnected(void)
{
    if (rx.receiving) rx.abort = true;
}

void photos_command(const char *args)
{
    if (!strcmp(args, "list")) {
        for (int i = 0; i < count; i++) say("@G item %u %u", (unsigned)slot[order[i]].id, (unsigned)slot[order[i]].size);
        say("@G end %d %d", count, GAL_MAX);
    } else if (!strncmp(args, "put ", 4)) {
        put(args + 4);
    } else if (!strncmp(args, "del ", 4)) {
        unsigned id = (unsigned)strtoul(args + 4, NULL, 10);
        if (rx.busy) { say("@G error busy"); return; }
        for (int s = 0; s < GAL_MAX; s++)
            if (slot[s].used && slot[s].id == id && part() && esp_partition_erase_range(part(), at_of(s), SECTOR) == ESP_OK) {
                ui_lock();
                slot[s].used = false;
                reorder();
                gal_changed();
                ui_unlock();
                say("@G gone %u", id);
                return;
            }
        say("@G error none");
    } else if (!strcmp(args, "abort")) {
        rx.abort = rx.busy;
    }
}
