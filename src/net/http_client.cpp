#include "supercharm/net/http_client.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace supercharm::net {
namespace {

#ifdef _WIN32
using SocketHandle = SOCKET;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
void close_socket(SocketHandle socket) { closesocket(socket); }
#else
using SocketHandle = int;
constexpr SocketHandle kInvalidSocket = -1;
void close_socket(SocketHandle socket) { close(socket); }
#endif

struct WinsockGuard {
#ifdef _WIN32
  bool ok = false;
  WinsockGuard() {
    WSADATA data;
    ok = WSAStartup(MAKEWORD(2, 2), &data) == 0;
  }
  ~WinsockGuard() {
    if (ok) {
      WSACleanup();
    }
  }
#endif
};

std::string to_lower(std::string value) {
  std::transform(
      value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
      });
  return value;
}

bool send_all(SocketHandle socket,
              const char* data,
              std::size_t size,
              std::string* error) {
  std::size_t sent = 0;
  while (sent < size) {
    const int chunk =
        static_cast<int>(std::min<std::size_t>(size - sent, 64 * 1024));
#ifdef _WIN32
    const int written = send(socket, data + sent, chunk, 0);
#else
    const ssize_t written =
        send(socket, data + sent, static_cast<size_t>(chunk), 0);
#endif
    if (written <= 0) {
      if (error) {
        *error = "failed to send HTTP request to daemon";
      }
      return false;
    }
    sent += static_cast<std::size_t>(written);
  }
  return true;
}

}  // namespace

std::optional<HttpResponse> http_post_json(const std::string& host,
                                           int port,
                                           const std::string& path,
                                           const std::string& body,
                                           const std::string& bearer_token,
                                           std::string* error) {
  WinsockGuard winsock;
  (void)winsock;
#ifdef _WIN32
  if (!winsock.ok) {
    if (error) {
      *error = "failed to initialize Windows sockets (WSAStartup)";
    }
    return std::nullopt;
  }
#endif

  std::ostringstream request;
  request << "POST " << path << " HTTP/1.1\r\n"
          << "Host: " << host << ":" << port << "\r\n"
          << "Connection: close\r\n"
          << "Content-Type: application/json\r\n"
          << "Content-Length: " << body.size() << "\r\n";
  if (!bearer_token.empty()) {
    request << "Authorization: Bearer " << bearer_token << "\r\n";
  }
  request << "\r\n" << body;
  const std::string request_text = request.str();

  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* results = nullptr;
  const std::string port_text = std::to_string(port);
  const int resolved =
      getaddrinfo(host.c_str(), port_text.c_str(), &hints, &results);
  if (resolved != 0 || results == nullptr) {
    if (error) {
      *error = "unable to resolve daemon host \"" + host + "\"";
    }
    return std::nullopt;
  }

  SocketHandle socket = kInvalidSocket;
  for (addrinfo* candidate = results; candidate != nullptr;
       candidate = candidate->ai_next) {
    socket = ::socket(
        candidate->ai_family, candidate->ai_socktype, candidate->ai_protocol);
    if (socket == kInvalidSocket) {
      continue;
    }
    if (::connect(socket,
                  candidate->ai_addr,
                  static_cast<int>(candidate->ai_addrlen)) == 0) {
      break;
    }
    close_socket(socket);
    socket = kInvalidSocket;
  }
  freeaddrinfo(results);
  if (socket == kInvalidSocket) {
    if (error) {
      *error =
          "unable to connect to daemon at " + host + ":" + std::to_string(port);
    }
    return std::nullopt;
  }

  if (!send_all(socket, request_text.data(), request_text.size(), error)) {
    close_socket(socket);
    return std::nullopt;
  }

  std::string raw;
  char buffer[16384];
  for (;;) {
#ifdef _WIN32
    const int received = recv(socket, buffer, sizeof(buffer), 0);
#else
    const ssize_t received = recv(socket, buffer, sizeof(buffer), 0);
#endif
    if (received <= 0) {
      break;
    }
    raw.append(buffer, static_cast<std::size_t>(received));
  }
  close_socket(socket);

  const std::size_t header_end = raw.find("\r\n\r\n");
  if (header_end == std::string::npos) {
    if (error) {
      *error = "invalid HTTP response from daemon: missing header terminator";
    }
    return std::nullopt;
  }
  HttpResponse response;
  const std::string header_text = raw.substr(0, header_end);
  std::istringstream header_stream(header_text);
  std::string status_line;
  if (!std::getline(header_stream, status_line)) {
    if (error) {
      *error = "invalid HTTP response from daemon: missing status line";
    }
    return std::nullopt;
  }
  if (!status_line.empty() && status_line.back() == '\r') {
    status_line.pop_back();
  }
  std::istringstream status_stream(status_line);
  std::string version;
  if (!(status_stream >> version >> response.status_code)) {
    if (error) {
      *error = "invalid HTTP status line from daemon: \"" + status_line + "\"";
    }
    return std::nullopt;
  }
  std::string line;
  while (std::getline(header_stream, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const std::size_t colon = line.find(':');
    if (colon == std::string::npos) {
      continue;
    }
    std::string name = to_lower(line.substr(0, colon));
    std::string value = line.substr(colon + 1);
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
      value.erase(value.begin());
    }
    response.headers[name] = value;
  }
  response.body = raw.substr(header_end + 4);
  const auto length_it = response.headers.find("content-length");
  if (length_it != response.headers.end()) {
    try {
      const std::size_t expected =
          static_cast<std::size_t>(std::stoull(length_it->second));
      if (response.body.size() > expected) {
        response.body.resize(expected);
      }
    } catch (const std::exception&) {
    }
  }
  return response;
}

}  // namespace supercharm::net
