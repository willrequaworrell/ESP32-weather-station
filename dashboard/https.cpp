#include "https.h"
#include "recovery.h"
#include <Arduino.h>
#include <esp_tls.h>
#include <http_parser.h>
#include <mbedtls/ssl.h>
#include <cstring>
#include <memory>

namespace coastal {
namespace {
constexpr std::size_t ProtocolOverheadBytes = 8192;

struct Io {
  uint32_t now() const { return millis(); }
  void wait() const { delay(10); }
};

struct Response {
  std::string body;
  std::size_t limit;
  bool headers = false;
  bool complete = false;
  explicit Response(std::size_t limit) : limit(limit) {}
};

bool wouldBlock(int result) {
  return result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE;
}
}

static bool receiveHttps(const char* url, const char* host, const char* roots, std::size_t limit, std::string& body) {
  const auto prefix = std::string("https://") + host;
  if (strncmp(url, prefix.c_str(), prefix.size()) || url[prefix.size()] != '/') return false;
  const auto request = std::string("GET ") + (url + prefix.size()) + " HTTP/1.1\r\nHost: " + host +
                       "\r\nConnection: close\r\n\r\n";
  esp_tls_cfg_t config{};
  config.cacert_buf = reinterpret_cast<const unsigned char*>(roots);
  config.cacert_bytes = strlen(roots) + 1;
  config.non_block = true;
  config.timeout_ms = 1000;
  std::unique_ptr<esp_tls_t, decltype(&esp_tls_conn_destroy)> tls(esp_tls_init(), esp_tls_conn_destroy);
  if (!tls) return false;

  Io io;
  auto connect = [&] {
    const auto result = esp_tls_conn_new_async(host, strlen(host), 443, &config, tls.get());
    return result > 0 ? Poll::Done : result < 0 ? Poll::Failed : Poll::Pending;
  };

  Response response(limit);
  http_parser parser{};
  http_parser_init(&parser, HTTP_RESPONSE);
  parser.data = &response;
  http_parser_settings settings{};
  settings.on_headers_complete = [](http_parser* parser) {
    static_cast<Response*>(parser->data)->headers = true;
    return 0;
  };
  settings.on_body = [](http_parser* parser, const char* data, std::size_t size) {
    if (parser->status_code != 200) return 0;
    auto& response = *static_cast<Response*>(parser->data);
    if (size > response.limit - response.body.size()) return 1;
    response.body.append(data, size);
    return 0;
  };
  settings.on_message_complete = [](http_parser* parser) {
    static_cast<Response*>(parser->data)->complete = true;
    http_parser_pause(parser, 1);
    return 0;
  };

  std::size_t sent = 0;
  std::size_t received = 0;
  auto read = [&] {
    char buffer[512];
    const int count = esp_tls_conn_read(tls.get(), buffer, sizeof buffer);
    if (wouldBlock(count)) return Poll::Pending;
    if (count < 0) return Poll::Failed;
    received += count;
    if (received > limit + ProtocolOverheadBytes) return Poll::Failed;
    http_parser_execute(&parser, &settings, buffer, count);
    if (response.complete) return Poll::Done;
    if (!count || HTTP_PARSER_ERRNO(&parser) != HPE_OK) return Poll::Failed;
    return Poll::Pending;
  };
  auto headers = [&] {
    if (sent < request.size()) {
      const int count = esp_tls_conn_write(tls.get(), request.data() + sent, request.size() - sent);
      if (wouldBlock(count)) return Poll::Pending;
      if (count <= 0) return Poll::Failed;
      sent += count;
      if (sent < request.size()) return Poll::Pending;
    }
    const auto result = read();
    if (result == Poll::Failed) return result;
    if (!response.headers) return Poll::Pending;
    if (parser.status_code == 200) return Poll::Done;
    Serial.printf("HTTPS rejected response (status %u)\n", unsigned(parser.status_code));
    return Poll::Failed;
  };

  if (!receiveWithinDeadlines(io, connect, headers, [&] {
    return response.complete ? Poll::Done : read();
  })) return false;
  if (response.body.empty()) return false;
  body.swap(response.body);
  return true;
}

bool httpsGet(const char* url, const char* host, const char* roots, std::size_t limit, std::string& body) {
  const bool received = receiveHttps(url, host, roots, limit, body);
  if (!received) Serial.println("HTTPS failed or incomplete");
  return received;
}
}
