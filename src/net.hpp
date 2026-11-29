#pragma once

#include <string>

namespace bmf {

// Minimal blocking HTTP/1.1 GET. Used only by the dev server client.
bool HttpGet(const std::string& url, std::string& out_body);

// Writes a hot-reloaded file into app-private storage (or .bmf-dev on desktop).
bool WriteDevFile(const std::string& relative_path, const std::string& data);

}  // namespace bmf
