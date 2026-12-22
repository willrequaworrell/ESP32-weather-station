#pragma once
#include "render.h"
#include <cstdio>
#include <cstring>
#include <mutex>

namespace coastal {
class Screenshot {
  std::mutex lock;
  Bitmap latest, frozen;
  bool ready = false, sending = false, denied = false;
  char command[13], tag[9]{};
  size_t used = 0, offset = 0;
  uint32_t started = 0, crc = 0;

  void receive(int byte, uint32_t now) {
    if (byte != '\n') {
      if (used < sizeof command) command[used++] = byte;
      return;
    }
    const size_t length = used;
    used = 0;
    if (sending || length != 12 || memcmp(command, "PNG ", 4)) return;
    for (int index = 4; index < 12; ++index) {
      const char digit = command[index];
      if (!(digit >= '0' && digit <= '9') && !(digit >= 'a' && digit <= 'f')) return;
    }
    memcpy(tag, command + 4, 8);
    denied = !ready;
    if (!denied) frozen = latest;
    started = now;
    crc = 0xffffffff;
    offset = 0;
    sending = true;
  }

public:
  void displayed(const Bitmap& bitmap) {
    std::lock_guard<std::mutex> guard(lock);
    latest = bitmap;
    ready = true;
  }

  void block() {
    std::lock_guard<std::mutex> guard(lock);
    ready = sending = false;
  }

  template<class Port> void poll(Port& port, uint32_t now) {
    char line[120];
    int length;
    {
      std::lock_guard<std::mutex> guard(lock);
      if (now - started >= 12000) sending = false;
      for (int count = 0; count < 32; ++count) {
        const int byte = port.read();
        if (byte < 0) break;
        receive(byte, now);
      }
      if (!sending || port.availableForWrite() < 120) return;
      if (denied) {
        length = snprintf(line, sizeof line, "@%s unavailable\n", tag);
        sending = false;
      } else if (offset == frozen.size()) {
        length = snprintf(line, sizeof line, "@%s end %08x\n", tag, unsigned(~crc));
        sending = false;
      } else {
        length = snprintf(line, sizeof line, "@%s %05u ", tag, unsigned(offset));
        const char hex[] = "0123456789abcdef";
        for (int count = 0; count < 48 && offset < frozen.size(); ++count) {
          const uint8_t value = frozen[offset++];
          line[length++] = hex[value >> 4];
          line[length++] = hex[value & 15];
          crc ^= value;
          for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320U : 0);
        }
        line[length++] = '\n';
      }
    }
    port.write(reinterpret_cast<const uint8_t*>(line), length);
  }
};
}
