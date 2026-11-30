/* Firmware updates over Bluetooth, from the Pip app (paired link only).
     "ota begin <bytes> <sha256 hex>"  -> "@O ready <ATT MTU>" (or "@O error <why>"); packets up to MTU - 3 bytes
     data on the update characteristic: [offset, 4 bytes LE][bytes], in order -> "@O ack <bytes in>" now and then,
                                        "@O resend <offset>" after a gap
     all in: checked (SHA-256, a keypet image), then written to the spare slot -> "@O flash <percent>" (each) ... "@O done",
     restart. "ota abort" stops; "ota info" -> "@O info <version> <build id>".
   The whole image waits in PSRAM, in 64 KB pieces (with ~2.4 MB free there, one block for the ~1.8 MB image was often
   not to be had), so the flash is only touched once it is complete and right. With rollback on, a new
   version that does not come up is replaced by the one before (main.c marks it good after a while). */
#include "board.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"
#include "shell.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ota";
#define ACK_EVERY 8192
#define IDLE_MS 20000
#define PIECE 65536u /* a whole number of the 4 KB flash writes */
#define PIECES (4 * 1024 * 1024 / PIECE)

static struct {
    uint8_t *piece[PIECES]; /* the image */
    uint32_t size, got;
    uint8_t sha[32];
    volatile bool receiving, gap, abort, busy; /* busy: from begin until restart or failure */
    int64_t last_data;
    TaskHandle_t task;
} ota;

bool ota_active(void) { return ota.busy; }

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

static void screen(int step, int pct) /* step 1: receiving, 2: installing */
{
    ui_lock();
    shell_updating();
    shell_update_progress(step, pct);
    ui_unlock();
}

static void drop(void)
{
    for (unsigned i = 0; i < PIECES; i++) free(ota.piece[i]), ota.piece[i] = NULL;
}

static bool reserve(uint32_t size)
{
    for (uint32_t at = 0; at < size; at += PIECE)
        if (!(ota.piece[at / PIECE] = heap_caps_malloc(size - at < PIECE ? size - at : PIECE, MALLOC_CAP_SPIRAM))) {
            ESP_LOGW(TAG, "no room for %u bytes of PSRAM: %u in, %u free", (unsigned)size, (unsigned)at,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
            drop();
            return false;
        }
    return true;
}

static void finish_failed(const char *why)
{
    ESP_LOGW(TAG, "update failed: %s", why);
    say("@O error %s", why);
    ota.receiving = false;
    drop();
    ui_lock();
    shell_updating_end();
    ui_unlock();
    ota.busy = false;
}

/* the picked file really is this firmware: an ESP image whose description says "keypet" */
static bool is_keypet(const uint8_t *b, uint32_t n)
{
    if (n < 32 + sizeof(esp_app_desc_t) || b[0] != 0xE9) return false;
    esp_app_desc_t d;
    memcpy(&d, b + 32, sizeof d);
    return d.magic_word == ESP_APP_DESC_MAGIC_WORD && !strncmp(d.project_name, "keypet", sizeof d.project_name);
}

static const char *install(void) /* NULL: done; else why not */
{
    uint8_t sha[32];
    mbedtls_sha256_context c;
    mbedtls_sha256_init(&c);
    mbedtls_sha256_starts(&c, 0);
    for (uint32_t at = 0; at < ota.size; at += PIECE)
        mbedtls_sha256_update(&c, ota.piece[at / PIECE], ota.size - at < PIECE ? ota.size - at : PIECE);
    mbedtls_sha256_finish(&c, sha);
    mbedtls_sha256_free(&c);
    if (memcmp(sha, ota.sha, 32)) return "damaged";
    if (!is_keypet(ota.piece[0], ota.size)) return "not-pip"; /* the description is at the start */
    const esp_partition_t *slot = esp_ota_get_next_update_partition(NULL);
    if (!slot || ota.size > slot->size) return "too-big";
    screen(2, 0);
    say("@O flash 0");
    esp_ota_handle_t h;
    if (esp_ota_begin(slot, ota.size, &h) != ESP_OK) return "flash";
    for (uint32_t at = 0, last = 0; at < ota.size;) {
        uint32_t k = ota.size - at < 4096 ? ota.size - at : 4096;
        if (esp_ota_write(h, ota.piece[at / PIECE] + at % PIECE, k) != ESP_OK) { esp_ota_abort(h); return "flash"; }
        at += k;
        uint32_t pct = (uint32_t)((uint64_t)at * 100 / ota.size);
        if (pct != last) last = pct, say("@O flash %u", (unsigned)pct), screen(2, (int)pct); /* every percent */
    }
    if (esp_ota_end(h) != ESP_OK) return "check";
    if (esp_ota_set_boot_partition(slot) != ESP_OK) return "flash";
    return NULL;
}

static void ota_task(void *arg)
{
    (void)arg;
    uint32_t acked = 0;
    int shown = -1;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(150));
        if (ota.abort) { finish_failed("stopped"); break; }
        int64_t idle = (esp_timer_get_time() - ota.last_data) / 1000;
        uint32_t got = ota.got;
        if (ota.gap) ota.gap = false, say("@O resend %u", (unsigned)got), acked = got;
        else if (got - acked >= ACK_EVERY || (got != acked && idle > 300) || (idle > 1500 && idle % 1500 < 150))
            say("@O ack %u", (unsigned)got), acked = got;
        int pct = (int)((uint64_t)got * 100 / ota.size);
        if (pct != shown) shown = pct, screen(1, pct);
        if (got == ota.size) {
            ota.receiving = false;
            say("@O ack %u", (unsigned)got);
            const char *why = install();
            if (why) { finish_failed(why); break; }
            ESP_LOGI(TAG, "update written: restarting");
            say("@O done");
            vTaskDelay(pdMS_TO_TICKS(1500));
            esp_restart();
        }
        if (idle > IDLE_MS) { finish_failed("timeout"); break; }
    }
    ota.task = NULL;
    vTaskDelete(NULL);
}

