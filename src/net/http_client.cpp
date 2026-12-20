#include "supercharm/net/http_client.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdint>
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

#ifdef SUPERCHARM_HAS_OPENSSL
#include <openssl/err.h>
#include <openssl/ssl.h>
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

#ifdef SUPERCHARM_HAS_OPENSSL
std::string openssl_error_text(const char* fallback) {
  const auto code = ERR_get_error();
  if (code == 0) {
    return fallback;
  }
  char buffer[256] = {};
  ERR_error_string_n(code, buffer, sizeof(buffer));
  return buffer;
}
#endif

class ClientConnection {
 public:
  ClientConnection() = default;
  ClientConnection(const ClientConnection&) = delete;
  ClientConnection& operator=(const ClientConnection&) = delete;
  ~ClientConnection() { close(); }

  bool open(const std::string& host,
            int port,
            const HttpClientOptions& options,
            std::string* error) {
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
      return false;
    }
    for (addrinfo* candidate = results; candidate != nullptr;
         candidate = candidate->ai_next) {
      socket_ = ::socket(
          candidate->ai_family, candidate->ai_socktype, candidate->ai_protocol);
      if (socket_ == kInvalidSocket) {
        continue;
      }
      if (::connect(socket_,
                    candidate->ai_addr,
                    static_cast<int>(candidate->ai_addrlen)) == 0) {
        break;
      }
      close_socket(socket_);
      socket_ = kInvalidSocket;
    }
    freeaddrinfo(results);
    if (socket_ == kInvalidSocket) {
      if (error) {
        *error = "unable to connect to daemon at " + host + ":" +
                 std::to_string(port);
      }
      return false;
    }
    if (!options.use_tls) {
      return true;
    }
#ifndef SUPERCHARM_HAS_OPENSSL
    if (error) {
      *error =
          "built-in TLS support is not available in this build; rebuild with "
          "OpenSSL or use a TLS reverse proxy";
    }
    return false;
#else
    ctx_ = SSL_CTX_new(TLS_client_method());
    if (ctx_ == nullptr) {
      if (error) {
        *error = "failed to initialize TLS client context: " +
                 openssl_error_text("unknown OpenSSL error");
      }
      return false;
    }
    SSL_CTX_set_min_proto_version(ctx_, TLS1_2_VERSION);
    if (!options.ca_file.empty()) {
      if (SSL_CTX_load_verify_locations(
              ctx_, options.ca_file.c_str(), nullptr) != 1) {
        if (error) {
          *error = "failed to load TLS CA/certificate file \"" +
                   options.ca_file +
                   "\": " + openssl_error_text("unknown OpenSSL error");
        }
        return false;
      }
    } else if (SSL_CTX_set_default_verify_paths(ctx_) != 1) {
      if (error) {
        *error = "failed to load system TLS trust store: " +
                 openssl_error_text("unknown OpenSSL error");
      }
      return false;
    }
    SSL_CTX_set_verify(ctx_, SSL_VERIFY_PEER, nullptr);
    ssl_ = SSL_new(ctx_);
    if (ssl_ == nullptr) {
      if (error) {
        *error = "failed to create TLS client session: " +
                 openssl_error_text("unknown OpenSSL error");
      }
      return false;
    }
    if (!host.empty()) {
      SSL_set_tlsext_host_name(ssl_, host.c_str());
    }
    SSL_set_fd(ssl_, static_cast<int>(socket_));
    const int connect_result = SSL_connect(ssl_);
    if (connect_result != 1) {
      const int ssl_error = SSL_get_error(ssl_, connect_result);
      std::string detail = openssl_error_text("TLS handshake failed");
      if (ssl_error == SSL_ERROR_SSL || detail == "TLS handshake failed") {
        const auto verify = SSL_get_verify_result(ssl_);
        if (verify != X509_V_OK) {
          detail = std::string("certificate verification failed: ") +
                   X509_verify_cert_error_string(verify);
        }
      }
      if (error) {
        *error = "TLS handshake with " + host + ":" + std::to_string(port) +
                 " failed: " + detail;
      }
      return false;
    }
    return true;
#endif
  }

  bool send_all(const char* data, std::size_t size, std::string* error) {
    std::size_t sent = 0;
    while (sent < size) {
      const int chunk =
          static_cast<int>(std::min<std::size_t>(size - sent, 64 * 1024));
#ifdef SUPERCHARM_HAS_OPENSSL
      if (ssl_ != nullptr) {
        const int written = SSL_write(ssl_, data + sent, chunk);
        if (written <= 0) {
          if (error) {
            *error = "failed to send HTTPS request to daemon: " +
                     openssl_error_text("TLS write failed");
          }
          return false;
        }
        sent += static_cast<std::size_t>(written);
        continue;
      }
#endif
#ifdef _WIN32
      const int written = send(socket_, data + sent, chunk, 0);
#else
      const ssize_t written =
          send(socket_, data + sent, static_cast<size_t>(chunk), 0);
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

  int read_some(char* buffer, int size, std::string* error) {
#ifdef SUPERCHARM_HAS_OPENSSL
    if (ssl_ != nullptr) {
      const int received = SSL_read(ssl_, buffer, size);
      if (received > 0) {
        return received;
      }
      const int ssl_error = SSL_get_error(ssl_, received);
      if (ssl_error == SSL_ERROR_ZERO_RETURN) {
        return 0;
      }
      if (ssl_error == SSL_ERROR_SYSCALL && received == 0) {
        return 0;
      }
      if (error) {
        *error = "failed while reading HTTPS response from daemon: " +
                 openssl_error_text("TLS read failed");
      }
      return -1;
    }
#endif
#ifdef _WIN32
    const int received = recv(socket_, buffer, size, 0);
    if (received < 0 && error) {
      *error = "failed while reading HTTP response from daemon (WSA error " +
               std::to_string(WSAGetLastError()) + ")";
    }
    return received;
#else
    const ssize_t received =
        recv(socket_, buffer, static_cast<size_t>(size), 0);
    if (received < 0 && error) {
      *error = "failed while reading HTTP response from daemon: " +
               std::string(std::strerror(errno));
    }
    return static_cast<int>(received);
#endif
  }

  void close() {
#ifdef SUPERCHARM_HAS_OPENSSL
    if (ssl_ != nullptr) {
      SSL_shutdown(ssl_);
      SSL_free(ssl_);
      ssl_ = nullptr;
    }
    if (ctx_ != nullptr) {
      SSL_CTX_free(ctx_);
      ctx_ = nullptr;
    }
#endif
    if (socket_ != kInvalidSocket) {
      close_socket(socket_);
      socket_ = kInvalidSocket;
    }
  }

 private:
  SocketHandle socket_ = kInvalidSocket;
#ifdef SUPERCHARM_HAS_OPENSSL
  SSL_CTX* ctx_ = nullptr;
  SSL* ssl_ = nullptr;
#endif
};

}  // namespace

std::optional<HttpResponse> http_post_json(const std::string& host,
                                           int port,
                                           const std::string& path,
                                           const std::string& body,
                                           const std::string& bearer_token,
                                           std::string* error,
                                           const HttpClientOptions& options) {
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

  ClientConnection connection;
  if (!connection.open(host, port, options, error)) {
    return std::nullopt;
  }
  if (!connection.send_all(request_text.data(), request_text.size(), error)) {
    return std::nullopt;
  }

  std::string raw;
  char buffer[16384];
  std::string read_error;
  for (;;) {
    const int received =
        connection.read_some(buffer, sizeof(buffer), &read_error);
    if (received < 0) {
      if (error) {
        *error = read_error;
      }
      return std::nullopt;
    }
    if (received == 0) {
      break;
    }
    raw.append(buffer, static_cast<std::size_t>(received));
  }
  connection.close();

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
