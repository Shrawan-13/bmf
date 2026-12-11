#include "dev_client.hpp"

#include "net.hpp"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <set>

namespace fs = std::filesystem;

namespace bmf {
namespace {

// ---------------------------------------------------------------------------
// Minimal SHA-256 (FIPS 180-4) for verifying dev-server downloads.
// ---------------------------------------------------------------------------
class Sha256 {
 public:
  Sha256() { Reset(); }

  void Update(const unsigned char* data, size_t len) {
    total_bits_ += static_cast<uint64_t>(len) * 8;
    while (len > 0) {
      const size_t take = std::min(len, sizeof(block_) - block_len_);
      std::memcpy(block_ + block_len_, data, take);
      block_len_ += take;
      data += take;
      len -= take;
      if (block_len_ == sizeof(block_)) {
        Transform(block_);
        block_len_ = 0;
      }
    }
  }

  std::string HexDigest() {
    const uint64_t bit_len = total_bits_;
    const unsigned char pad = 0x80;
    Update(&pad, 1);
    const unsigned char zero = 0;
    while (block_len_ != 56) Update(&zero, 1);
    unsigned char len_bytes[8];
    for (int i = 0; i < 8; ++i)
      len_bytes[i] = static_cast<unsigned char>((bit_len >> (56 - 8 * i)) & 0xff);
    // Feed length without disturbing total_bits_ accounting visually: append
    // manually into the block.
    std::memcpy(block_ + block_len_, len_bytes, 8);
    Transform(block_);
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (uint32_t h : state_) {
      for (int i = 28; i >= 0; i -= 4) out.push_back(hex[(h >> i) & 0xf]);
    }
    return out;
  }

 private:
  void Reset() {
    state_ = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
              0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    block_len_ = 0;
    total_bits_ = 0;
  }

  static uint32_t RotR(uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); }

