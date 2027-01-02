// ARMOR-NODE-SOLAR - the USB host of an inverter's USB port, with Espressif's usb_host library and usb_host_hid component.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// Only the s3-wifi board: the s3-eth board has one socket, on the native USB, and no second way to flash it. A question goes out as SET_REPORT requests (output report, id 0) of 8 bytes and the
// answer comes in the input reports of the interrupt endpoint. A second client of the library only looks at whatever is plugged in, so the panel can tell the VID, PID and class of a device that is
// not HID. No hub: the inverter is plugged straight in. A device that cannot be enumerated is only told by the error lines of the host's drivers, which this file looks at (core/usb_guard.hpp).
// Nothing here has run on a board.
#include "usb_port.hpp"

#include "core/usb_hid_link.hpp"

#ifdef ARMOR_BOARD_S3_ETH

namespace armor::usbhost {
void set_limits(const usbguard::Limits&) {}
std::unique_ptr<ports::Port> open(std::uint16_t, std::uint16_t, std::string& error) { error = "pins"; return nullptr; }
bool connected() { return false; }
const char* waiting_error() { return "usb_no_device"; }
std::string device_id() { return std::string(); }
std::string diagnosis() { return std::string(); }
}  // namespace armor::usbhost

#else

#include <mutex>
extern "C" {
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "usb/hid_host.h"
#include "usb/usb_host.h"
}
#include "usb/cdc_acm_host.h"   // C and C++ parts of its own: not inside extern "C"
#include "usb/vcp.hpp"
#include "usb/vcp_ch34x.hpp"
#include "usb/vcp_cp210x.hpp"
#include "usb/vcp_ftdi.hpp"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <deque>

