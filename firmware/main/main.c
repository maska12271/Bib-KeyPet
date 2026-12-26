/* KeyPet firmware for the Waveshare ESP32-S3-Touch-AMOLED-1.75C.
   The UI (ui/) is the same code as the simulator; this file only wires the board to it. */
#include "bsp/esp-bsp.h"
#include "esp_lcd_touch_cst9217.h"
#include "driver/spi_master.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_panel_ops.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_pm.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include <math.h>
#include <string.h>
#include <time.h>
#include "board.h"
#include "pet.h"
#include "face.h"
#include "gallery.h"
#include "bib.h"
#include "shell.h"
#include "theme.h"
#include "alarm.h"
#include "phone.h"
#include "mic.h"
#include "voice.h"

static const char *TAG = "keypet";

#define BOOT_GPIO GPIO_NUM_0
int tz_min = 180; /* UTC+3 until the iPhone tells the real zone (ble.c, Current Time Service) */
#define SAVE_EVERY_S 300

/* Wall clock for the pet. Until the RTC is wired or the phone sets the time, the system clock starts in 1970:
   then Bib simply continues from his last save, without catching up the time he was off. */
static int64_t clock_base;
static int64_t pet_clock(void)
{
    int64_t t = time(NULL);
    return t > 1735689600 ? t : clock_base + esp_timer_get_time() / 1000000; /* after 2025-01-01 = real time */
}