  void Transform(const unsigned char* block) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
        0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
        0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
        0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
        0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
        0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
        0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
        0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
      w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
             (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
             (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
             static_cast<uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
      const uint32_t s0 = RotR(w[i - 15], 7) ^ RotR(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = RotR(w[i - 2], 17) ^ RotR(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
    uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
    for (int i = 0; i < 64; ++i) {
      const uint32_t s1 = RotR(e, 6) ^ RotR(e, 11) ^ RotR(e, 25);
      const uint32_t ch = (e & f) ^ (~e & g);
      const uint32_t t1 = h + s1 + ch + k[i] + w[i];
      const uint32_t s0 = RotR(a, 2) ^ RotR(a, 13) ^ RotR(a, 22);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t t2 = s0 + maj;
      h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
    state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
  }

  std::array<uint32_t, 8> state_{};
  unsigned char block_[64]{};
  size_t block_len_ = 0;
  uint64_t total_bits_ = 0;
};

std::string Sha256Hex(const std::string& data) {
  Sha256 h;
  h.Update(reinterpret_cast<const unsigned char*>(data.data()), data.size());
  return h.HexDigest();
}

// Framework shell files are shipped inside the binary/APK and must never be
// overwritten by project files arriving from the dev server.
bool IsShellPath(const std::string& rel) {
  static const std::set<std::string> shell_files = {
      "shell.lua", "launcher.rml", "launcher.rcss", "debug.rml", "debug.rcss"};
  return shell_files.count(rel) != 0;
}

bool IsSafeRelativePath(const std::string& rel) {
  if (rel.empty() || rel[0] == '/' || rel[0] == '\\') return false;
  if (rel.find("..") != std::string::npos) return false;
  if (rel.find('\\') != std::string::npos) return false;
  return true;
}

std::vector<std::string> SplitLines(const std::string& text) {
  std::vector<std::string> lines;
  size_t start = 0;
  while (start < text.size()) {
    const size_t end = text.find('\n', start);
    std::string line =
        text.substr(start, end == std::string::npos ? std::string::npos
                                                    : end - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    lines.push_back(std::move(line));
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return lines;
}

std::string NormalizeUrl(std::string url) {
  while (!url.empty() &&
         (url.back() == '\n' || url.back() == '\r' || url.back() == ' '))
    url.pop_back();
  size_t begin = 0;
  while (begin < url.size() && url[begin] == ' ') ++begin;
  if (begin > 0) url.erase(0, begin);
  if (!url.empty() && url.back() != '/') url += '/';
  return url;
}

struct ManifestFile {
  std::string path;
  std::string hash;
  long size = -1;
};

}  // namespace

DevClient::DevClient(std::string storage_dir, ReloadCallback on_reload)
    : storage_dir_(std::move(storage_dir)), on_reload_(std::move(on_reload)) {
  std::error_code ec;
  fs::create_directories(ActiveDir(), ec);
}

DevClient::~DevClient() { Stop(); }

std::string DevClient::ActiveDir() const { return storage_dir_ + "/active"; }

bool DevClient::HasActiveFiles() const {
  std::error_code ec;
  return fs::exists(fs::path(ActiveDir()) / "app.lua", ec);
}

void DevClient::Start() {
  if (started_.exchange(true)) return;
  thread_ = std::thread([this] { Loop(); });
}

void DevClient::Stop() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
  started_.store(false);
}

void DevClient::Wake() { cv_.notify_all(); }

void DevClient::SetUrl(std::string url) {
  url = NormalizeUrl(std::move(url));
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (url_ == url) {
      wake_ = true;
      cv_.notify_all();
      return;
    }
    url_ = url;
    wake_ = true;
    status_.connected = false;
    status_.state = url.empty() ? "disconnected" : "connecting";
    status_.error.clear();
    status_.url = url;
  }
  {
    // New server (or disconnect): forget the old version so the next poll
    // downloads everything afresh.
    std::lock_guard<std::mutex> lock(state_mutex_);
    hashes_.clear();
    known_version_ = 0;
  }
  cv_.notify_all();
}

std::string DevClient::Url() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return url_;
}

DevStatus DevClient::Status() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return status_;
}

void DevClient::ClearCache() {
  {
    std::lock_guard<std::mutex> lock(state_mutex_);
    hashes_.clear();
    known_version_ = 0;
  }
  std::error_code ec;
  fs::remove_all(ActiveDir(), ec);
  fs::create_directories(ActiveDir(), ec);
  std::lock_guard<std::mutex> lock(mutex_);
  status_.active_version = 0;
  status_.files = 0;
  status_.server_version = 0;
}

bool DevClient::DownloadFile(const std::string& base_url,
                             const std::string& rel,
                             const std::string& expected_sha256,
                             long expected_size) {
  std::string body;
  if (!HttpGet(base_url + "api/file/" + rel, body, 8000)) return false;
  if (expected_size >= 0 && static_cast<long>(body.size()) != expected_size)
    return false;
  if (Sha256Hex(body) != expected_sha256) {
    SDL_Log("[bmf-dev] hash mismatch for %s", rel.c_str());
    return false;
  }

  const fs::path target = fs::path(ActiveDir()) / rel;
  const fs::path tmp = fs::path(ActiveDir()) / (rel + ".tmp");
  std::error_code ec;
  fs::create_directories(target.parent_path(), ec);
  FILE* file = std::fopen(tmp.string().c_str(), "wb");
  if (!file) return false;
  const size_t written = std::fwrite(body.data(), 1, body.size(), file);
  const bool flushed = std::fflush(file) == 0;
  std::fclose(file);
  if (!flushed || written != body.size()) {
    fs::remove(tmp, ec);
    return false;
  }
  // Atomic on the same filesystem: a half-written file can never be loaded.
  fs::rename(tmp, target, ec);
  if (ec) {
    fs::remove(target, ec);
    fs::rename(tmp, target, ec);
    if (ec) return false;
  }
  return true;
}

bool DevClient::PollOnce(const std::string& base_url) {
  int since = 0;
  {
    std::lock_guard<std::mutex> lock(state_mutex_);
    since = known_version_;
  }
  const std::string url = base_url + "api/manifest?since=" +
                          std::to_string(since) + "&wait=25";
  std::string manifest;
  // The server may hold this request open for up to 25s (long-poll).
  if (!HttpGet(url, manifest, 35000)) {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.connected = false;
    status_.state = "error";
    status_.error = "cannot reach dev server at " + base_url;
    return false;
  }

  int version = 0;
  std::vector<ManifestFile> files;
  for (const std::string& line : SplitLines(manifest)) {
    if (line.compare(0, 8, "VERSION ") == 0) {
      version = std::atoi(line.c_str() + 8);
      continue;
    }
    if (line.compare(0, 5, "FILE ") != 0) continue;
    ManifestFile entry;
    const std::string rest = line.substr(5);
    const size_t first = rest.find(' ');
    if (first == std::string::npos) continue;
    entry.path = rest.substr(0, first);
    const size_t second = rest.find(' ', first + 1);
    entry.hash = rest.substr(first + 1, second == std::string::npos
                                            ? std::string::npos
                                            : second - first - 1);
    if (second != std::string::npos)
      entry.size = std::strtol(rest.c_str() + second + 1, nullptr, 10);
    if (!entry.path.empty() && !entry.hash.empty()) files.push_back(entry);
  }
  if (version == 0) {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.connected = false;
    status_.state = "error";
    status_.error = "bad manifest from dev server";
    return false;
  }

  {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.connected = true;
    status_.state = "connected";
    status_.error.clear();
    status_.server_version = version;
  }

  int known = 0;
  {
    std::lock_guard<std::mutex> lock(state_mutex_);
    known = known_version_;
  }
  if (version == known && !needs_resync_)
    return true;  // long-poll timeout, nothing changed

  // Download every changed file before signaling a reload. On any failure we
  // keep the old version active and retry the whole version next round.
  std::unordered_map<std::string, std::string> new_hashes;
  std::set<std::string> wanted;
  for (const ManifestFile& entry : files) {
    if (IsShellPath(entry.path)) continue;
    if (!IsSafeRelativePath(entry.path)) continue;
    wanted.insert(entry.path);
    std::string current;
    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      const auto it = hashes_.find(entry.path);
      if (it != hashes_.end()) current = it->second;
    }
    if (current == entry.hash &&
        fs::exists(fs::path(ActiveDir()) / entry.path)) {
      new_hashes[entry.path] = entry.hash;
      continue;
    }
    if (!DownloadFile(base_url, entry.path, entry.hash, entry.size)) {
      std::lock_guard<std::mutex> lock(mutex_);
      status_.state = "error";
      status_.error = "failed to download " + entry.path;
      return false;
    }
    new_hashes[entry.path] = entry.hash;
  }

