#pragma once

#include <string>

namespace bmf {

// Blocking HTTP/1.1 GET with socket timeouts. `timeout_ms` bounds both the
// connect and each read, so a dead dev server can never hang the caller.
// Used only by the dev client (background thread).
bool HttpGet(const std::string& url, std::string& out_body, int timeout_ms = 5000);

// Writes a hot-reloaded file into app-private storage (or .bmf-dev on desktop).
// Kept for compatibility; the DevClient writes files itself atomically.
bool WriteDevFile(const std::string& relative_path, const std::string& data);

}  // namespace bmf