static void pet_load(void)
{
    nvs_handle_t h;
    uint8_t buf[256] __attribute__((aligned(8))); /* read as pet_t below: Xtensa faults on misaligned loads */
    size_t n = sizeof buf;
    if (nvs_open("keypet", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_blob(h, "pet", buf, &n) == ESP_OK && bib_pet_restore(buf, n)) {
        clock_base = ((const pet_t *)buf)->last;
        ESP_LOGI(TAG, "pet restored (%u bytes)", (unsigned)n);
    }
    nvs_close(h);
}

#define DEV_MODE 0 /* temporary, for the making-of video: the developer overlay over Bib from boot (debug page: dev 0/1) */
/* what notifications may show (phone.h PHONE_PRIV_*): read back at boot; settings_save() keeps it */

static void privacy_load(void)
{
    nvs_handle_t h;
    int8_t v;
    if (nvs_open("keypet", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_i8(h, "privacy", &v) == ESP_OK) phone_set_privacy(v);
        nvs_close(h);
    }
}

/* The owner's settings, kept in NVS: what the panel changes */
static int bright = 80; /* the panel's full brightness, % */
static volatile bool bright_changed; /* the panel task applies it */
int settings_brightness(void) { return bright; }
static void panel_kick(void);
void settings_bright(int pct) { bright = pct < 10 ? 10 : pct > 100 ? 100 : pct, bright_changed = true, panel_kick(); }
static volatile int bright_force = -1; /* shown for now over the owner's own, never kept: the torch, the night */
static void settings_bright_force(int pct) { bright_force = pct, bright_changed = true, panel_kick(); }

void settings_save(void)
{
    nvs_handle_t h;
    if (nvs_open("keypet", NVS_READWRITE, &h) != ESP_OK) return;
    uint8_t feat = 0;
    for (int f = 0; f < BIB_F_COUNT && f < 8; f++) feat |= (uint8_t)(bib_feature_on(f) != (f == BIB_F_FRIEND)) << f;
    nvs_set_i16(h, "power", (int16_t)bib_power_after());
    nvs_set_u8(h, "feat", feat);
    uint8_t off2 = 0; /* the features past the eighth: the ones switched off, so one an older save does not know is on */
    for (int f = 8; f < BIB_F_COUNT; f++) off2 |= (uint8_t)!bib_feature_on(f) << (f - 8);
    nvs_set_u8(h, "feat2", off2);
    nvs_set_u8(h, "bright", (uint8_t)bright);
    nvs_set_u8(h, "eco", bib_eco_on());
    nvs_set_u8(h, "vol", (uint8_t)(voice_volume() * 100 + 0.5f));
    nvs_set_u8(h, "night", apps_night_on()), nvs_set_u8(h, "nfrom", (uint8_t)apps_night_from()), nvs_set_u8(h, "nto", (uint8_t)apps_night_to());
    nvs_set_u8(h, "npct", (uint8_t)apps_night_pct()), nvs_set_u8(h, "nnow", apps_night_now());
    nvs_set_i8(h, "privacy", (int8_t)phone_privacy());
    nvs_set_u8(h, "bt", phone_bt_on());
    nvs_set_u8(h, "lang", (uint8_t)lang_now());
    nvs_commit(h);
    nvs_close(h);
}

static void pet_save(void);
static void settings_restart(void) { pet_save(); esp_restart(); } /* «About»: the rest is kept as it changes */

static void settings_load(void)
{
    nvs_handle_t h;
    if (nvs_open("keypet", NVS_READONLY, &h) == ESP_OK) {
        int16_t power;
        uint8_t feat, b, eco, vol;
        if (nvs_get_i16(h, "power", &power) == ESP_OK) bib_power(power);
        if (nvs_get_u8(h, "feat", &feat) == ESP_OK)
            for (int f = 0; f < BIB_F_COUNT && f < 8; f++) bib_feature(f, (feat >> f & 1) != (f == BIB_F_FRIEND)); /* that bit says "off": an older save, from before it, has it on */
        if (nvs_get_u8(h, "feat2", &feat) == ESP_OK)
            for (int f = 8; f < BIB_F_COUNT; f++) bib_feature(f, !(feat >> (f - 8) & 1));
        if (nvs_get_u8(h, "bright", &b) == ESP_OK) bright = b < 10 ? 10 : b > 100 ? 100 : b;
        if (nvs_get_u8(h, "eco", &eco) == ESP_OK) bib_eco(eco);
        if (nvs_get_u8(h, "vol", &vol) == ESP_OK) voice_set_volume(vol / 100.0f);
        uint8_t lang;
        if (nvs_get_u8(h, "lang", &lang) == ESP_OK) shell_language(lang);
        uint8_t bt;
        if (nvs_get_u8(h, "bt", &bt) == ESP_OK) phone_set_bt(bt); /* before ble_start(), which reads it */
        uint8_t nt, nf, nto, npct, nnow;
        if (nvs_get_u8(h, "night", &nt) == ESP_OK && nvs_get_u8(h, "nfrom", &nf) == ESP_OK && nvs_get_u8(h, "nto", &nto) == ESP_OK)
            apps_night(nt, nf, nto);
        if (nvs_get_u8(h, "npct", &npct) == ESP_OK) apps_night_level(npct);
        int16_t tz;
        if (nvs_get_i16(h, "tz", &tz) == ESP_OK) tz_min = tz;
        if (nvs_get_u8(h, "nnow", &nnow) == ESP_OK) apps_night_set(nnow); /* by hand before the restart; a schedule decides
                                                                               again once the clock is known */
        nvs_close(h);
    }
}

void tz_set(int min)
{
    nvs_handle_t h;
    if (min == tz_min) return;
    tz_min = min;
    if (nvs_open("keypet", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_i16(h, "tz", (int16_t)min) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}

static void pet_save(void)
{
    nvs_handle_t h;
    size_t n;
    const void *p = bib_pet_state(&n);
    if (nvs_open("keypet", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_blob(h, "pet", p, n) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}

/* QMI8658 accelerometer. ponytail: register setup from the datasheet, untested until the board arrives */
#define QMI_WHO_AM_I 0x00 /* reads 0x05 */
#define QMI_CTRL1 0x02    /* 0x40: register auto-increment, little endian */
#define QMI_CTRL2 0x03    /* accel: bits 6..4 range (001 = ±4 g), bits 3..0 rate (0110 = ~117 Hz) */
#define QMI_CTRL7 0x08    /* bit 0: accel enable, bit 1: gyro enable (left off: nothing reads it, and it draws power) */
#define QMI_AX_L 0x35     /* accel x, y, z: 6 bytes, little endian */
#define QMI_LSB_PER_G 8192.0f
/* Calibration knob: board axes -> device axes (x right, y toward the top of the screen, z out of the glass).
   Check on the real board: hold it upright facing you, the log must show about (0, +1, 0). */
static const struct { int src; float sign; } AXIS[3] = {{1, -1}, {0, 1}, {2, 1}}; /* sensor turned 90 deg on the board */

static i2c_master_dev_handle_t qmi;
static SemaphoreHandle_t qmi_mx; /* a FIFO read is several transfers: the debug commands must not cut into one */
static float stream_rows_per_ms, te_wait_ms, stream_mb_s;
static volatile int frames_sent;
static int64_t render_start;
static float render_ms; /* LVGL's own drawing, without waiting for the panel */ /* frames that reached the panel, for the status line */
static float refr_ms; /* LVGL refresh time, see refr_cb */
static volatile int panel_want = 100, panel_lit = 100; /* the screen: 0 off (asleep), 25 dimmed, 100; the panel task applies it */
static volatile int pwr_bits = PWR_WAKES | PWR_RADIO | PWR_BATCH | PWR_CALM | PWR_PANEL | PWR_TOUCH;
/* PWR_CALM: lit on a plain page (shell_calm), and left alone there for CALM_AFTER_US without steady drawing, the chip
   is let go as in the dark (80 MHz, light sleep between wakeups); a touch, a button or a new page takes it back */
#define CALM_AFTER_US 1500000
#define CALM_LVGL_MS 30 /* calm: LVGL (and with it the touch) runs 33 times a second, the chip sleeps between */
static volatile bool calm_page, calm_now; /* on a plain page (the microphone shut, the radio slow); and let go there */
static volatile int64_t poked_at;         /* the last touch, button or new page */
static volatile uint32_t frames_total;    /* frames that reached the panel, never reset: is the page drawing steadily? */
void power_bits_set(int bits) { pwr_bits = bits; ble_dark(!panel_want || calm_page); } /* the radio's pace at once */
int power_bits(void) { return pwr_bits; }
static bool dark_slow(void) { return !panel_want && (pwr_bits & PWR_WAKES); } /* dark: the loops wake less often */
static bool dark_batch(void) { return !panel_want && (pwr_bits & PWR_BATCH); } /* dark: they wait to be called */
static volatile uint32_t loops_n[5]; /* wakeups of the sensors, speaker, microphone, LVGL and panel loops: debug "loops" */
static int64_t loops_at;
void loop_report(char *out, int size)
{
    int64_t now = esp_timer_get_time();
    float s = (now - loops_at) / 1e6f;
    snprintf(out, size, "@W sensors=%.1f speaker=%.1f mic=%.1f lvgl=%.1f panel=%.1f /s over %.0f s, dark=%d calm=%d/%d\n", loops_n[0] / s,
             loops_n[1] / s, loops_n[2] / s, loops_n[3] / s, loops_n[4] / s, s, !panel_want, calm_page, calm_now);
    loops_at = now;
    for (int i = 0; i < 5; i++) loops_n[i] = 0;
}
static float face_ms[3]; /* face draw: whole, this core's band, the worker's band (ms, smoothed) */
static float refr_worst, face_worst; /* the slowest refresh and face draw since the last status line, ms */
static const char *refr_worst_on = ""; /* the screen it was on */
static volatile float face_last_worker_us;

static esp_err_t qmi_write(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(qmi, buf, 2, 50);
}

/* Bring-up helper: list every chip on the shared bus (touch, codec, PMIC, IMU, RTC) */
static void i2c_scan(i2c_master_bus_handle_t bus)
{
    for (uint8_t a = 0x08; a < 0x78; a++)
        if (i2c_master_probe(bus, a, 20) == ESP_OK) ESP_LOGI(TAG, "i2c device at 0x%02X", a);
}

static bool qmi_init(i2c_master_bus_handle_t bus)
{
    for (uint8_t addr = 0x6B; addr >= 0x6A; addr--) {
        if (i2c_master_probe(bus, addr, 20) != ESP_OK) continue;
        i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = 400000};
        ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &cfg, &qmi));
        uint8_t reg = QMI_WHO_AM_I, id = 0;
        i2c_master_transmit_receive(qmi, &reg, 1, &id, 1, 50);
        ESP_LOGI(TAG, "QMI8658 at 0x%02X, WHO_AM_I=0x%02X (expect 0x05)", addr, id);
        qmi_mx = xSemaphoreCreateMutex();
        return qmi_write(QMI_CTRL1, 0x40) == ESP_OK && qmi_write(QMI_CTRL2, 0x16) == ESP_OK &&
               qmi_write(QMI_CTRL7, 0x01) == ESP_OK;
    }
    ESP_LOGW(TAG, "QMI8658 not found at 0x6A/0x6B, running without motion");
    return false;
}

static bool qmi_read(float a[3]) /* accel in g, device axes */
{
    uint8_t reg = QMI_AX_L, raw[6];
    if (i2c_master_transmit_receive(qmi, &reg, 1, raw, 6, 50) != ESP_OK) return false;
    float v[3];
    for (int i = 0; i < 3; i++) v[i] = (int16_t)(raw[2 * i] | raw[2 * i + 1] << 8) / QMI_LSB_PER_G;
    for (int i = 0; i < 3; i++) a[i] = AXIS[i].sign * v[AXIS[i].src];
    return true;
}

/* Dark (PWR_BATCH): the sensor keeps its own samples in a FIFO at 31 Hz and the chip collects them 4 times a second,
   so steps, a fall and a turn-over are still all seen, from one wakeup instead of six. Calm (PWR_CALM) the same, read 20 times a second. Lit: no FIFO, one fresh sample
   a tick as before. A FIFO that does not answer sanely is given up (qmi_broken): the old dark loop then. */
#define QMI_CTRL8 0x09     /* bit 7: CTRL9 commands say "done" in STATUSINT bit 7 (not on the INT1 pin, not wired) */
#define QMI_CTRL9 0x0A     /* commands: 0x00 ack, 0x04 empty the FIFO, 0x05 ask to read it */
#define QMI_FIFO_CTRL 0x14 /* bits 3..2 size (10: 64 samples), bits 1..0 mode (00 bypass, 10 stream: the oldest go) */
#define QMI_FIFO_CNT 0x15  /* 2 bytes: the count's low byte (2-byte words), then FIFO_STATUS (bits 1..0 the count's top) */
#define QMI_FIFO_DATA 0x17 /* a burst here pops the FIFO byte after byte (found on the board: auto-increment stays put) */
#define QMI_STATUSINT 0x2D /* bit 7: the CTRL9 command is done */
#define QMI_FIFO_ON 0x0A
#define QMI_FIFO_HZ 31.25f /* CTRL2 rate 1000 */
#define QMI_FIFO_MAX 64
static int qmi_cnt_bytes = 2; /* the FIFO count is in 2-byte words (debug "qmi unit <n>" if the board says otherwise) */
static bool qmi_batch, qmi_broken;
static bool qmi_fresh;      /* just switched on: its first samples are rubbish (seen on the board: saturated, ±4 g) */
static int64_t fifo_ok_at;  /* the last sane FIFO read */

static int qmi_get(uint8_t reg, uint8_t *out, size_t n)
{
    return i2c_master_transmit_receive(qmi, &reg, 1, out, n, 50) == ESP_OK ? (int)n : -1;
}

static bool qmi_ctrl9(uint8_t cmd) /* the handshake: the command, wait for done, ack, wait for done to clear */
{
    uint8_t st = 0;
    if (qmi_write(QMI_CTRL9, cmd) != ESP_OK) return false;
    for (int i = 0; i < 40 && !(st & 0x80); i++)
        if (qmi_get(QMI_STATUSINT, &st, 1) < 0) return false;
    bool done = st & 0x80;
    qmi_write(QMI_CTRL9, 0x00);
    for (int i = 0; i < 40 && (st & 0x80); i++)
        if (qmi_get(QMI_STATUSINT, &st, 1) < 0) break;
    return done;
}

static void qmi_mode(bool batch)
{
    xSemaphoreTake(qmi_mx, portMAX_DELAY);
    qmi_write(QMI_CTRL7, 0x00); /* settings change with the sensor off */
    qmi_write(QMI_CTRL8, 0x80);
    qmi_write(QMI_CTRL2, batch ? 0x18 : 0x16); /* ±4 g at 31 Hz into the FIFO, or 125 Hz read directly */
    qmi_write(QMI_FIFO_CTRL, batch ? QMI_FIFO_ON : 0x00);
    if (batch) qmi_ctrl9(0x04);
    qmi_write(QMI_CTRL7, 0x01);
    qmi_batch = batch, qmi_fresh = true, fifo_ok_at = esp_timer_get_time();
    xSemaphoreGive(qmi_mx);
    ESP_LOGI(TAG, "accelerometer: %s", !batch ? "read every tick" : panel_want ? "FIFO at 31 Hz, read 20 times a second" : "FIFO at 31 Hz, read 4 times a second");
}

static int qmi_fifo(float (*a)[3], int max, uint8_t *cnt) /* what the FIFO holds, oldest first: the number of samples, -1 on an error */
{
    static uint8_t raw[QMI_FIFO_MAX * 6];
    int n = -1;
    xSemaphoreTake(qmi_mx, portMAX_DELAY);
    if (qmi_ctrl9(0x05) && qmi_get(QMI_FIFO_CNT, cnt, 2) == 2) {
        n = ((cnt[1] & 0x03) << 8 | cnt[0]) * qmi_cnt_bytes / 6;
        if (n > max) n = max;
        if (n > QMI_FIFO_MAX) n = QMI_FIFO_MAX;
        if (n > 0 && qmi_get(QMI_FIFO_DATA, raw, n * 6) < 0) n = -1;
    }
    qmi_write(QMI_FIFO_CTRL, QMI_FIFO_ON); /* out of the read mode */
    xSemaphoreGive(qmi_mx);
    for (int k = 0; k < n; k++) {
        float v[3];
        for (int i = 0; i < 3; i++) v[i] = (int16_t)(raw[6 * k + 2 * i] | raw[6 * k + 2 * i + 1] << 8) / QMI_LSB_PER_G;
        for (int i = 0; i < 3; i++) a[k][i] = AXIS[i].sign * v[AXIS[i].src];
    }
    return n;
}

int qmi_debug(const char *what, int reg, int val, char *out, int size)
{
    if (!qmi) return snprintf(out, size, "@Q no accelerometer\n");
    if (!strcmp(what, "unit")) {
        if (val > 0) qmi_cnt_bytes = val;
        return snprintf(out, size, "@Q unit %d batch=%d broken=%d\n", qmi_cnt_bytes, qmi_batch, qmi_broken);
    }
    if (!strcmp(what, "fifo")) {
        static float a[QMI_FIFO_MAX][3];
        uint8_t cnt[2] = {0};
        int n = qmi_fifo(a, QMI_FIFO_MAX, cnt), w = snprintf(out, size, "@Q fifo cnt=%u status=0x%02X n=%d", cnt[0], cnt[1], n);
        for (int k = 0; k < n && k < 4 && w < size; k++) w += snprintf(out + w, size - w, " (%.2f %.2f %.2f)", a[k][0], a[k][1], a[k][2]);
        if (w < size) w += snprintf(out + w, size - w, "\n");
        return w;
    }
    xSemaphoreTake(qmi_mx, portMAX_DELAY);
    uint8_t v[8] = {0};
    int n = val < 1 ? 1 : val > 8 ? 8 : val;
    esp_err_t e = !strcmp(what, "w") ? qmi_write((uint8_t)reg, (uint8_t)val) : qmi_get((uint8_t)reg, v, n) == n ? ESP_OK : ESP_FAIL;
    xSemaphoreGive(qmi_mx);
    if (!strcmp(what, "w")) return snprintf(out, size, "@Q w 0x%02X=0x%02X %s\n", reg, val, e == ESP_OK ? "ok" : "failed");
    int w = snprintf(out, size, "@Q r 0x%02X:", reg);
    for (int i = 0; i < n && w < size; i++) w += snprintf(out + w, size - w, " %02X", v[i]);
    if (w < size) w += snprintf(out + w, size - w, e == ESP_OK ? "\n" : " failed\n");
    return w;
}

/* ---------- AXP2101 power manager (0x34): battery gauge and the PWR key ---------- */
#define AXP_STATUS1 0x00      /* bit 5 VBUS good, bit 3 battery present */
#define AXP_STATUS2 0x01      /* bits 6..5: 01 charging */
#define AXP_GAUGE_CTRL 0x18   /* bit 3: fuel gauge on */
#define AXP_ADC_CTRL 0x30     /* bit 0: battery voltage ADC on */
#define AXP_DCDC_OFF 0x23     /* bits 3..1: DCDC4..2 too low switches everything off */
#define AXP_DCDC_EN 0x80      /* bits 3..0: DCDC4..1 */
#define AXP_LDO_EN 0x90       /* bit 0 ALDO1, then ALDO2-4, BLDO1-2, CPUSLDO, DLDO1; DLDO2 is bit 0 of the next */
#define AXP_IRQ_EN2 0x41      /* bit 3: PWR key short press */
#define AXP_IRQ_STATUS2 0x49  /* same bit, write 1 to clear */
#define AXP_BAT_PERCENT 0xA4
#define AXP_VBAT_H 0x34       /* battery voltage, mV: 6 bits here, 8 in the next register */
static i2c_master_dev_handle_t pmu;

static int pmu_get(uint8_t reg)
{
    uint8_t v;
    return i2c_master_transmit_receive(pmu, &reg, 1, &v, 1, 50) == ESP_OK ? v : -1;
}

static void pmu_set(uint8_t reg, uint8_t v)
{
    uint8_t buf[2] = {reg, v};
    i2c_master_transmit(pmu, buf, 2, 50);
}

static bool pmu_init(i2c_master_bus_handle_t bus)
{
    i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x34, .scl_speed_hz = 400000};
    if (i2c_master_bus_add_device(bus, &cfg, &pmu) != ESP_OK) return false;
    int g = pmu_get(AXP_GAUGE_CTRL), adc = pmu_get(AXP_ADC_CTRL), irq = pmu_get(AXP_IRQ_EN2);
    if (g < 0) return false;
    pmu_set(AXP_GAUGE_CTRL, (uint8_t)(g | 0x08));
    pmu_set(AXP_ADC_CTRL, (uint8_t)(adc | 0x01));
    pmu_set(AXP_IRQ_EN2, (uint8_t)(irq | 0x08));
    pmu_set(AXP_IRQ_STATUS2, 0xFF); /* forget presses from before we started */
    /* the chip comes up with every output on, but the board (its schematic) uses two: DCDC1, the 3.3 V of everything,
       and ALDO1, the codecs' analog side. The rest goes off; first their "too low" guard, or it might take that for a fault */
    int guard = pmu_get(AXP_DCDC_OFF), dcdc = pmu_get(AXP_DCDC_EN);
    if (guard >= 0 && dcdc >= 0) {
        pmu_set(AXP_DCDC_OFF, (uint8_t)(guard & ~0x0E));
        pmu_set(AXP_DCDC_EN, (uint8_t)(dcdc & ~0x0E));
        pmu_set(AXP_LDO_EN, 0x01), pmu_set(AXP_LDO_EN + 1, 0x00);
    }
    return true;
}

static struct { int mv, pct; bool charging, usb; } bat = {.pct = -1};
static esp_pm_lock_handle_t on_usb;

static void pmu_battery(void)
{
    int s1 = pmu_get(AXP_STATUS1), s2 = pmu_get(AXP_STATUS2), pct = pmu_get(AXP_BAT_PERCENT);
    int vh = pmu_get(AXP_VBAT_H), vl = pmu_get(AXP_VBAT_H + 1);
    if (s1 < 0) return;
    bool present = s1 & 0x08, charging = s2 >= 0 && ((s2 >> 5) & 0x03) == 0x01;
    bat.pct = present && pct >= 0 && pct <= 100 ? pct : -1, bat.charging = charging, bat.usb = s1 & 0x20;
    bat.mv = present && vh >= 0 && vl >= 0 ? (vh & 0x3F) << 8 | vl : 0;
    shell_battery(bat.pct, charging);
    /* on USB power no light sleep at all: the USB driver lets go of its own lock when the host stops its 1 ms frames
       (an idle port suspended by the computer), and a sleep then kills the link until the cable is replugged */
    static bool held;
    if (on_usb && held != bat.usb) bat.usb ? esp_pm_lock_acquire(on_usb) : esp_pm_lock_release(on_usb), held = bat.usb;
}

/* ---------- the battery log: a row a minute in flash, to measure what a charge lasts ----------
   Charge him full, unplug, let him run down, plug in and read it with "bat" (the panel saves it as CSV). A ring of
   16-byte rows behind the mood history in the "storage" partition: ~17 h, kept across restarts; the uptime starts
   again at 0 on every boot, so each run is easy to tell apart. */
#define BATLOG_AT (64 * 1024) /* the mood history (debug.c) has the first 24 KB */
#define BATLOG_SECTORS 4
#define BATLOG_SLOTS (BATLOG_SECTORS * 4096 / 16)
typedef struct { uint32_t seq, up_s; uint16_t mv; uint8_t pct, flags, lit, asleep, wakes, tag; } batrow_t;
/* flags: 1 charging, 2 USB, 4 eco, 8 PWR_WAKES, 16 PWR_RADIO, 32 PWR_BATCH, 64 PWR_CALM, 128 PWR_PANEL; asleep: % of the minute in light sleep; wakes: a second.
   Rows from before (asleep and wakes unknown) end "Pb1" where these have asleep, wakes, '2' */
_Static_assert(sizeof(batrow_t) == 16, "a flash slot");
#define BATROW_OLD(r) ((r).asleep == 'P' && (r).wakes == 'b' && (r).tag == '1')
#define BATROW_OK(r) ((r).tag == '2' || BATROW_OLD(r))
static const esp_partition_t *batlog;
static int batlog_next;
static uint32_t batlog_seq;

static void batlog_load(void)
{
    batlog = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (!batlog) return;
    batrow_t r;
    for (int i = 0; i < BATLOG_SLOTS; i++)
        if (esp_partition_read(batlog, BATLOG_AT + i * 16, &r, 16) == ESP_OK && BATROW_OK(r) && r.seq >= batlog_seq)
            batlog_seq = r.seq + 1, batlog_next = (i + 1) % BATLOG_SLOTS;
}

static void batlog_put(int lit_pct, int asleep_pct, int wakes)
{
    if (!batlog || bat.pct < 0) return;
    batrow_t r = {batlog_seq++, (uint32_t)(esp_timer_get_time() / 1000000), (uint16_t)bat.mv, (uint8_t)bat.pct,
                  (uint8_t)(bat.charging | bat.usb << 1 | bib_eco_on() << 2 | (pwr_bits & 31) << 3), (uint8_t)lit_pct,
                  (uint8_t)asleep_pct, (uint8_t)(wakes > 255 ? 255 : wakes), '2'};
    if (batlog_next % 256 == 0) esp_partition_erase_range(batlog, BATLOG_AT + batlog_next * 16, 4096);
    esp_partition_write(batlog, BATLOG_AT + batlog_next * 16, &r, 16);
    batlog_next = (batlog_next + 1) % BATLOG_SLOTS;
}

void batlog_dump(void (*out)(const char *))
{
    char b[64];
    batrow_t r;
    for (int k = 0; batlog && k < BATLOG_SLOTS; k++) { /* oldest first: from the slot after the newest, round the ring */
        int i = (batlog_next + k) % BATLOG_SLOTS;
        if (esp_partition_read(batlog, BATLOG_AT + i * 16, &r, 16) != ESP_OK || !BATROW_OK(r)) continue;
        snprintf(b, sizeof b, "@B %lu %lu %u %u %u %u %d %d\n", (unsigned long)r.seq, (unsigned long)r.up_s, r.mv, r.pct, r.flags, r.lit,
                 BATROW_OLD(r) ? -1 : r.asleep, BATROW_OLD(r) ? -1 : r.wakes);
        out(b);
        if (k % 32 == 31) vTaskDelay(1); /* let the USB drain */
    }
    out("@B end\n");
}

void batlog_clear(void)
{
    if (batlog) esp_partition_erase_range(batlog, BATLOG_AT, BATLOG_SECTORS * 4096);
    batlog_next = 0;
}

void pmu_report(char *out, int size) /* debug "pmu": which rails are on (0x80 DCDCs, 0x90/0x91 LDOs) and their voltage codes */
{
    int n = snprintf(out, size, "@U");
    for (int r = 0x80; r <= 0x9A && n < size - 9; r++)
        if (r <= 0x86 || r >= 0x90) n += snprintf(out + n, size - n, " %02X=%02X", r, pmu_get((uint8_t)r) & 0xFF);
    snprintf(out + n, size - n, "\n");
}

static bool pmu_pwr_pressed(void)
{
    int st = pmu_get(AXP_IRQ_STATUS2);
    if (st < 0 || !(st & 0x08)) return false;
    pmu_set(AXP_IRQ_STATUS2, 0x08);
    return true;
}

/* 50 Hz: accelerometer and the BOOT key into the UI, plus a status line every 5 s */
/* While the screen is lit the chip runs flat out (the face needs both cores at 240 MHz); dark, these locks go and
   it drops to 80 MHz and light-sleeps between wakeups, unless something else holds it (Bluetooth between its radio
   events, an open I2S, the USB host on the debug port). */
static esp_pm_lock_handle_t lit_cpu, lit_awake;
static volatile int64_t slept_us;   /* light sleep, summed by the exit callback (the idle task) */
static volatile uint32_t slept_n;   /* and how many times: each one ends in a wakeup */
/* why each light sleep ended, and how long it was meant to last against how long it did: debug "sleep" (answers @Z, starts
   again) - to find what keeps waking the chip */
static volatile uint32_t why_n[5], act_n[5], exp_n[5]; /* why: timer, Bluetooth, a pin, else, no sleep (time left too short); durations: <0.1, <1, <10, <100 ms, more */
static volatile int64_t expect_us;
static int bucket(int64_t us) { return us < 100 ? 0 : us < 1000 ? 1 : us < 10000 ? 2 : us < 100000 ? 3 : 4; }
static esp_err_t on_sleep(int64_t us, void *arg) { (void)arg; expect_us = us; return ESP_OK; }
static esp_err_t on_wake(int64_t us, void *arg)
{
    (void)arg;
    exp_n[bucket(expect_us)]++; /* called on every idle check, also when the time left was too short to sleep (us = 0) */
    if (us <= 0) { why_n[4]++; return ESP_OK; }
    slept_us += us, slept_n++;
    uint32_t c = esp_sleep_get_wakeup_causes();
    why_n[c & BIT(ESP_SLEEP_WAKEUP_TIMER) ? 0 : c & BIT(ESP_SLEEP_WAKEUP_BT) ? 1 : c & BIT(ESP_SLEEP_WAKEUP_GPIO) ? 2 : 3]++;
    act_n[bucket(us)]++;
    return ESP_OK;
}
void sleep_report(char *out, int size)
{
    snprintf(out, size, "@Z timer=%lu bt=%lu gpio=%lu other=%lu none=%lu slept=[%lu %lu %lu %lu %lu] meant=[%lu %lu %lu %lu %lu]\n",
             (unsigned long)why_n[0], (unsigned long)why_n[1], (unsigned long)why_n[2], (unsigned long)why_n[3], (unsigned long)why_n[4],
             (unsigned long)act_n[0], (unsigned long)act_n[1], (unsigned long)act_n[2], (unsigned long)act_n[3], (unsigned long)act_n[4],
             (unsigned long)exp_n[0], (unsigned long)exp_n[1], (unsigned long)exp_n[2], (unsigned long)exp_n[3], (unsigned long)exp_n[4]);
    for (int i = 0; i < 5; i++) why_n[i] = act_n[i] = exp_n[i] = 0;
}
static void sleep_take(int64_t *us, uint32_t *n) /* and start again */
{
    *us = slept_us, *n = slept_n;
    slept_us -= *us, slept_n -= *n;
}

static void pm_start(void)
{
    esp_pm_config_t pm = {.max_freq_mhz = 240, .min_freq_mhz = 80, .light_sleep_enable = true};
    esp_err_t e = esp_pm_configure(&pm);
    if (e != ESP_OK) ESP_LOGW(TAG, "power management off: %s", esp_err_to_name(e));
    esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "lit", &lit_cpu);
    esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "lit", &lit_awake);
    esp_pm_lock_acquire(lit_cpu), esp_pm_lock_acquire(lit_awake);
    esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "usb_power", &on_usb);
    esp_pm_sleep_cbs_register_config_t cbs = {.enter_cb = on_sleep, .exit_cb = on_wake};
    esp_pm_light_sleep_register_cbs(&cbs);
}

