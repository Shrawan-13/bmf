#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace bmf {

struct DevStatus {
  bool connected = false;
  std::string state = "disconnected";  // disconnected|connecting|connected|error
  std::string url;
  std::string error;
  int server_version = 0;
  int active_version = 0;
  int files = 0;
};

// Background dev-server synchronization.
//
// Keeps a persistent long-poll connection to `bmf dev`
// (GET /api/manifest?since=<v>&wait=25). The server holds the request open
// until files change, so an idle connection costs one request per 25s and a
// save on the PC reloads on the device within ~100ms. Any failure backs off
// exponentially and retries forever; nothing here ever blocks the render
// thread (all HTTP happens on this thread, with socket timeouts).
//
// Downloaded files are SHA-256 verified and atomically renamed into
// <storage_dir>/active. The reload callback is invoked on this thread and
// must be trivially thread-safe (the Host uses it to set an atomic flag).
class DevClient {
 public:
  using ReloadCallback = std::function<void(int version)>;

  // storage_dir: writable directory (Android: filesDir + "/bmf_dev").
  DevClient(std::string storage_dir, ReloadCallback on_reload);
  ~DevClient();

  DevClient(const DevClient&) = delete;
  DevClient& operator=(const DevClient&) = delete;

  void Start();
  void Stop();

  // Thread-safe. Empty url disconnects. Changing the URL resets the known
  // version/hash state so the new server is synced from scratch.
  void SetUrl(std::string url);
  std::string Url() const;
  DevStatus Status() const;

  // Deletes the downloaded file tree and resets sync state. Call after
  // SetUrl("") (or from any thread; guarded by state_mutex_).
  void ClearCache();

  std::string ActiveDir() const;
  bool HasActiveFiles() const;

 private:
  void Loop();
  // One long-poll round. Returns true when the server answered (changed or
  // timed out with no changes). On change, downloads + verifies + swaps
  // files and fires the reload callback. False => backoff and retry.
  bool PollOnce(const std::string& base_url);
  bool DownloadFile(const std::string& base_url, const std::string& rel,
                    const std::string& expected_sha256, long expected_size);
  void Wake();

  std::string storage_dir_;
  ReloadCallback on_reload_;

  mutable std::mutex mutex_;
  std::condition_variable cv_;
  std::string url_;
  bool stop_ = false;
  bool wake_ = false;
  DevStatus status_;

  // Sync state guarded by its own mutex so ClearCache() can reset it while
  // the poll thread is blocked in HTTP.
  mutable std::mutex state_mutex_;
  std::unordered_map<std::string, std::string> hashes_;
  int known_version_ = 0;
  // Poll-thread only: set after any failed round. Forces a full manifest
  // walk on the next successful response even if the server version number
  // collides with known_version_ (e.g. the dev server was restarted and its
  // counter climbed back to the same value while we were disconnected).
  bool needs_resync_ = false;

  std::thread thread_;
  std::atomic<bool> started_{false};
};

}  // namespace bmf
