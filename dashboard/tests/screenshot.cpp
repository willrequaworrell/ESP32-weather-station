#include "screenshot.h"
#include <cassert>
#include <iostream>
#include <string>

struct SerialStub {
  std::string input, output;
  int room = 127;
  int availableForWrite() const { return room; }
  int read() {
    if (input.empty()) return -1;
    int value = input.front();
    input.erase(0, 1);
    return value;
  }
  void write(const uint8_t* data, size_t size) {
    assert(size <= static_cast<size_t>(room));
    output.append(reinterpret_cast<const char*>(data), size);
  }
};

int main() {
  coastal::Screenshot capture;
  SerialStub port;
  coastal::Bitmap pixels{};
  port.room = 0;
  port.input = "PNG 12345678\n";
  capture.poll(port, 0);
  capture.displayed(pixels);
  port.room = 127;
  capture.poll(port, 10);
  assert(port.output == "@12345678 unavailable\n");
  port.output.clear();
  port.input = "PNG 12345678\n";
  capture.poll(port, 20);
  capture.block();
  port.output.clear();
  capture.poll(port, 30);
  assert(port.output.empty());
  port.input = "PNG 12345678\n";
  capture.poll(port, 40);
  assert(port.output == "@12345678 unavailable\n");
  port.output.clear();
  capture.displayed(pixels);
  port.room = 0;
  port.input = "PNG 12345678\n";
  capture.poll(port, 50);
  port.room = 127;
  capture.poll(port, 12050);
  assert(port.output.empty());
  pixels.front() = 0x80;
  pixels.back() = 1;
  capture.displayed(pixels);
  pixels.fill(0xff);
  std::getline(std::cin, port.input);
  port.input += '\n';
  capture.poll(port, 0);
  assert(!port.output.empty() && port.output.size() <= 127);
  capture.displayed(pixels);
  for (unsigned tick = 1; tick < 1200; ++tick) capture.poll(port, tick * 10);
  std::cout << port.output;
}
