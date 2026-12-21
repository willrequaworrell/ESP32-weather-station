#include "wifi_store.h"
#include <Preferences.h>

namespace coastal {
namespace {
constexpr char Namespace[] = "saved-wifi";
constexpr char Key[] = "network-v1";
constexpr size_t MaxRecordBytes = 97;
}

Credentials WifiStore::load() const {
  Preferences prefs;
  if (!prefs.begin(Namespace, true)) return {};
  const auto size = prefs.getBytesLength(Key);
  if (!size || size > MaxRecordBytes) return {};
  std::string bytes(size, '\0');
  if (prefs.getBytes(Key, &bytes[0], size) != size) return {};
  const auto split = bytes.find('\0');
  if (split == std::string::npos) return {};
  Credentials value{bytes.substr(0, split), bytes.substr(split + 1)};
  return value.valid() ? value : Credentials{};
}

bool WifiStore::save(const Credentials& value) const {
  if (!value.valid()) return false;
  const auto bytes = value.ssid + '\0' + value.password;
  Preferences prefs;
  return prefs.begin(Namespace, false) && prefs.putBytes(Key, bytes.data(), bytes.size()) == bytes.size();
}
}