  // Remove files the server no longer lists (mirror semantics).
  {
    std::error_code ec;
    for (auto& item : fs::recursive_directory_iterator(ActiveDir(), ec)) {
      if (!item.is_regular_file()) continue;
      std::string rel = fs::relative(item.path(), ActiveDir(), ec).string();
      if (ec || wanted.count(rel) == 0) fs::remove(item.path(), ec);
    }
  }

  {
    std::lock_guard<std::mutex> lock(state_mutex_);
    hashes_ = std::move(new_hashes);
    known_version_ = version;
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.active_version = version;
    status_.files = static_cast<int>(wanted.size());
    status_.state = "connected";
  }
  needs_resync_ = false;
  SDL_Log("[bmf-dev] synced version %d (%zu files) from %s", version,
          wanted.size(), base_url.c_str());
  if (on_reload_) on_reload_(version);
  return true;
}

void DevClient::Loop() {
  int backoff_ms = 500;
  for (;;) {
    std::string url;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      cv_.wait(lock, [this] { return stop_ || wake_ || !url_.empty(); });
      if (stop_) return;
      wake_ = false;
      url = url_;
      if (url.empty()) {
        status_.state = "disconnected";
        status_.connected = false;
        continue;
      }
      status_.state = status_.connected ? "connected" : "connecting";
    }

    if (PollOnce(url)) {
      backoff_ms = 500;
      // Long-poll already blocked server-side; loop immediately to re-arm it.
      continue;
    }
    needs_resync_ = true;

    // Failure: exponential backoff, interruptible by SetUrl/Stop via cv_.
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait_for(lock, std::chrono::milliseconds(backoff_ms),
                 [this] { return stop_ || wake_; });
    if (stop_) return;
    wake_ = false;
    backoff_ms = std::min(backoff_ms * 2, 5000);
  }
}

}  // namespace bmf
