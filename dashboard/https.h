#pragma once
#include <string>

namespace coastal {
bool httpsGet(const char* url, const char* host, const char* roots, std::size_t limit, std::string& body);
}