namespace armor::usbhost {
namespace {
constexpr char kTag[] = "armor-usb";

std::mutex g_lock;   // guards the link, the handle and the wanted ids
usbhid::Link g_link;
hid_host_device_handle_t g_handle = nullptr;
std::uint16_t g_want_vid = 0, g_want_pid = 0;
bool g_started = false, g_failed = false;
std::mutex g_send_lock;   // a SET_REPORT is under way: the device is not closed meanwhile
std::atomic<hid_host_device_handle_t> g_close_later{nullptr};   // a device that went away while a write held g_send_lock: the write closes it when it is done

// Closes the device an unplug left for the write that was under way. The caller holds g_send_lock.
void close_pending() {
  if (hid_host_device_handle_t device = g_close_later.exchange(nullptr)) hid_host_device_close(device);
}
void serial_task(void*);   // the serial converters (below)

// ---- a device that cannot be enumerated ---------------------------------------------------------------------------------------
//
// ESP-IDF 5.5 tells no client that an enumeration failed: its drivers only write error lines (tags ENUM and HUB), from the task that runs usb_host_lib_handle_events. Those lines are looked at here, on their
// way to the log; every other task's lines pass untouched. The wait between retries is made in that same task, which is the one that moves the retries forward.

std::mutex g_guard_lock;   // guards g_guard; nothing is logged while it is held
usbguard::Guard g_guard;
std::atomic<TaskHandle_t> g_library_task{nullptr};
vprintf_like_t g_previous_log = nullptr;
char g_log_line[96];   // only the library task writes it

std::uint64_t now_ms() { return static_cast<std::uint64_t>(esp_timer_get_time() / 1000); }

int log_filter(const char* format, va_list args) {
  if (xTaskGetCurrentTaskHandle() == g_library_task.load()) {
    va_list copy;
    va_copy(copy, args);
    const int written = std::vsnprintf(g_log_line, sizeof g_log_line, format, copy);
    va_end(copy);
    if (written > 0 && usbguard::is_stack_error(g_log_line)) {
      bool hide = false;
      std::uint32_t pause = 0;
      {
        std::lock_guard<std::mutex> guard(g_guard_lock);
        const std::uint64_t now = now_ms();
        hide = g_guard.on_error(now);
        pause = g_guard.take_pause(now);
      }
      if (pause > 0) vTaskDelay(pdMS_TO_TICKS(pause));
      if (hide) return 0;   // neither to the console nor to the log of the panel
    }
  }
  return g_previous_log != nullptr ? g_previous_log(format, args) : std::vprintf(format, args);
}

// Says once when the lines start being hidden and once when the trouble is over, so that a quiet log is not taken for a working socket.
void tell_guard_changes() {
  static bool was_hiding = false;
  bool hiding = false;
  std::uint32_t errors = 0;
  {
    std::lock_guard<std::mutex> guard(g_guard_lock);
    hiding = g_guard.hiding(now_ms());
    errors = g_guard.errors();
  }
  if (hiding == was_hiding) return;
  was_hiding = hiding;
  if (hiding) ESP_LOGW(kTag, "something on the USB socket cannot be read (check D+/D-, the cable and the 5 V): %u errors so far, the next ones are not printed", static_cast<unsigned>(errors));
  else ESP_LOGW(kTag, "the USB errors stopped: they are printed again (%u in all)", static_cast<unsigned>(errors));
}

void library_task(void* argument) {
  usb_host_config_t host{};
  host.intr_flags = ESP_INTR_FLAG_LEVEL1;
  g_library_task.store(xTaskGetCurrentTaskHandle());
  const esp_err_t result = usb_host_install(&host);
  xTaskNotify(static_cast<TaskHandle_t>(argument), result == ESP_OK ? 1 : 2, eSetValueWithOverwrite);
  if (result != ESP_OK) { vTaskDelete(nullptr); return; }
  for (;;) {
    std::uint32_t flags = 0;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) usb_host_device_free_all();
  }
}

// ---- looking at whatever is plugged in (HID or not) ---------------------------------------------------------------------------

usb_host_client_handle_t g_client = nullptr;
usb_device_handle_t g_seen = nullptr;   // kept open so that its unplugging is told to this client
std::uint8_t g_new_address = 0;
bool g_gone = false;

void client_event(const usb_host_client_event_msg_t* message, void*) {
  if (message->event == USB_HOST_CLIENT_EVENT_NEW_DEV) g_new_address = message->new_dev.address;
  else if (message->event == USB_HOST_CLIENT_EVENT_DEV_GONE) g_gone = true;
}

void look_at(std::uint8_t address) {
  usb_device_handle_t device = nullptr;
  { std::lock_guard<std::mutex> guard(g_guard_lock); g_guard.on_device(); }   // it enumerated: whatever failed before is over
  if (g_seen != nullptr || usb_host_device_open(g_client, address, &device) != ESP_OK) return;
  usbhid::DeviceInfo info;
  info.present = true;
  const usb_device_desc_t* description = nullptr;
  if (usb_host_get_device_descriptor(device, &description) == ESP_OK && description != nullptr) {
    info.vid = description->idVendor;
    info.pid = description->idProduct;
    info.device_class = description->bDeviceClass;
  }
  const usb_config_desc_t* config = nullptr;
  if (usb_host_get_active_config_descriptor(device, &config) == ESP_OK && config != nullptr) {
    // the first interface descriptor (type 4) of the configuration
    const std::uint8_t* bytes = reinterpret_cast<const std::uint8_t*>(config);
    for (std::size_t at = 0; at + 9 <= config->wTotalLength && bytes[at] != 0; at += bytes[at]) {
      if (bytes[at + 1] != 0x04) continue;
      info.interface_class = bytes[at + 5];
      info.interface_subclass = bytes[at + 6];
      info.interface_protocol = bytes[at + 7];
      break;
    }
  }
  g_seen = device;
  ESP_LOGW(kTag, "a device was plugged in: %04x:%04x, class %02x, interface class %02x", info.vid, info.pid, info.device_class, info.interface_class);
  std::lock_guard<std::mutex> guard(g_lock);
  g_link.seen(info);   // the HID side may already have taken it
}

void watch_task(void*) {
  usb_host_client_config_t config{};
  config.is_synchronous = false;
  config.max_num_event_msg = 5;
  config.async.client_event_callback = client_event;
  if (usb_host_client_register(&config, &g_client) != ESP_OK) { vTaskDelete(nullptr); return; }
  for (;;) {
    usb_host_client_handle_events(g_client, pdMS_TO_TICKS(500));
    tell_guard_changes();
    if (g_gone) {
      g_gone = false;
      if (g_seen != nullptr) { usb_host_device_close(g_client, g_seen); g_seen = nullptr; }
      std::lock_guard<std::mutex> guard(g_lock);
      if (g_handle == nullptr) g_link.disconnected();
    }
    if (g_new_address != 0) {
      const std::uint8_t address = g_new_address;
      g_new_address = 0;
      look_at(address);
    }
  }
}

// ---- the HID side ------------------------------------------------------------------------------------------------------------

void interface_event(hid_host_device_handle_t device, const hid_host_interface_event_t event, void*) {
  if (event == HID_HOST_INTERFACE_EVENT_INPUT_REPORT) {
    std::uint8_t data[64];
    std::size_t length = 0;
    if (hid_host_device_get_raw_input_report_data(device, data, sizeof data, &length) != ESP_OK) return;
    std::lock_guard<std::mutex> guard(g_lock);
    if (device == g_handle) g_link.on_report(data, length);
  } else if (event == HID_HOST_INTERFACE_EVENT_DISCONNECTED) {
    ESP_LOGW(kTag, "the device was unplugged");
    {
      std::lock_guard<std::mutex> guard(g_lock);
      if (device == g_handle) { g_handle = nullptr; g_link.disconnected(); }
    }
    // A write waits, holding g_send_lock, for the end of its SET_REPORT, and this very task is the one that delivers that end: waiting here for the lock would stop both until the time limit
    // of the control transfer. When a write is under way the close is left to it.
    if (g_send_lock.try_lock()) { hid_host_device_close(device); close_pending(); g_send_lock.unlock(); }
    else g_close_later.store(device);
  } else if (event == HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR) {
    std::lock_guard<std::mutex> guard(g_lock);
    g_link.on_receive_error();
  }
}

void driver_event(hid_host_device_handle_t device, const hid_host_driver_event_t event, void*) {
  if (event != HID_HOST_DRIVER_EVENT_CONNECTED) return;
  hid_host_dev_params_t params{};
  if (hid_host_device_get_params(device, &params) != ESP_OK) return;
  {
    std::lock_guard<std::mutex> guard(g_lock);
    if (g_handle != nullptr) return;   // the first HID interface only
  }
  hid_host_device_config_t config{};
  config.callback = interface_event;
  if (hid_host_device_open(device, &config) != ESP_OK) { ESP_LOGW(kTag, "the HID device could not be opened"); return; }
  hid_host_dev_info_t about{};
  const bool known = hid_host_get_device_info(device, &about) == ESP_OK;
  std::uint16_t want_vid = 0, want_pid = 0;
  { std::lock_guard<std::mutex> guard(g_lock); want_vid = g_want_vid; want_pid = g_want_pid; }
  if (known && !usbhid::wanted(want_vid, want_pid, about.VID, about.PID)) {
    ESP_LOGW(kTag, "HID device %04x:%04x is not the one set (%04x:%04x)", about.VID, about.PID, want_vid, want_pid);
    hid_host_device_close(device);
    return;
  }
  if (hid_host_device_start(device) != ESP_OK) { ESP_LOGW(kTag, "the HID device could not be started"); hid_host_device_close(device); return; }
  std::lock_guard<std::mutex> guard(g_lock);
  usbhid::DeviceInfo info = g_link.info();
  info.present = true;
  info.hid = true;
  if (known) { info.vid = about.VID; info.pid = about.PID; }
  info.interface_class = 0x03;
  info.interface_subclass = params.sub_class;
  info.interface_protocol = params.proto;
  g_handle = device;
  g_link.connected(info);
  ESP_LOGW(kTag, "HID device %04x:%04x taken", info.vid, info.pid);
}

bool start_host() {
  if (g_started) return !g_failed;
  g_started = true;
  ESP_LOGW(kTag, "the native USB becomes a host now: no console and no flashing on that socket until the setting is turned off");
  g_failed = true;
  g_previous_log = esp_log_set_vprintf(&log_filter);
  if (xTaskCreate(library_task, "usb-lib", 4096, xTaskGetCurrentTaskHandle(), 10, nullptr) != pdPASS) return false;
  std::uint32_t said = 0;
  if (xTaskNotifyWait(0, UINT32_MAX, &said, pdMS_TO_TICKS(2000)) != pdTRUE || said != 1) return false;
  if (xTaskCreate(watch_task, "usb-watch", 4096, nullptr, 5, nullptr) != pdPASS) return false;
  hid_host_driver_config_t driver{};
  driver.create_background_task = true;
  driver.task_priority = 6;
  driver.stack_size = 4096;
  driver.core_id = tskNO_AFFINITY;
  driver.callback = driver_event;
  if (hid_host_install(&driver) != ESP_OK) return false;
  const esp_err_t acm = cdc_acm_host_install(nullptr);
  if (acm != ESP_OK) ESP_LOGW(kTag, "the driver of serial converters did not start (%s): only HID inverters are read", esp_err_to_name(acm));
  else xTaskCreate(serial_task, "usb-serial", 4096, nullptr, 4, nullptr);
  g_failed = false;
  return true;
}

// ---- the serial-converter side: an inverter whose USB is a CP210x, CH34x or FTDI chip inside --------------------------------------------------------

// What came from the converter, waiting to be read; bounded, the oldest is dropped.
constexpr std::size_t kSerialFifo = 2048;
std::mutex g_serial_lock;                  // guards the FIFO and the counters
std::deque<std::uint8_t> g_serial_fifo;
std::uint32_t g_serial_dropped = 0;
CdcAcmDevice* g_serial = nullptr;  // guarded by g_send_lock: a request is not sent while the device is closed
std::atomic<bool> g_serial_gone{false};   // set by the driver's task
int g_serial_baud = 9600;                   // what the port asks (the settings of the port); the line is set to it when the device is taken and whenever the port says
std::string g_serial_id;

bool serial_data(const std::uint8_t* data, std::size_t length, void*) {
  std::lock_guard<std::mutex> guard(g_serial_lock);
  for (std::size_t i = 0; i < length; ++i) {
    if (g_serial_fifo.size() >= kSerialFifo) { g_serial_fifo.pop_front(); ++g_serial_dropped; }
    g_serial_fifo.push_back(data[i]);
  }
  return true;
}

void serial_event(const cdc_acm_host_dev_event_data_t* event, void*) {
  if (event->type == CDC_ACM_HOST_DEVICE_DISCONNECTED) g_serial_gone = true;
}

bool serial_set_baud(int baud) {
  std::lock_guard<std::mutex> sending(g_send_lock);
  if (g_serial == nullptr) return true;   // taken later, with the speed said by then
  cdc_acm_line_coding_t coding{};
  coding.dwDTERate = static_cast<std::uint32_t>(baud);
  coding.bCharFormat = 0;   // one stop bit
  coding.bParityType = 0;   // no parity
  coding.bDataBits = 8;
  return g_serial->line_coding_set(&coding) == ESP_OK;
}

// Looks, now and then, for a serial converter on the socket; takes it with the speed of the port and drops it when it is unplugged.
void serial_task(void*) {
  esp_usb::VCP::register_driver<esp_usb::FT23x>();
  esp_usb::VCP::register_driver<esp_usb::CP210x>();
  esp_usb::VCP::register_driver<esp_usb::CH34x>();
  for (;;) {
    bool open_now = false;
    { std::lock_guard<std::mutex> sending(g_send_lock); open_now = g_serial != nullptr; }
    if (open_now) {
      if (g_serial_gone) {
        std::lock_guard<std::mutex> sending(g_send_lock);
        delete g_serial;
        g_serial = nullptr;
        g_serial_gone = false;
        { std::lock_guard<std::mutex> guard(g_serial_lock); g_serial_fifo.clear(); g_serial_id.clear(); }
        ESP_LOGW(kTag, "the serial converter was unplugged");
      }
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }
    bool hid_taken = false;
    { std::lock_guard<std::mutex> guard(g_lock); hid_taken = g_handle != nullptr; }
    if (hid_taken) {   // an inverter is already read as HID: there is no converter to look for
      vTaskDelay(pdMS_TO_TICKS(1500));
      continue;
    }
    cdc_acm_host_device_config_t config{};
    config.connection_timeout_ms = 500;
    config.out_buffer_size = 64;
    config.in_buffer_size = 0;   // the FTDI driver takes no receive buffer of its own and writes a warning on every look when one is asked
    config.event_cb = serial_event;
    config.data_cb = serial_data;
    config.user_arg = nullptr;
    g_serial_gone = false;   // before the open: an unplug told while it runs must not be forgotten
    CdcAcmDevice* device = esp_usb::VCP::open(&config);
    if (device != nullptr) {
      cdc_acm_line_coding_t coding{};
      coding.dwDTERate = static_cast<std::uint32_t>(g_serial_baud);
      coding.bCharFormat = 0;
      coding.bParityType = 0;
      coding.bDataBits = 8;
      if (device->line_coding_set(&coding) != ESP_OK) ESP_LOGW(kTag, "the speed of the serial converter could not be set");
      { std::lock_guard<std::mutex> guard(g_serial_lock); g_serial_fifo.clear(); g_serial_id = "serial converter"; }
      std::lock_guard<std::mutex> sending(g_send_lock);
      g_serial = device;
      ESP_LOGW(kTag, "a serial converter was taken at %d baud", g_serial_baud);
    }
    vTaskDelay(pdMS_TO_TICKS(1500));
  }
}

bool serial_open() { std::lock_guard<std::mutex> sending(g_send_lock); return g_serial != nullptr; }

class UsbPort : public ports::Port {
 public:
  std::size_t read(std::uint8_t* out, std::size_t capacity, unsigned wait_ms) override {
    for (unsigned waited = 0;; waited += 10) {
      {
        std::lock_guard<std::mutex> guard(g_serial_lock);
        if (!g_serial_fifo.empty()) {
          std::size_t n = 0;
          while (n < capacity && !g_serial_fifo.empty()) { out[n++] = g_serial_fifo.front(); g_serial_fifo.pop_front(); }
          return n;
        }
      }
      {
        std::lock_guard<std::mutex> guard(g_lock);
        if (g_link.waiting() > 0) return g_link.read(out, capacity);
      }
      if (waited >= wait_ms) return 0;
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
  bool write(const std::uint8_t* data, std::size_t length) override {
    std::lock_guard<std::mutex> sending(g_send_lock);
    close_pending();
    if (g_serial != nullptr) {
      { std::lock_guard<std::mutex> guard(g_serial_lock); g_serial_fifo.clear(); }   // a late answer to an earlier question is not the answer to this one
      return g_serial->tx_blocking(const_cast<std::uint8_t*>(data), length, 1000) == ESP_OK;   // a serial converter: the bytes go as they are
    }
    hid_host_device_handle_t device = nullptr;
    usbhid::Link cut;   // the reports are made outside the lock: a SET_REPORT waits for the device, and the input reports need the lock meanwhile
    {
      std::lock_guard<std::mutex> guard(g_lock);
      device = g_handle;
      if (device == nullptr) return false;
      g_link.discard();
      cut.connected(g_link.info());
    }
    const bool sent = cut.transmit(data, length, [device](const std::uint8_t* report, std::size_t size) {
      std::uint8_t copy[usbhid::kReportSize];
      std::copy(report, report + size, copy);
      return hid_class_request_set_report(device, HID_REPORT_TYPE_OUTPUT, 0, copy, size) == ESP_OK;
    });
    close_pending();   // the device was unplugged during the write: it is closed now that nothing waits for it
    std::lock_guard<std::mutex> guard(g_lock);
    g_link.counters.reports_out += cut.counters.reports_out;
    g_link.counters.bytes_out += cut.counters.bytes_out;
    g_link.counters.send_failures += cut.counters.send_failures;
    return sent;
  }
  bool soft() const override { return false; }
  std::uint32_t overruns() const override { std::lock_guard<std::mutex> guard(g_lock); std::lock_guard<std::mutex> serial(g_serial_lock); return g_link.counters.dropped + g_serial_dropped; }
  bool set_line(int baud, bool) override {   // the speed of a serial converter (a HID inverter has none)
    if (baud <= 0) return true;
    g_serial_baud = baud;
    return serial_set_baud(baud);
  }
  std::uint32_t framing_errors() const override { return 0; }
  void discard() override {
    { std::lock_guard<std::mutex> guard(g_lock); g_link.discard(); }
    std::lock_guard<std::mutex> serial(g_serial_lock);
    g_serial_fifo.clear();
  }
};

}  // namespace

void set_limits(const usbguard::Limits& limits) { std::lock_guard<std::mutex> guard(g_guard_lock); g_guard.configure(limits); }
const char* waiting_error() {
  bool failing = false;
  { std::lock_guard<std::mutex> guard(g_guard_lock); failing = g_guard.unreadable(now_ms()); }
  std::lock_guard<std::mutex> guard(g_lock);
  return usbhid::waiting_reason(g_link.info(), g_want_vid, g_want_pid, failing);
}

std::unique_ptr<ports::Port> open(std::uint16_t vid, std::uint16_t pid, std::string& error) {
  { std::lock_guard<std::mutex> guard(g_lock); g_want_vid = vid; g_want_pid = pid; }
  if (!start_host()) { error = "driver"; return nullptr; }
  return std::make_unique<UsbPort>();
}

bool connected() { { std::lock_guard<std::mutex> guard(g_lock); if (g_link.ready()) return true; } return serial_open(); }
std::string device_id() {
  const bool serial = serial_open();
  std::string id;
  { std::lock_guard<std::mutex> guard(g_lock); id = serial ? g_link.id_text() : g_link.shown_text(); }   // whatever is plugged in, HID or not
  if (!serial) return id;
  return id.empty() ? std::string("serial converter") : id + " (serial)";
}
std::string diagnosis() {
  std::string text;
  { std::lock_guard<std::mutex> guard(g_lock); text = g_link.diagnosis(); }
  char line[96];
  {
    std::lock_guard<std::mutex> guard(g_guard_lock);
    std::snprintf(line, sizeof line, "USB enumeration errors=%u hidden=%u unreadable=%s\n", static_cast<unsigned>(g_guard.errors()), static_cast<unsigned>(g_guard.hidden()), g_guard.unreadable(now_ms()) ? "yes" : "no");
  }
  return text + line;
}

}  // namespace armor::usbhost

#endif