/* light sleep isolates every pin (an S3 workaround, not optional); these must hold through it: the panel's and the
   touch's resets (floating, they reset the chips), the panel's select, the amplifier, the I2C pull-ups, the bottom key */
static void pm_keep_pins(void)
{
    const gpio_num_t keep[] = {BSP_LCD_RST, BSP_LCD_TOUCH_RST, BSP_LCD_CS, BSP_POWER_AMP_IO, BSP_I2C_SCL, BSP_I2C_SDA, BOOT_GPIO};
    for (int k = 0; k < sizeof keep / sizeof keep[0]; k++) gpio_sleep_sel_dis(keep[k]);
}

static void pm_lit(bool lit)
{
    if (lit) esp_pm_lock_acquire(lit_cpu), esp_pm_lock_acquire(lit_awake);
    else esp_pm_lock_release(lit_awake), esp_pm_lock_release(lit_cpu);
    ESP_LOGI(TAG, "chip %s", lit ? "awake" : panel_want ? "calm" : "sleeping between wakeups");
}

static TaskHandle_t sensors_h;
static void boot_isr(void *arg) /* the bottom key went down while the loop waits (dark): wake it now, not at its next read */
{
    (void)arg;
    gpio_intr_disable(BOOT_GPIO); /* a level interrupt: once, until the loop arms it again */
    BaseType_t woke = pdFALSE;
    vTaskNotifyGiveFromISR(sensors_h, &woke);
    if (woke) portYIELD_FROM_ISR();
}

