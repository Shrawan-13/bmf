#include "net.hpp"

#include <SDL3/SDL_iostream.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#else
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

namespace fs = std::filesystem;
namespace bmf {
namespace {

struct UrlParts {
  std::string host;
  std::string port;
  std::string path;
};

bool ParseUrl(const std::string& url, UrlParts& out) {
  const std::string prefix = "http://";
  if (url.compare(0, prefix.size(), prefix) != 0) return false;
  const size_t start = prefix.size();
  const size_t slash = url.find('/', start);
  std::string authority = url.substr(start, slash == std::string::npos
                                               ? std::string::npos
                                               : slash - start);
  out.path = slash == std::string::npos ? "/" : url.substr(slash);

  const size_t colon = authority.find_last_of(':');
  if (colon == std::string::npos) {
    out.host = authority;
    out.port = "80";
  } else {
    out.host = authority.substr(0, colon);
    out.port = authority.substr(colon + 1);
  }
  return !out.host.empty();
}

void SetTimeouts(int fd, int timeout_ms) {
#ifdef _WIN32
  DWORD tv = static_cast<DWORD>(timeout_ms);
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv),
             sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv),
             sizeof(tv));
#else
  timeval tv{};
  tv.tv_sec = timeout_ms / 1000;
  tv.tv_usec = (timeout_ms % 1000) * 1000;
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif
}

void CloseFd(int fd) {
#ifdef _WIN32
  closesocket(fd);
#else
  close(fd);
#endif
}

}  // namespace

bool HttpGet(const std::string& url, std::string& out_body, int timeout_ms) {
  UrlParts parts;
  if (!ParseUrl(url, parts)) return false;

#ifdef _WIN32
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
#endif

  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* result = nullptr;
  if (getaddrinfo(parts.host.c_str(), parts.port.c_str(), &hints, &result) != 0)
    return false;

  int fd = -1;
  for (addrinfo* rp = result; rp != nullptr; rp = rp->ai_next) {
    fd = static_cast<int>(socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol));
    if (fd < 0) continue;
    SetTimeouts(fd, timeout_ms);
    if (connect(fd, rp->ai_addr, static_cast<int>(rp->ai_addrlen)) == 0) break;
    CloseFd(fd);
    fd = -1;
  }
  freeaddrinfo(result);
  if (fd < 0) return false;

  const std::string request = "GET " + parts.path +
                              " HTTP/1.1\r\nHost: " + parts.host + ":" +
                              parts.port +
                              "\r\nConnection: close\r\nUser-Agent: bmf/0.1\r\n\r\n";
#ifdef _WIN32
  if (send(fd, request.data(), static_cast<int>(request.size()), 0) < 0) {
    closesocket(fd);
    return false;
  }
#else
  if (send(fd, request.data(), request.size(), 0) < 0) {
    close(fd);
    return false;
  }
#endif

  std::string response;
  char buffer[8192];
  for (;;) {
#ifdef _WIN32
    const int n = recv(fd, buffer, sizeof(buffer), 0);
#else
    const ssize_t n = recv(fd, buffer, sizeof(buffer), 0);
#endif
    if (n <= 0) break;
    response.append(buffer, static_cast<size_t>(n));
  }
  CloseFd(fd);

  const size_t header_end = response.find("\r\n\r\n");
  if (header_end == std::string::npos) return false;
  if (response.compare(0, 12, "HTTP/1.1 200") != 0 &&
      response.compare(0, 12, "HTTP/1.0 200") != 0)
    return false;

  std::string body = response.substr(header_end + 4);
  // Honor Content-Length when present (guards against truncated reads that
  // still look like a complete response).
  const std::string cl_key = "Content-Length:";
  const size_t cl_pos = response.find(cl_key);
  if (cl_pos != std::string::npos && cl_pos < header_end) {
    const size_t num_begin = cl_pos + cl_key.size();
    const size_t num_end = response.find("\r\n", num_begin);
    if (num_end != std::string::npos) {
      const long declared =
          std::strtol(response.substr(num_begin, num_end - num_begin).c_str(),
                      nullptr, 10);
      if (declared >= 0 && static_cast<size_t>(declared) != body.size())
        return false;
    }
  } else if (response.find("Transfer-Encoding: chunked") != std::string::npos) {
    // Decode chunked bodies (some HTTP servers use them; ours does not, but a
    // proxy on the path might).
    std::string decoded;
    size_t pos = 0;
    while (pos < body.size()) {
      const size_t line_end = body.find("\r\n", pos);
      if (line_end == std::string::npos) break;
      const long chunk =
          std::strtol(body.substr(pos, line_end - pos).c_str(), nullptr, 16);
      if (chunk <= 0) break;
      const size_t data_begin = line_end + 2;
      decoded.append(body, data_begin, static_cast<size_t>(chunk));
      pos = data_begin + static_cast<size_t>(chunk) + 2;
    }
    body = std::move(decoded);
  }
  out_body = std::move(body);
  return true;
}

bool WriteDevFile(const std::string& relative_path, const std::string& data) {
#ifdef BMF_ANDROID
  SDL_IOStream* io = SDL_IOFromFile(relative_path.c_str(), "wb");
  if (!io) return false;
  const size_t written = SDL_WriteIO(io, data.data(), data.size());
  SDL_CloseIO(io);
  return written == data.size();
#else
  const fs::path dir = ".bmf-dev";
  std::error_code ec;
  fs::create_directories(dir, ec);
  const fs::path full = dir / relative_path;
  fs::create_directories(full.parent_path(), ec);
  FILE* file = std::fopen(full.string().c_str(), "wb");
  if (!file) return false;
  const size_t written = std::fwrite(data.data(), 1, data.size(), file);
  std::fclose(file);
  return written == data.size();
#endif
}

}  // namespace bmf
