// La PaperS3 vue comme un clavier USB (TinyUSB) : tape un texte dans le champ actif du PC.
// Le port USB quitte alors son role de console et de flash : la carte redemarre apres usage.
#pragma once
#include <stdint.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_timer.h>
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "class/hid/hid_device.h"
#include "azerty_fr.h"

namespace usbkb {

static const uint8_t REPORT[] = {TUD_HID_REPORT_DESC_KEYBOARD()};

static const uint8_t CONFIG[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, TUD_CONFIG_DESC_LEN + TUD_HID_DESC_LEN, 0, 100),
    TUD_HID_DESCRIPTOR(0, 4, HID_ITF_PROTOCOL_KEYBOARD, sizeof(REPORT), 0x81, 8, 10),
};

static const tusb_desc_device_t DEVICE = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0,
    .bDeviceSubClass = 0,
    .bDeviceProtocol = 0,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = TINYUSB_ESPRESSIF_VID,
    .idProduct = 0x4002,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

static const char LANG[] = {0x09, 0x04};
static const char* STRINGS[] = {LANG, "CYD Vault", "Clavier PaperS3", "PAPERS3", "Clavier"};

static volatile uint8_t leds = 0;  // voyants envoyes par le PC (bit 1 = Verr. Maj)
static bool installed = false;

inline bool installed_() { return installed; }

// Installe le pilote et attend que le PC reconnaisse le clavier
inline bool begin(uint32_t timeoutMs) {
  if (!installed) {
    tinyusb_config_t cfg = TINYUSB_DEFAULT_CONFIG();
    cfg.descriptor.device = &DEVICE;
    cfg.descriptor.full_speed_config = CONFIG;
    cfg.descriptor.string = STRINGS;
    cfg.descriptor.string_count = sizeof(STRINGS) / sizeof(STRINGS[0]);
    if (tinyusb_driver_install(&cfg) != ESP_OK) return false;
    installed = true;
  }
  int64_t end = esp_timer_get_time() + (int64_t)timeoutMs * 1000;
  while (!tud_mounted()) {
    if (esp_timer_get_time() > end) return false;
    vTaskDelay(pdMS_TO_TICKS(50));
  }
  vTaskDelay(pdMS_TO_TICKS(300));  // le PC envoie l'etat des voyants juste apres
  return true;
}

inline bool capsLock() { return leds & KEYBOARD_LED_CAPSLOCK; }

static bool report(uint8_t mod, uint8_t key) {
  for (int i = 0; i < 100 && !tud_hid_ready(); i++) vTaskDelay(pdMS_TO_TICKS(2));
  if (!tud_hid_ready()) return false;
  uint8_t keys[6] = {key, 0, 0, 0, 0, 0};
  bool ok = tud_hid_keyboard_report(0, mod, key ? keys : nullptr);
  vTaskDelay(pdMS_TO_TICKS(12));
  return ok;
}

static bool tap(uint8_t mod, uint8_t key) { return report(mod, key) && report(0, 0); }

// Tape le texte. Renvoie le nombre de caracteres envoyes ; skipped = caracteres sans touche
inline int type(const char* s, int& skipped) {
  int sent = 0;
  skipped = 0;
  for (; *s; s++) {
    KbStroke k;
    if (!azertyStroke(*s, k)) { skipped++; continue; }
    if (!tap(k.mod, k.key)) break;
    if (k.dead && !tap(0, KEY_SPACE)) break;  // touche morte suivie d'espace = caractere seul
    sent++;
  }
  return sent;
}

inline bool key(uint8_t key) { return tap(0, key); }

}  // namespace usbkb

// Rappels TinyUSB
extern "C" uint8_t const* tud_hid_descriptor_report_cb(uint8_t) { return usbkb::REPORT; }

extern "C" uint16_t tud_hid_get_report_cb(uint8_t, uint8_t, hid_report_type_t, uint8_t*, uint16_t) {
  return 0;
}

extern "C" void tud_hid_set_report_cb(uint8_t, uint8_t, hid_report_type_t type, uint8_t const* buf,
                                      uint16_t len) {
  if (type == HID_REPORT_TYPE_OUTPUT && len >= 1) usbkb::leds = buf[len - 1];
}