/* the dark FIFO looks sane: samples come, and lying still they weigh about 1 g; else it is given up for this run */
static void fifo_check(int n, float (*s)[3], int64_t now)
{
    static int bad;
    float m = 0;
    for (int k = 0; k < n; k++) m += sqrtf(s[k][0] * s[k][0] + s[k][1] * s[k][1] + s[k][2] * s[k][2]);
    if (n > 0 && m / n > 0.3f && m / n < 3.0f) fifo_ok_at = now, bad = 0;
    else if (n < 0 || n > 0 || now - fifo_ok_at > 1500000) bad++;
    if (bad >= 4) {
        qmi_broken = true;
        ESP_LOGW(TAG, "accelerometer FIFO gave up (n=%d, %.2f g): reading every tick again", n, n > 0 ? m / n : 0);
    }
}

static void sensors_task(void *arg)
{
    sensors_h = xTaskGetCurrentTaskHandle();
    bool imu = qmi_init(bsp_i2c_get_handle());
    bool power = pmu_init(bsp_i2c_get_handle());
    if (!power) ESP_LOGW(TAG, "AXP2101 not answering: no battery level, no PWR key");
    int64_t last_bat = 0, last_batlog = esp_timer_get_time();
    int lit = 0, ticks = 0;
    bool ble_off = false, lit_held = true;
    batlog_load();
    gpio_config_t io = {.pin_bit_mask = 1ULL << BOOT_GPIO, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    gpio_config(&io);
    /* dark the loop sleeps 250 ms: the bottom key wakes the chip (light sleep) and the loop (interrupt) at once */
    gpio_wakeup_enable(BOOT_GPIO, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    gpio_isr_handler_add(BOOT_GPIO, boot_isr, NULL);
    gpio_intr_disable(BOOT_GPIO);
    int64_t last = esp_timer_get_time(), last_log = last, last_save = last;
    int boot_prev = 1;
    float mic_peak = 0;
    static float s[QMI_FIFO_MAX][3]; /* the samples of this tick: one, or what the FIFO held */
    for (;;) {
        bool batch = imu && !qmi_broken && (dark_batch() || calm_now);
        if (imu && batch != qmi_batch) qmi_mode(batch);
        if (batch) { /* dark: 4 times a second (the top key, polled over I2C, answers within 0.25 s); calm: 20 (50 ms);
                        a touch wakes it too (touch_read) */
            if (gpio_get_level(BOOT_GPIO)) gpio_intr_enable(BOOT_GPIO);
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(dark_batch() ? 250 : 50));
            gpio_intr_disable(BOOT_GPIO);
        } else vTaskDelay(pdMS_TO_TICKS(dark_slow() ? 40 : 20)); /* dark: 25 a second still counts steps and catches a fall */
        loops_n[0]++;
        int64_t now = esp_timer_get_time();
        static bool kept; /* up and running a while: an update over Bluetooth is good, no going back */
        if (!kept && now > 15000000) kept = true, esp_ota_mark_app_valid_cancel_rollback();
        float dt = (now - last) / 1e6f;
        last = now;
        int boot = gpio_get_level(BOOT_GPIO), n = 0;
        if (batch) {
            uint8_t cnt[2];
            n = qmi_fifo(s, QMI_FIFO_MAX, cnt);
            if (!qmi_fresh) fifo_check(n, s, now);
            dt = 1 / QMI_FIFO_HZ;
        } else n = imu && qmi_read(s[0]);
        if (qmi_fresh) qmi_fresh = false, n = 0; /* the read just after a switch: thrown away */
        bool have_a = n > 0, pwr = power && pmu_pwr_pressed();
        float *a = s[have_a ? n - 1 : 0]; /* the newest, for the log */

        ui_lock();
        static bool real_time;
        if (!real_time && time(NULL) > 1735689600) { /* the iPhone just set the real clock */
            real_time = true;
            size_t n;
            const pet_t *pet = bib_pet_state(&n);
            if (pet->last < 1735689600) bib_pet_rebase(time(NULL)); /* he lived on a made-up clock: no jump in age */
        }
        for (int k = 0; k < n; k++) shell_imu(s[k][0], s[k][1], s[k][2], dt);
        if (mic_db() > mic_peak) mic_peak = mic_db();
        shell_time(pet_clock(), tz_min);
        alarm_clock(real_time);
        if (now - last_save > SAVE_EVERY_S * 1000000LL) last_save = now, pet_save();
        /* the bottom key is GPIO 0; the top one reaches us as the AXP2101's short-press interrupt
           (a long press is the PMU's own power off) */
        if ((boot_prev && !boot) || pwr) poked_at = now; /* a button: full speed for what it opens */
        if (boot_prev && !boot) shell_button(BIB_BTN_BOOT);
        if (!boot_prev && boot) shell_button_up(BIB_BTN_BOOT); /* let go: for an app that tells a press from a hold */
        if (pwr) shell_button(BIB_BTN_PWR);
        if (power && now - last_bat > 2000000) last_bat = now, pmu_battery();
        bib_info_t in;
        bib_get_info(&in);
        int want = bib_display_level();
        if (want != panel_want) panel_want = want, panel_kick();
        bool quiet = bib_eco_on() && !panel_want; /* saving energy: Bluetooth sleeps with the screen */
        bool page = (pwr_bits & PWR_CALM) && panel_want > 0 && shell_calm();
        static const char *where_was;
        if (shell_where() != where_was) where_was = shell_where(), poked_at = now; /* a new page: its way in at full speed */
        ui_unlock();
        static uint32_t frames_was;
        static int64_t frames_at;
        static bool drawing; /* more than 8 frames a second: an animation, a running stopwatch... */
        if (now - frames_at >= 500000) drawing = frames_total - frames_was > 4, frames_was = frames_total, frames_at = now;
        calm_page = page;
        calm_now = page && !drawing && now - poked_at > CALM_AFTER_US;
        bool full = panel_want > 0 && !calm_now;
        boot_prev = boot;
        if (quiet != ble_off) ble_off = quiet, ble_quiet(quiet);
        if (lit_held != full) lit_held = full, pm_lit(full);
        lit += panel_want > 0, ticks++;
        if (now - last_batlog > 60000000) {
            int64_t us;
            uint32_t n;
            sleep_take(&us, &n);
            int64_t span = now - last_batlog;
            batlog_put(lit * 100 / ticks, (int)(us * 100 / span), (int)(n * 1000000LL / span));
            last_batlog = now, lit = ticks = 0;
        }
        static bool dark_was;
        if ((panel_want == 0 || page) != dark_was) dark_was = panel_want == 0 || page, ble_dark(dark_was); /* the radio's own pace */

        if (now - last_log > 5000000) {
            last_log = now;
            char note[96]; /* the developer HUD's last line: what only the board knows */
            snprintf(note, sizeof note, "озу %u К · psram %.1f М · лицо %.0f мс", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1048576.0f, face_ms[0]);
            bib_dev_note(note);
            ESP_LOGI(TAG, "mood=%s reaction=%s steps=%d face=%.1f ms refresh=%.1f ms accel=(%.2f %.2f %.2f) free psram=%u internal=%u",
                     in.mood, in.reaction, in.steps, in.frame_ms, refr_ms, have_a ? a[0] : 0, have_a ? a[1] : 0,
                     have_a ? a[2] : 0, (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
            ESP_LOGI(TAG, "face draw %.1f ms on two cores (bands %.1f / %.1f ms), battery %s %d mV%s%s", face_ms[0], face_ms[1], face_ms[2],
                     shell_battery_text(), bat.mv, bat.usb ? ", USB" : "", bib_eco_on() ? ", eco" : "");
            ESP_LOGI(TAG, "screen %s: %d frames/s to the panel, render %.1f ms", shell_where(), frames_sent / 5, render_ms);
            frames_sent = 0;
            ESP_LOGI(TAG, "panel: TE wait %.1f ms (in parallel), stream %.0f rows/ms (%.1f MB/s)", te_wait_ms, stream_rows_per_ms, stream_mb_s);
            /* the averages above hide a single slow frame: the worst of the last 5 s, and what was on */
            const char *wm, *wr;
            ui_lock();
            float wf = bib_frame_worst(5, &wm, &wr);
            ui_unlock();
            ESP_LOGI(TAG, "worst in 5 s: Bib's frame %.0f ms (%s%s%s), refresh %.0f ms (%s), face draw %.0f ms", wf, wm, *wr ? ", " : "", wr,
                     refr_worst, refr_worst_on, face_worst);
            refr_worst = face_worst = 0;
            if (mic_on()) ESP_LOGI(TAG, "mic: %.0f dB, loudest %.0f dB in 5 s%s", mic_db(), mic_peak, mic_blowing() ? ", blowing" : "");
            mic_peak = 0;
            ESP_LOGI(TAG, "pet: %02d h food=%.2f energy=%.2f fun=%.2f love=%.2f walk=%.2f day=%+.2f %s", in.hour, in.food,
                     in.energy, in.fun, in.love, in.walk, in.day_mood, in.asleep ? "asleep" : "awake");
        }
    }
}

/* Bib's voice through the ES8311 codec. ponytail: untested until the board arrives; when he is quiet
   the task just sleeps instead of streaming silence. */
#define AUDIO_RATE 16000
#define MIC_GAIN_DB 24 /* ui/mic.c's MIC_SPL_OFFSET assumes this */

/* the ES7210 microphones on the same I2S as the speaker (so the same rate): 20 ms at a time into the meter */
static void mic_task(void *arg)
{
    esp_codec_dev_handle_t mic = bsp_audio_codec_microphone_init();
    esp_codec_dev_sample_info_t fs = {.sample_rate = AUDIO_RATE, .channel = 1, .bits_per_sample = 16};
    if (!mic || esp_codec_dev_open(mic, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGW(TAG, "microphone init failed: no noise meter, no blowing");
        vTaskDelete(NULL);
    }
    esp_codec_dev_set_in_gain(mic, MIC_GAIN_DB);
    static int16_t buf[AUDIO_RATE / 50];
    bool open = true;
    for (int k = 0;; k++) {
        if (k % 25 == 0) { /* twice a second: does anyone listen? (Bib's breath and bangs, the noise meter) */
            ui_lock();
            /* only while he is looked at: an open microphone keeps the I2S running, and with it the chip never
               light-sleeps (the speaker's side is shut then too, audio_task). The noise meter holds the screen on */
            bool want = (bib_mic_wanted() && panel_want > 0 && !calm_page) || !strcmp(shell_where(), "noise") || !strcmp(shell_where(), "ask");
            ui_unlock();
            if (want != open) {
                if (want) open = esp_codec_dev_open(mic, &fs) == ESP_CODEC_DEV_OK, esp_codec_dev_set_in_gain(mic, MIC_GAIN_DB);
                else esp_codec_dev_close(mic), mic_stop(), open = false;
                ESP_LOGI(TAG, "microphone %s", open ? "on" : "off");
            }
        }
        loops_n[2]++;
        /* dark: asks again each time; PWR_BATCH, or a plain page, once a second (there it is never wanted for Bib) */
        if (!open) {
            vTaskDelay(pdMS_TO_TICKS(dark_batch() || calm_page ? 1000 : dark_slow() ? 200 : 20));
            k = dark_slow() || calm_page ? 24 : k;
            continue;
        }
        if (esp_codec_dev_read(mic, buf, sizeof buf) == ESP_CODEC_DEV_OK) mic_feed(buf, AUDIO_RATE / 50, AUDIO_RATE);
        else vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static TaskHandle_t audio_h;
static void audio_wake(void) { if (audio_h) xTaskNotifyGive(audio_h); }

static void audio_task(void *arg)
{
    esp_codec_dev_handle_t spk = bsp_audio_codec_speaker_init();
    if (!spk) {
        ESP_LOGW(TAG, "speaker init failed, Bib stays silent");
        vTaskDelete(NULL);
    }
    esp_codec_dev_sample_info_t fs = {.sample_rate = AUDIO_RATE, .channel = 1, .bits_per_sample = 16};
    esp_codec_dev_open(spk, &fs);
    esp_codec_dev_set_out_vol(spk, 70);
    xTaskCreate(mic_task, "mic", 3072, NULL, 4, NULL); /* after the speaker: it set up the I2S both share */
    audio_h = xTaskGetCurrentTaskHandle();
    voice_on_say(audio_wake);
    static int16_t buf[256];
    bool open = true;
    bool clocked = false; /* opening the mic starts our channel too, for its clock, and nothing stops it again */
    int64_t sound_at = 0;  /* the last sound played */
    int level = 70;
    for (;;) {
        if (mic_on()) clocked = true;
        int want = voice_loud() ? 90 : 70; /* louder while Bib calls to be found or an alarm rings */
        if (open && want != level) level = want, esp_codec_dev_set_out_vol(spk, level);
        if (!voice_busy()) {
            /* an open I2S keeps the chip awake: shut it while dark and silent (and the mic, sharing it, is shut).
               The channel the mic left running is ours to shut: open and close it */
            bool shut = !panel_want || (calm_page && esp_timer_get_time() - sound_at > 3000000); /* a plain page: after 3 s quiet */
            if ((open || clocked) && shut && !mic_on()) {
                if (!open) esp_codec_dev_open(spk, &fs);
                esp_codec_dev_close(spk), open = clocked = false;
            }
            /* shut and dark: a sound may start 0.1 s late; PWR_BATCH: voice_say wakes us (a second at most, for the volume) */
            if (!open && (dark_batch() || calm_page)) ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
            else vTaskDelay(pdMS_TO_TICKS(!open && dark_slow() ? 100 : 20));
            loops_n[1]++;
            continue;
        }
        if (!open) open = true, esp_codec_dev_open(spk, &fs), esp_codec_dev_set_out_vol(spk, level = want);
        voice_render(buf, 256);
        esp_codec_dev_write(spk, buf, sizeof buf);
        sound_at = esp_timer_get_time();
    }
}

/* ---------- the display: our own LVGL port, synced to the panel's scan ----------
   The panel's TE (tearing effect) pulse is wired to GPIO 13 (found by probing: 60 Hz, high in vertical blanking);
   the BSP does not use it. LVGL draws only what changed into a full frame buffer in PSRAM (direct mode). When a
   frame is done the changed rows wait for TE and then stream to the panel without a pause, byte-swapped through two
   internal DMA bounce buffers at 80 MHz QSPI: faster than the scan, so the scan, starting right behind us, never
   overtakes a half-sent eye. LVGL draws byte-swapped, so the rows go straight from the frame. */
#define LCD_TE_GPIO 13
#define LCD_QSPI_HZ (80 * 1000 * 1000)
#define LCD_W BSP_LCD_H_RES
#define LCD_H BSP_LCD_V_RES
#define LCD_CHUNK 8192 /* rows go out in chunks this big through two internal DMA buffers (12 KB: barely faster) */
#define LCD_QUEUE 3     /* SPI transactions in flight (the two chunks and the window commands) */
static esp_lcd_panel_io_handle_t lcd_io;
static esp_lcd_panel_handle_t lcd_panel;
static esp_lcd_touch_handle_t lcd_touch;
static SemaphoreHandle_t te_sem, chunk_free, ui_mutex, stream_req, flushed;
static uint8_t *chunk_buf[2]; /* internal DMA buffers the rows go out through, allocated once */
static lv_area_t box, dirty = {0, LCD_H, LCD_W - 1, -1}; /* the rows to send, the rows changed so far */
static const uint16_t *frame;
static lv_display_t *disp_flushing;
static volatile bool flush_due; /* LVGL waits for its frame to go out */
/* stream_rows_per_ms must stay well above the scan's ~28 rows/ms */

void ui_lock(void) { xSemaphoreTakeRecursive(ui_mutex, portMAX_DELAY); }
void ui_unlock(void) { xSemaphoreGiveRecursive(ui_mutex); }

static void brightness(int percent) /* the CO5300's 0x51, as the BSP sends it */
{
    uint8_t v = (uint8_t)(percent * 255 / 100);
    esp_lcd_panel_io_tx_param(lcd_io, 0x02 << 24 | 0x51 << 8, &v, 1);
}

static void IRAM_ATTR te_isr(void *arg)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(te_sem, &woken);
    if (woken) portYIELD_FROM_ISR();
}

static bool IRAM_ATTR chunk_sent(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *ev, void *ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(chunk_free, &woken);
    return woken == pdTRUE;
}

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    /* direct mode, drawn byte-swapped as the panel wants it: px is the whole frame. Collect the changed rows and,
       when the frame is complete, hand them to the panel task; LVGL may not draw into the frame again until they
       are out (flush_ready comes from there), but the face can render the next frame meanwhile. */
    if (a->y1 < dirty.y1) dirty.y1 = a->y1;
    if (a->y2 > dirty.y2) dirty.y2 = a->y2;
    if (!lv_display_flush_is_last(d)) { lv_display_flush_ready(d); return; }
    render_ms += ((esp_timer_get_time() - render_start) / 1000.0f - render_ms) * 0.1f;
    box = (lv_area_t){0, dirty.y1 & ~1, LCD_W - 1, dirty.y2 | 1}; /* whole rows: contiguous in the frame */
    if (box.y2 >= LCD_H) box.y2 = LCD_H - 1;
    dirty = (lv_area_t){0, LCD_H, LCD_W - 1, -1};
    frame = (const uint16_t *)px, disp_flushing = d, flush_due = true;
    xSemaphoreTake(flushed, 0); /* a "done" left over from a flush nobody waited for */
    xSemaphoreGive(stream_req);
}

/* One address window for the rows, then the pixels in chunks: copied from the PSRAM frame into one internal
   buffer while the other goes out by DMA (RAMWR, then "memory write continue"). No allocation per frame: the SPI
   driver's own bounce buffers came from the little internal RAM left with BLE on and slowed the stream. */
static void rows_window(int y1, int y2)
{
    const int x1 = 6, x2 = LCD_W - 1 + 6; /* the panel's column offset, as the BSP sets it */
    uint8_t ca[4] = {x1 >> 8, x1 & 0xFF, x2 >> 8, x2 & 0xFF}, ra[4] = {y1 >> 8, y1 & 0xFF, y2 >> 8, y2 & 0xFF};
    esp_lcd_panel_io_tx_param(lcd_io, 0x02 << 24 | 0x2A << 8, ca, 4);
    esp_lcd_panel_io_tx_param(lcd_io, 0x02 << 24 | 0x2B << 8, ra, 4);
}

static void rows_done(void) /* all out */
{
    for (int k = 0; k < 2; k++) xSemaphoreTake(chunk_free, pdMS_TO_TICKS(100));
    for (int k = 0; k < 2; k++) xSemaphoreGive(chunk_free);
}

static void rows_out(int y1, int y2, const uint16_t *src)
{
    rows_window(y1, y2);
    size_t total = (size_t)(y2 - y1 + 1) * LCD_W * 2, off = 0;
    for (int n = 0; off < total; n ^= 1) {
        size_t len = total - off < LCD_CHUNK ? total - off : LCD_CHUNK;
        if (xSemaphoreTake(chunk_free, pdMS_TO_TICKS(100)) != pdTRUE) break; /* a lost frame beats a frozen screen */
        memcpy(chunk_buf[n], (const uint8_t *)src + off, len);
        esp_lcd_panel_io_tx_color(lcd_io, 0x32 << 24 | (off ? 0x3C : 0x2C) << 8, chunk_buf[n], len);
        off += len;
    }
    rows_done();
}

/* A page sliding over the old one (th_cover): the two are joined row by row on the way to the panel, so nothing is drawn
   or copied in PSRAM and every pulse gets its frame. LVGL's frame holds the old page and is left alone meanwhile. */
static struct {
    const uint16_t *volatile page; /* NULL: no slide */
    volatile int x;                /* where the new page's left edge is, -LCD_W..LCD_W */
    volatile bool last;
} slide;
static SemaphoreHandle_t slide_over;

static void slide_out(const uint16_t *old, const uint16_t *new, int x)
{
    enum { ROWS = LCD_CHUNK / (LCD_W * 2) };
    rows_window(0, LCD_H - 1);
    for (int y = 0, n = 0; y < LCD_H; y += ROWS, n ^= 1) {
        int rows = LCD_H - y < ROWS ? LCD_H - y : ROWS;
        if (xSemaphoreTake(chunk_free, pdMS_TO_TICKS(100)) != pdTRUE) break;
        for (int r = 0; r < rows; r++) {
            uint16_t *to = (uint16_t *)chunk_buf[n] + r * LCD_W;
            const uint16_t *a = old + (y + r) * LCD_W, *b = new + (y + r) * LCD_W;
            if (x >= 0) memcpy(to, a, x * 2), memcpy(to + x, b, (LCD_W - x) * 2);
            else memcpy(to, b - x, (LCD_W + x) * 2), memcpy(to + LCD_W + x, a + LCD_W + x, -x * 2);
        }
        esp_lcd_panel_io_tx_color(lcd_io, 0x32 << 24 | (y ? 0x3C : 0x2C) << 8, chunk_buf[n], rows * LCD_W * 2);
    }
    rows_done();
}

static void slide_show(const uint16_t *page, int x) /* LVGL's task: only says where, the panel task sends the newest */
{
    if (page) {
        if (!slide.page) slide.last = false, xSemaphoreTake(slide_over, 0);
        slide.x = x, slide.page = page;
        xSemaphoreGive(stream_req);
    } else if (slide.page) {
        slide.last = true;
        xSemaphoreGive(stream_req);
        xSemaphoreTake(slide_over, portMAX_DELAY); /* the page is freed after this */
    }
}

static void panel_kick(void) { if (stream_req) xSemaphoreGive(stream_req); } /* the panel task looks at once */

/* The panel dark: with PWR_PANEL its controller sleeps too (0x10: display-off alone leaves it scanning, its supplies on).
   It keeps its settings. Out of sleep it wants PANEL_SLEEP_US before it may show, and as long before the next sleep;
   meanwhile LVGL draws, and what shows first is the new picture whole. */
#define PANEL_SLEEP_US 120000
static struct { bool asleep, showing; int64_t at; } slp; /* showing: out of sleep since `at`, to be lit; asleep since `at` */

static void panel_settle(void) /* what is left of the wait since the last change */
{
    int64_t left = slp.at + PANEL_SLEEP_US - esp_timer_get_time();
    if (slp.at && left > 0) vTaskDelay(pdMS_TO_TICKS(left / 1000) + 1);
}

static void panel_on(void)
{
    esp_lcd_panel_disp_on_off(lcd_panel, true);
    brightness((bright_force >= 0 ? bright_force : bright) * panel_lit / 100);
}

static void panel_off(void)
{
    brightness(0), esp_lcd_panel_disp_on_off(lcd_panel, false);
    slp.showing = false;
    if (!(pwr_bits & PWR_PANEL)) return;
    panel_settle();
    esp_lcd_panel_io_tx_param(lcd_io, 0x02 << 24 | 0x10 << 8, NULL, 0);
    slp.asleep = true, slp.at = esp_timer_get_time();
}

static void panel_wake(void)
{
    if (!slp.asleep) { panel_on(); return; }
    panel_settle();
    esp_lcd_panel_io_tx_param(lcd_io, 0x02 << 24 | 0x11 << 8, NULL, 0);
    slp.asleep = false, slp.showing = true, slp.at = esp_timer_get_time();
}

/* sends the changed rows: on the next blanking, in one go (one address window, the SPI driver streams the rest).
   Above LVGL's priority so it starts the moment the pulse comes. (Pausing the face meanwhile was tried: the stream
   got no faster, the face 8 ms slower.) */
static void panel_task(void *arg)
{
    for (;;) {
        /* everything that needs it kicks it: polling 20 times a second was most of what woke the chip in the dark */
        int64_t left = slp.at + PANEL_SLEEP_US - esp_timer_get_time();
        TickType_t wait = pdMS_TO_TICKS(!(pwr_bits & PWR_PANEL) ? 50 : 1000);
        if (slp.showing) wait = left > 0 ? pdMS_TO_TICKS(left / 1000) + 1 : 0;
        bool req = xSemaphoreTake(stream_req, wait) == pdTRUE;
        loops_n[4]++;
        if (slp.showing && esp_timer_get_time() - slp.at >= PANEL_SLEEP_US) {
            slp.showing = false;
            if (frame && !slide.page) rows_out(0, LCD_H - 1, frame); /* whole: whatever it kept is old */
            panel_on();
        }
        if (panel_want != panel_lit || bright_changed) { /* on or off: from here, so nothing else talks to the panel meanwhile */
            bright_changed = false;
            int was = panel_lit;
            panel_lit = panel_want;
            if (!panel_lit) { if (was) panel_off(); } /* a brightness changed in the dark waits for the light */
            else if (!was) panel_wake();
            else if (!slp.showing) brightness((bright_force >= 0 ? bright_force : bright) * panel_lit / 100);
            if (was != panel_lit) ESP_LOGI(TAG, "screen %s", !panel_lit ? "off" : panel_lit < 100 ? "dimmed" : "on"); /* not each step of a fade */
        }
        if (!req) continue;
        if (!flush_due) {
            if (!slide.page) continue;
            xSemaphoreTake(te_sem, 0);
            xSemaphoreTake(te_sem, pdMS_TO_TICKS(25));
            bool last = slide.last; /* before x: the last one is where it ends */
            frames_sent++, frames_total++;
            slide_out(frame, slide.page, slide.x);
            if (last) slide.page = NULL, xSemaphoreGive(slide_over);
            continue;
        }
        flush_due = false;
        int64_t t0 = esp_timer_get_time();
        xSemaphoreTake(te_sem, 0);                 /* an old pulse does not count */
        xSemaphoreTake(te_sem, pdMS_TO_TICKS(25)); /* go on regardless if TE ever stops */
        int64_t t1 = esp_timer_get_time();
        lv_area_t r = box;
        frames_sent++, frames_total++;
        rows_out(r.y1, r.y2, frame + r.y1 * LCD_W);
        int64_t t2 = esp_timer_get_time();
        lv_display_flush_ready(disp_flushing);
        xSemaphoreGive(flushed);
        if (slide.page) xSemaphoreGive(stream_req); /* a slide began while this went out */
        te_wait_ms += ((t1 - t0) / 1000.0f - te_wait_ms) * 0.1f;
        if (t2 > t1) stream_rows_per_ms += ((r.y2 - r.y1 + 1) * 1000.0f / (t2 - t1) - stream_rows_per_ms) * 0.1f;
        if (t2 > t1) stream_mb_s += ((float)LCD_W * (r.y2 - r.y1 + 1) * 2 / (t2 - t1) - stream_mb_s) * 0.1f;
    }
}

/* LVGL waits for a flush by spinning unless given this: block instead, and leave core 0 to the face and BLE */
static void flush_wait(lv_display_t *d)
{
    (void)d;
    xSemaphoreTake(flushed, pdMS_TO_TICKS(200)); /* given by the panel task right after flush_ready */
}

/* The CST9217's driver reads one finger; the gallery's pinch wants two. The same read for both, from the same
   register (a point is 5 bytes, the second after the count and the ack); on an error the driver's own, which resets it. */
static esp_err_t (*touch_read_one)(esp_lcd_touch_handle_t tp);
static esp_err_t touch_read_two(esp_lcd_touch_handle_t tp)
{
    uint8_t reg = 0x00, d[15];
    if (esp_lcd_panel_io_tx_param(tp->io, 0xD0, &reg, 1) != ESP_OK) return touch_read_one(tp);
    vTaskDelay(pdMS_TO_TICKS(2));
    if (esp_lcd_panel_io_rx_param(tp->io, -1, d, sizeof d) != ESP_OK) return touch_read_one(tp);
    if (d[6] != 0xAB) return ESP_ERR_INVALID_RESPONSE;
    int n = d[5] & 0x7F;
    portENTER_CRITICAL(&tp->data.lock);
    tp->data.points = 0;
    for (int i = 0; i < n && i < 2; i++) {
        const uint8_t *q = d + i * 5 + (i ? 2 : 0);
        if ((q[0] & 0x0F) != 0x06) continue;
        tp->data.coords[tp->data.points].x = (uint16_t)(q[1] << 4 | q[3] >> 4);
        tp->data.coords[tp->data.points].y = (uint16_t)(q[2] << 4 | (q[3] & 0x0F));
        tp->data.points++;
    }
    portEXIT_CRITICAL(&tp->data.lock);
    return ESP_OK;
}

/* Dark and locked in a pocket, or lying on the glass, no touch counts: the chip sleeps deep (0xD105, from its command
   mode 0xD101) and is not read. Only its reset wakes it, and it answers ~50 ms later. True: asleep or just waking */
static bool touch_asleep(void)
{
    static bool off;
    static int64_t back_at;
    bool want = !panel_want && (pwr_bits & PWR_TOUCH);
    if (want && !shell_locked()) {
        bib_info_t in;
        bib_get_info(&in);
        want = in.face_down;
    }
    if (want && !off) {
        uint8_t cmd = 0x01, sleep = 0x05;
        esp_err_t e = esp_lcd_panel_io_tx_param(lcd_touch->io, 0xD1, &cmd, 1);
        vTaskDelay(pdMS_TO_TICKS(10));
        if (e == ESP_OK) e = esp_lcd_panel_io_tx_param(lcd_touch->io, 0xD1, &sleep, 1);
        off = true;
        ESP_LOGI(TAG, "touch asleep (%s)", esp_err_to_name(e));
    } else if (!want && off) {
        gpio_set_level(BSP_LCD_TOUCH_RST, 0);
        vTaskDelay(pdMS_TO_TICKS(10));
        gpio_set_level(BSP_LCD_TOUCH_RST, 1);
        off = false, back_at = esp_timer_get_time() + 50000;
        ESP_LOGI(TAG, "touch awake");
    }
    return off || esp_timer_get_time() < back_at;
}

#define MENU_DEMO 0 /* 1: a pretend finger scrolls the menu after boot, to time it (bring-up bench) */
static void touch_read(lv_indev_t *indev, lv_indev_data_t *data)
{
#if MENU_DEMO
    int64_t ms = esp_timer_get_time() / 1000;
    if (ms > 9000) {
        int ph = ms % 1200; /* drag up 300 ms, lift, drag down 300 ms, lift */
        bool down = ph < 300 || (ph >= 600 && ph < 900);
        int t = ph % 600;
        data->point.x = 233;
        data->point.y = ph < 600 ? 380 - t * 260 / 300 : 120 + t * 260 / 300;
        data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        return;
    }
#endif
    if (touch_asleep()) { data->state = LV_INDEV_STATE_RELEASED; return; }
    esp_lcd_touch_point_data_t p[2] = {0};
    uint8_t n = 0;
    esp_lcd_touch_read_data(lcd_touch);
    esp_lcd_touch_get_data(lcd_touch, p, &n, 2);
    if (n) data->point.x = p[0].x, data->point.y = p[0].y;
    gal_touch2(n > 1, p[1].x, p[1].y); /* LVGL's pointer is one finger: the gallery's pinch is told the other */
    data->state = n ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if (n) { /* a finger: full speed now, not at the sensors loop's next look */
        poked_at = esp_timer_get_time();
        if ((calm_now || !panel_want) && sensors_h) calm_now = false, xTaskNotifyGive(sensors_h);
    }
}

static uint32_t tick_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void lvgl_task(void *arg)
{
    for (;;) {
        ui_lock();
        uint32_t wait = lv_timer_handler();
        ui_unlock();
        /* Bib's tick asks every 4 ms; dark, nothing is drawn, so 20 (PWR_WAKES: 5) times a second lets the chip sleep between */
        uint32_t cap = panel_lit ? (calm_now ? 50 : 10) : (pwr_bits & PWR_WAKES) ? 200 : 50;
        if (!panel_lit) wait = cap;
        else if (calm_now && wait < CALM_LVGL_MS) wait = CALM_LVGL_MS; /* Bib's 4 ms tick waits: he is not on screen */
        vTaskDelay(pdMS_TO_TICKS(wait < 1 ? 1 : wait > cap ? cap : wait));
        loops_n[3]++;
    }
}

static lv_display_t *display_start(void)
{
    /* the panel as bsp_display_new() sets it up, but at 80 MHz instead of 40 */
    const co5300_lcd_init_cmd_t init[] = { /* used during esp_lcd_panel_init only */
        {0xFE, (uint8_t[]){0x20}, 1, 0}, {0x19, (uint8_t[]){0x10}, 1, 0}, {0x1C, (uint8_t[]){0xA0}, 1, 0},
        {0xFE, (uint8_t[]){0x00}, 1, 0}, {0xC4, (uint8_t[]){0x80}, 1, 0}, {0x3A, (uint8_t[]){0x55}, 1, 0},
        {0x35, (uint8_t[]){0x00}, 1, 0}, /* TE on: the pulse on GPIO 13 */
        {0x53, (uint8_t[]){0x20}, 1, 0}, {0x51, (uint8_t[]){0xFF}, 1, 0}, {0x63, (uint8_t[]){0xFF}, 1, 0},
        {0x2A, (uint8_t[]){0x00, 0x06, 0x01, 0xD7}, 4, 0}, {0x2B, (uint8_t[]){0x00, 0x00, 0x01, 0xD1}, 4, 600},
        {0x11, NULL, 0, 600}, {0x29, NULL, 0, 0},
    };
    const spi_bus_config_t bus = CO5300_PANEL_BUS_QSPI_CONFIG(BSP_LCD_PCLK, BSP_LCD_DATA0, BSP_LCD_DATA1, BSP_LCD_DATA2, BSP_LCD_DATA3,
                                                              LCD_CHUNK);
    ESP_ERROR_CHECK(spi_bus_initialize(BSP_LCD_SPI_NUM, &bus, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_spi_config_t io_cfg = CO5300_PANEL_IO_QSPI_CONFIG(BSP_LCD_CS, chunk_sent, NULL);
    io_cfg.pclk_hz = LCD_QSPI_HZ;
    io_cfg.trans_queue_depth = LCD_QUEUE;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BSP_LCD_SPI_NUM, &io_cfg, &lcd_io));
    co5300_vendor_config_t vendor = {.init_cmds = init, .init_cmds_size = sizeof init / sizeof init[0], .flags = {.use_qspi_interface = 1}};
    const esp_lcd_panel_dev_config_t pcfg = {.reset_gpio_num = BSP_LCD_RST, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
                                             .bits_per_pixel = BSP_LCD_BITS_PER_PIXEL, .vendor_config = &vendor};
    ESP_ERROR_CHECK(esp_lcd_new_panel_co5300(lcd_io, &pcfg, &lcd_panel));
    esp_lcd_panel_set_gap(lcd_panel, 0x06, 0);
    esp_lcd_panel_reset(lcd_panel);
    esp_lcd_panel_init(lcd_panel);
    esp_lcd_panel_disp_on_off(lcd_panel, true);

    te_sem = xSemaphoreCreateBinary();
    chunk_free = xSemaphoreCreateCounting(2, 2);
    for (int k = 0; k < 2; k++) chunk_buf[k] = heap_caps_malloc(LCD_CHUNK, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    assert(chunk_buf[0] && chunk_buf[1]);
    stream_req = xSemaphoreCreateBinary();
    slide_over = xSemaphoreCreateBinary();
    flushed = xSemaphoreCreateBinary();
    ui_mutex = xSemaphoreCreateRecursiveMutex();
    gpio_config_t te = {.pin_bit_mask = 1ULL << LCD_TE_GPIO, .mode = GPIO_MODE_INPUT, .intr_type = GPIO_INTR_POSEDGE};
    gpio_config(&te);
    gpio_install_isr_service(0);
    gpio_isr_handler_add(LCD_TE_GPIO, te_isr, NULL);

    lv_init();
    lv_tick_set_cb(tick_ms);
    lv_display_t *disp = lv_display_create(LCD_W, LCD_H);
    size_t fb_size = LCD_W * LCD_H * 2;
    void *fb = heap_caps_aligned_alloc(64, fb_size, MALLOC_CAP_SPIRAM);
    assert(fb);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565_SWAPPED); /* big-endian, as the panel takes it */
    lv_display_set_buffers(disp, fb, NULL, fb_size, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_display_set_flush_wait_cb(disp, flush_wait);
    th_cover_host(slide_show);

    /* bsp_touch_new() by hand: its link to the chip waits for an answer for ever, and one lost on the shared bus hung
       everything (this runs under ui_lock). After 50 ms the read fails, and the next transfer resets the bus */
    esp_lcd_panel_io_i2c_config_t tio_cfg = ESP_LCD_TOUCH_IO_I2C_CST9217_CONFIG();
    tio_cfg.scl_speed_hz = 400000, tio_cfg.transaction_timeout_ms = 50;
    esp_lcd_touch_config_t tcfg = {.x_max = LCD_W, .y_max = LCD_H, .rst_gpio_num = BSP_LCD_TOUCH_RST, .int_gpio_num = BSP_LCD_TOUCH_INT,
                                   .flags = {.mirror_x = 1, .mirror_y = 1}};
    esp_lcd_panel_io_handle_t tio;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(bsp_i2c_get_handle(), &tio_cfg, &tio));
    ESP_ERROR_CHECK(esp_lcd_touch_new_i2c_cst9217(tio, &tcfg, &lcd_touch));
    touch_read_one = lcd_touch->read_data, lcd_touch->read_data = touch_read_two;
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touch_read);
    xTaskCreatePinnedToCore(panel_task, "panel", 4096, NULL, 7, NULL, 0);
    return disp;
}

/* Bib's eyes on both cores: the LVGL task renders one band of rows, this worker the other */
static TaskHandle_t face_worker;
static SemaphoreHandle_t face_done;
static struct { void (*job)(void *, int, int); void *ctx; int y0, y1; } face_band;

static void face_worker_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        int64_t t = esp_timer_get_time();
        face_band.job(face_band.ctx, face_band.y0, face_band.y1);
        face_last_worker_us = (float)(esp_timer_get_time() - t);
        face_ms[2] += (face_last_worker_us / 1000.0f - face_ms[2]) * 0.1f;
        xSemaphoreGive(face_done);
    }
}

static float face_split = 0.5f; /* share of the rows for the worker, steered so both bands take as long */
static void face_two_cores(void (*job)(void *, int, int), void *ctx, int y0, int y1)
{
    int mid = y0 + (int)((y1 - y0) * face_split);
    face_band.job = job, face_band.ctx = ctx, face_band.y0 = y0, face_band.y1 = mid;
    int64_t t0 = esp_timer_get_time();
    xTaskNotifyGive(face_worker);
    job(ctx, mid, y1);
    int64_t t1 = esp_timer_get_time();
    xSemaphoreTake(face_done, portMAX_DELAY);
    int64_t t2 = esp_timer_get_time();
    face_ms[0] += ((t2 - t0) / 1000.0f - face_ms[0]) * 0.1f;
    if ((t2 - t0) / 1000.0f > face_worst) face_worst = (t2 - t0) / 1000.0f;
    face_ms[1] += ((t1 - t0) / 1000.0f - face_ms[1]) * 0.1f;
    /* worker band ~ t2 - t0 when it finishes last; move the split toward the slower side's lighter share */
    float mine = (float)(t1 - t0), theirs = face_last_worker_us;
    if (mine + theirs > 0) face_split += 0.15f * (mine - theirs) / (mine + theirs);
    face_split = face_split < 0.15f ? 0.15f : face_split > 0.85f ? 0.85f : face_split;
}

/* The face renders in the background: this task draws the next frame (with the worker, on both cores) while LVGL
   shows the current one. Below LVGL's priority on core 0, so LVGL's own drawing goes first there. */
static TaskHandle_t face_master;
static struct { face_t *f; uint16_t *buf; int w, h; } face_job;

static void face_master_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        face_draw(face_job.f, face_job.buf, face_job.w, face_job.h);
        face_busy = 0;
    }
}

