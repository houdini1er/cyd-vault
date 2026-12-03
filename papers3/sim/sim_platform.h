// Simulateur PC de l'interface PaperS3 : remplace ESP-IDF et M5Unified par des bouchons,
// rejoue une sequence d'appuis et enregistre une capture PNG de chaque ecran.
// Uniquement pour la documentation : jamais compile dans le firmware.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <string>
#include <M5GFX.h>
#include <sodium.h>

// ---- ESP-IDF
typedef int esp_err_t;
constexpr esp_err_t ESP_OK = 0, ESP_FAIL = -1;
constexpr esp_err_t ESP_ERR_NVS_NO_FREE_PAGES = 1, ESP_ERR_NVS_NEW_VERSION_FOUND = 2;
#define ESP_ERROR_CHECK(x) (void)(x)
#define EXT_RAM_BSS_ATTR
#define pdMS_TO_TICKS(x) (x)
void vTaskDelay(uint32_t ms);
int64_t esp_timer_get_time();
inline void bootloader_random_enable() {}
typedef void* esp_pm_lock_handle_t;
enum { ESP_PM_CPU_FREQ_MAX };
struct esp_pm_config_t { int max_freq_mhz, min_freq_mhz; bool light_sleep_enable; };
inline esp_err_t esp_pm_configure(const void*) { return ESP_FAIL; }  // pas de gestion d'energie
inline esp_err_t esp_pm_lock_create(int, int, const char*, esp_pm_lock_handle_t*) { return ESP_FAIL; }
inline esp_err_t esp_pm_lock_acquire(esp_pm_lock_handle_t) { return ESP_OK; }
inline esp_err_t esp_pm_lock_release(esp_pm_lock_handle_t) { return ESP_OK; }
inline uint32_t esp_random() { return randombytes_random(); }
inline void esp_fill_random(void* p, size_t n) { randombytes_buf(p, n); }

typedef uint32_t nvs_handle_t;
enum { NVS_READWRITE };
inline esp_err_t nvs_flash_init() { return ESP_OK; }
inline esp_err_t nvs_flash_erase() { return ESP_OK; }
inline esp_err_t nvs_open(const char*, int, nvs_handle_t* h) { *h = 1; return ESP_OK; }
esp_err_t nvs_get_u32(nvs_handle_t, const char* k, uint32_t* v);
esp_err_t nvs_set_u32(nvs_handle_t, const char* k, uint32_t v);
esp_err_t nvs_get_i32(nvs_handle_t, const char* k, int32_t* v);
esp_err_t nvs_set_i32(nvs_handle_t, const char* k, int32_t v);
esp_err_t nvs_get_u8(nvs_handle_t, const char* k, uint8_t* v);
esp_err_t nvs_set_u8(nvs_handle_t, const char* k, uint8_t v);
inline esp_err_t nvs_get_blob(nvs_handle_t, const char*, void*, size_t*) { return ESP_FAIL; }
inline esp_err_t nvs_set_blob(nvs_handle_t, const char*, const void*, size_t) { return ESP_OK; }
inline esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }

struct esp_vfs_littlefs_conf_t { const char* base_path; const char* partition_label; bool format_if_mount_failed; };
inline esp_err_t esp_vfs_littlefs_register(const esp_vfs_littlefs_conf_t*) { return ESP_OK; }
inline esp_err_t esp_littlefs_format(const char*) { return ESP_OK; }

enum spi_host_device_t { SPI2_HOST = 1 };
enum { SPI_DMA_CH_AUTO = 3 };
typedef int gpio_num_t;
struct spi_bus_config_t { int mosi_io_num, miso_io_num, sclk_io_num, quadwp_io_num, quadhd_io_num, max_transfer_sz; };
inline esp_err_t spi_bus_initialize(int, const spi_bus_config_t*, int) { return ESP_OK; }
inline esp_err_t spi_bus_free(int) { return ESP_OK; }
struct sdmmc_card_t { int dummy; };
struct sdmmc_host_t { int slot; int max_freq_khz; };
struct sdspi_device_config_t { int gpio_cs; int host_id; };
struct esp_vfs_fat_sdmmc_mount_config_t { bool format_if_mount_failed; int max_files; };
#define SDSPI_HOST_DEFAULT() sdmmc_host_t{}
#define SDSPI_DEVICE_CONFIG_DEFAULT() sdspi_device_config_t{}
inline esp_err_t esp_vfs_fat_sdspi_mount(const char*, const sdmmc_host_t*, const sdspi_device_config_t*,
                                         const esp_vfs_fat_sdmmc_mount_config_t*, sdmmc_card_t**) {
  return ESP_OK;
}
inline esp_err_t esp_vfs_fat_sdcard_unmount(const char*, sdmmc_card_t*) { return ESP_OK; }

// "/lfs/..." et "/sd/..." rediriges vers ./simfs/
std::string simPath(const char* p);
#define fopen(p, m) fopen(simPath(p).c_str(), m)
#define rename(a, b) rename(simPath(a).c_str(), simPath(b).c_str())
#define remove(p) remove(simPath(p).c_str())
#define stat(p, s) stat(simPath(p).c_str(), s)
#define settimeofday(tv, tz) 0  // l'horloge du PC fait foi

// ---- M5Unified
namespace m5 {
struct rtc_time_t { int8_t hours = -1, minutes = -1, seconds = -1;
  rtc_time_t(int8_t h = -1, int8_t m = -1, int8_t s = -1) : hours(h), minutes(m), seconds(s) {}
  bool isValid() const { return hours >= 0; } };
struct rtc_date_t { int16_t year = 2000; int8_t month = 1, date = -1, weekDay = -1;
  rtc_date_t(int16_t y = 2000, int8_t m = 1, int8_t d = -1, int8_t w = -1) : year(y), month(m), date(d), weekDay(w) {}
  bool isValid() const { return date > 0; } };
struct rtc_datetime_t { rtc_date_t date; rtc_time_t time; };
}

struct SimDisplay : public LGFX_Sprite {
  bool getTouch(int32_t*, int32_t*) { return false; }
  void setEpdMode(epd_mode_t) {}
  void waitDisplay() {}
  bool displayBusy() { return false; }
};

struct SimM5 {
  struct Cfg { bool clear_display, internal_imu, internal_mic, internal_spk, internal_rtc; };
  struct { int32_t getBatteryLevel() { return 87; } int16_t getBatteryVoltage() { return 4040; } bool isCharging() { return false; } void powerOff() { exit(0); } } Power;
  struct { bool isEnabled() { return false; } bool getDateTime(m5::rtc_datetime_t*) { return false; }
           bool setDateTime(const m5::rtc_datetime_t&) { return true; } } Rtc;
  struct { void tone(float, uint32_t) {} void setVolume(int) {} } Speaker;
  SimDisplay Display;
  Cfg config() { return Cfg{}; }
  void begin(const Cfg&);
};
extern SimM5 M5;

// Saisie USB : pas de port USB dans le simulateur
inline void esp_restart() { exit(0); }
namespace usbkb {
inline bool installed_() { return false; }
inline bool begin(uint32_t) { return true; }
inline bool capsLock() { return false; }
inline int type(const char* s, int& skipped) { skipped = 0; return (int)strlen(s); }
inline bool key(uint8_t) { return true; }
}

// Appui suivant du scenario (capture de l'ecran courant avant l'appui)
bool simNextTap(int& x, int& y);

extern const char* WORDS_START;
extern const char* WORDS_END;
