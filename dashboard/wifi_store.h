#pragma once
#include "wifi_setup.h"

namespace coastal {
class WifiStore {
public:
  Credentials load() const;
  bool save(const Credentials& value) const;
};
}