static void face_start_bg(face_t *f, uint16_t *buf, int w, int h)
{
    face_job.f = f, face_job.buf = buf, face_job.w = w, face_job.h = h;
    face_busy = 1;
    xTaskNotifyGive(face_master);
}

/* how long LVGL spends on a refresh (render + flush to the panel), averaged, for the status line */
static int64_t refr_start;
static void refr_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_RENDER_START) { render_start = esp_timer_get_time(); return; }
    if (lv_event_get_code(e) == LV_EVENT_REFR_START) refr_start = esp_timer_get_time();
    else {
        float ms = (esp_timer_get_time() - refr_start) / 1000.0f;
        refr_ms += (ms - refr_ms) * 0.1f;
        if (ms > refr_worst) refr_worst = ms, refr_worst_on = shell_where();
    }
}

void app_main(void)
{
    pm_start();
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    face_done = xSemaphoreCreateBinary();
    /* on the core LVGL is not pinned to; same priority so it gets the CPU as soon as a band is ready */
    xTaskCreatePinnedToCore(face_worker_task, "face", 6144, NULL, 6, &face_worker, 1);
    face_parallel = face_two_cores;
    xTaskCreatePinnedToCore(face_master_task, "face bg", 6144, NULL, 4, &face_master, 0);
    face_start = face_start_bg;
    lv_display_t *disp = display_start();
    brightness(bright);
    pm_keep_pins(); /* after the drivers set them up */
    i2c_scan(bsp_i2c_get_handle());

    ui_lock();
    lv_rand_set_seed(esp_random());
    privacy_load();
    settings_load();
    weather_load();
    apps_settings_host(settings_brightness, settings_bright, settings_save, settings_bright_force); /* the settings panel changes them too */
    apps_version(esp_app_get_description()->version);
    apps_on_restart(settings_restart);
    lv_display_add_event_cb(disp, refr_cb, LV_EVENT_REFR_START, NULL);
    lv_display_add_event_cb(disp, refr_cb, LV_EVENT_REFR_READY, NULL);
    lv_display_add_event_cb(disp, refr_cb, LV_EVENT_RENDER_START, NULL);
    shell_create();
    bib_wake_up(); /* out of black, sleepy, a shake */
    if (DEV_MODE) bib_dev(true);
    pet_load();
    shell_time(pet_clock(), tz_min);
#if MENU_DEMO
    shell_button(BIB_BTN_PWR); /* into the menu */
#endif
    ui_unlock();
    xTaskCreatePinnedToCore(lvgl_task, "lvgl", 8192, NULL, 6, NULL, 0); /* core 0; the face worker has core 1 */

    voice_init(AUDIO_RATE);
    xTaskCreate(sensors_task, "sensors", 4096, NULL, 5, NULL);
    xTaskCreate(audio_task, "audio", 4096, NULL, 6, NULL);
    ble_start();
    debug_start();
}