static bool hex32(const char *s, uint8_t *out)
{
    for (int i = 0; i < 32; i++) {
        unsigned v;
        if (sscanf(s + i * 2, "%2x", &v) != 1) return false;
        out[i] = (uint8_t)v;
    }
    return true;
}

static void begin(const char *args)
{
    unsigned size;
    char sha[72];
    if (ota.busy) { say("@O error busy"); return; }
    if (sscanf(args, "%u %64s", &size, sha) != 2 || strlen(sha) != 64 || !hex32(sha, ota.sha)) { say("@O error bad-request"); return; }
    bool charging;
    int pct = shell_battery_level(&charging);
    if (!charging && pct >= 0 && pct < 30) { say("@O error battery"); return; }
    if (size < 100000 || size > 4 * 1024 * 1024) { say("@O error too-big"); return; }
    if (!reserve(size)) { say("@O error memory"); return; }
    ota.size = size, ota.got = 0, ota.gap = ota.abort = false;
    ota.last_data = esp_timer_get_time();
    ota.busy = ota.receiving = true;
    screen(1, 0);
    if (xTaskCreate(ota_task, "ota", 6144, NULL, 4, &ota.task) != pdPASS) { finish_failed("memory"); return; }
    ESP_LOGI(TAG, "receiving %u bytes", size);
    say("@O ready %d", ble_debug_mtu());
}

void ota_command(const char *args)
{
    if (!strncmp(args, "begin ", 6)) begin(args + 6);
    else if (!strcmp(args, "abort")) ota.abort = ota.busy;
    else if (!strcmp(args, "info")) {
        const esp_app_desc_t *d = esp_app_get_description();
        say("@O info %s %02x%02x%02x%02x", d->version, d->app_elf_sha256[0], d->app_elf_sha256[1], d->app_elf_sha256[2], d->app_elf_sha256[3]);
    }
}

void ota_data(const uint8_t *d, int n) /* from the Bluetooth host task: only copy */
{
    if (!ota.receiving || n <= 4) return;
    uint32_t at = d[0] | d[1] << 8 | d[2] << 16 | (uint32_t)d[3] << 24, k = (uint32_t)n - 4;
    ota.last_data = esp_timer_get_time();
    if (at != ota.got) { /* a packet went missing (or came again): ask from where we are */
        if (at > ota.got) ota.gap = true;
        return;
    }
    if (k > ota.size - at) k = ota.size - at;
    for (uint32_t done = 0; done < k;) { /* a packet may straddle two pieces */
        uint32_t to = at + done, part = PIECE - to % PIECE < k - done ? PIECE - to % PIECE : k - done;
        memcpy(ota.piece[to / PIECE] + to % PIECE, d + 4 + done, part);
        done += part;
    }
    ota.got = at + k;
    if (ota.task && (ota.got % ACK_EVERY < k || ota.got == ota.size)) xTaskNotifyGive(ota.task);
}

void ota_disconnected(void)
{
    if (ota.receiving) ota.abort = true;
}
