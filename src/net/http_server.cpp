#include "supercharm/net/http_server.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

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
int last_socket_error() { return WSAGetLastError(); }
#else
using SocketHandle = int;
constexpr SocketHandle kInvalidSocket = -1;
void close_socket(SocketHandle socket) { close(socket); }
int last_socket_error() { return errno; }
#endif

int64_t now_milliseconds() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

struct ConnectionActivity {
  explicit ConnectionActivity(
      std::shared_ptr<std::atomic<int>> active_connections,
      std::shared_ptr<std::atomic<int64_t>> last_activity)
      : active_connections_(std::move(active_connections)),
        last_activity_(std::move(last_activity)) {}
  ConnectionActivity(const ConnectionActivity&) = delete;
  ConnectionActivity& operator=(const ConnectionActivity&) = delete;
  ~ConnectionActivity() {
    active_connections_->fetch_sub(1);
    last_activity_->store(now_milliseconds());
  }

 private:
  std::shared_ptr<std::atomic<int>> active_connections_;
  std::shared_ptr<std::atomic<int64_t>> last_activity_;
};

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

class ServerConnection {
 public:
  explicit ServerConnection(SocketHandle socket) : socket_(socket) {}
  ServerConnection(const ServerConnection&) = delete;
  ServerConnection& operator=(const ServerConnection&) = delete;
  ~ServerConnection() { close(); }

#ifdef SUPERCHARM_HAS_OPENSSL
  bool accept_tls(SSL_CTX* ctx, std::string* error) {
    ssl_ = SSL_new(ctx);
    if (ssl_ == nullptr) {
      if (error) {
        *error = "failed to create TLS server session";
      }
      return false;
    }
    SSL_set_fd(ssl_, static_cast<int>(socket_));
    if (SSL_accept(ssl_) != 1) {
      if (error) {
        *error = "TLS handshake failed: " +
                 openssl_error_text("unknown OpenSSL error");
      }
      return false;
    }
    return true;
  }
#endif

  int receive(char* data, int size) {
#ifdef SUPERCHARM_HAS_OPENSSL
    if (ssl_ != nullptr) {
      return SSL_read(ssl_, data, size);
    }
#endif
#ifdef _WIN32
    return recv(socket_, data, size, 0);
#else
    return static_cast<int>(recv(socket_, data, static_cast<size_t>(size), 0));
#endif
  }

  bool send_all(const char* data, std::size_t size) {
    std::size_t sent = 0;
    while (sent < size) {
      const int chunk =
          static_cast<int>(std::min<std::size_t>(size - sent, 64 * 1024));
#ifdef SUPERCHARM_HAS_OPENSSL
      if (ssl_ != nullptr) {
        const int written = SSL_write(ssl_, data + sent, chunk);
        if (written <= 0) {
          return false;
        }
        sent += static_cast<std::size_t>(written);
        continue;
      }
#endif
#ifdef _WIN32
      const int written = send(socket_, data + sent, chunk, 0);
#elif defined(MSG_NOSIGNAL)
      const ssize_t written =
          send(socket_, data + sent, static_cast<size_t>(chunk), MSG_NOSIGNAL);
#else
      const ssize_t written =
          send(socket_, data + sent, static_cast<size_t>(chunk), 0);
#endif
      if (written <= 0) {
        return false;
      }
      sent += static_cast<std::size_t>(written);
    }
    return true;
  }

  void close() {
#ifdef SUPERCHARM_HAS_OPENSSL
    if (ssl_ != nullptr) {
      SSL_shutdown(ssl_);
      SSL_free(ssl_);
      ssl_ = nullptr;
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
  SSL* ssl_ = nullptr;
#endif
};

std::string to_lower(std::string value) {
  std::transform(
      value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
      });
  return value;
}

std::string trim(std::string value) {
  const auto is_space = [](unsigned char c) { return std::isspace(c) != 0; };
  while (!value.empty() &&
         is_space(static_cast<unsigned char>(value.front()))) {
    value.erase(value.begin());
  }
  while (!value.empty() && is_space(static_cast<unsigned char>(value.back()))) {
    value.pop_back();
  }
  return value;
}

const char* status_text(int status_code) {
  switch (status_code) {
    case 200:
      return "OK";
    case 400:
      return "Bad Request";
    case 401:
      return "Unauthorized";
    case 404:
      return "Not Found";
    case 405:
      return "Method Not Allowed";
    case 413:
      return "Payload Too Large";
    case 500:
      return "Internal Server Error";
    default:
      return "Error";
  }
}

HttpServerResponse json_error_response(int status_code,
                                       const std::string& message) {
  HttpServerResponse response;
  response.status_code = status_code;
  response.content_type = "application/json";
  auto escape = [](const std::string& text) {
    std::string out;
    for (char c : text) {
      switch (c) {
        case '"':
          out += "\\\"";
          break;
        case '\\':
          out += "\\\\";
          break;
        case '\n':
          out += "\\n";
          break;
        case '\r':
          out += "\\r";
          break;
        case '\t':
          out += "\\t";
          break;
        default:
          if (static_cast<unsigned char>(c) < 0x20) {
            out += '?';
          } else {
            out.push_back(c);
          }
      }
    }
    return out;
  };
  response.body = "{\"error\":\"" + escape(message) + "\"}";
  return response;
}

bool send_response(ServerConnection& connection,
                   const HttpServerResponse& response) {
  std::ostringstream head;
  head << "HTTP/1.1 " << response.status_code << " "
       << status_text(response.status_code) << "\r\n"
       << "Content-Type: " << response.content_type << "\r\n"
       << "Content-Length: " << response.body.size() << "\r\n"
       << "Connection: close\r\n"
       << "Cache-Control: no-store\r\n";
  for (const auto& header : response.headers) {
    head << header.first << ": " << header.second << "\r\n";
  }
  head << "\r\n";
  const std::string head_text = head.str();
  return connection.send_all(head_text.data(), head_text.size()) &&
         connection.send_all(response.body.data(), response.body.size());
}

bool read_request(ServerConnection& connection,
                  std::size_t max_body_bytes,
                  HttpRequest& request,
                  HttpServerResponse& error_response) {
  std::string buffer;
  char chunk[16384];
  std::size_t header_end = std::string::npos;
  while (header_end == std::string::npos) {
    const int received =
        connection.receive(chunk, static_cast<int>(sizeof(chunk)));
    if (received <= 0) {
      error_response = json_error_response(
          400,
          "incomplete HTTP request: connection closed while reading "
          "headers");
      return false;
    }
    buffer.append(chunk, static_cast<std::size_t>(received));
    if (buffer.size() > 64 * 1024 + 64 * 1024) {
      error_response =
          json_error_response(413, "HTTP request headers are too large");
      return false;
    }
    header_end = buffer.find("\r\n\r\n");
  }

  const std::string header_text = buffer.substr(0, header_end);
  std::istringstream header_stream(header_text);
  std::string request_line;
  if (!std::getline(header_stream, request_line)) {
    error_response = json_error_response(400, "missing HTTP request line");
    return false;
  }
  if (!request_line.empty() && request_line.back() == '\r') {
    request_line.pop_back();
  }
  std::istringstream request_stream(request_line);
  if (!(request_stream >> request.method >> request.path >> request.version)) {
    error_response = json_error_response(
        400, "invalid HTTP request line: expected \"METHOD PATH VERSION\"");
    return false;
  }
  const std::size_t query = request.path.find('?');
  if (query != std::string::npos) {
    request.path.resize(query);
  }

  std::string line;
  while (std::getline(header_stream, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty()) {
      continue;
    }
    const std::size_t colon = line.find(':');
    if (colon == std::string::npos) {
      error_response = json_error_response(
          400, "invalid HTTP header line: \"" + line + "\"");
      return false;
    }
    request.headers[to_lower(trim(line.substr(0, colon)))] =
        trim(line.substr(colon + 1));
  }

  std::size_t content_length = 0;
  const auto length_it = request.headers.find("content-length");
  if (length_it != request.headers.end()) {
    try {
      std::size_t consumed = 0;
      content_length =
          static_cast<std::size_t>(std::stoull(length_it->second, &consumed));
      if (consumed != length_it->second.size()) {
        throw std::invalid_argument("trailing characters");
      }
    } catch (const std::exception&) {
      error_response = json_error_response(
          400,
          "invalid Content-Length header value \"" + length_it->second +
              "\"; expected a non-negative integer");
      return false;
    }
  }
  if (content_length > max_body_bytes) {
    error_response = json_error_response(
        413,
        "request body is too large: got " + std::to_string(content_length) +
            " bytes; maximum supported " + std::to_string(max_body_bytes) +
            " bytes");
    return false;
  }

  const auto expect_it = request.headers.find("expect");
  if (expect_it != request.headers.end() &&
      to_lower(expect_it->second) == "100-continue") {
    static const char kContinue[] = "HTTP/1.1 100 Continue\r\n\r\n";
    if (!connection.send_all(kContinue, sizeof(kContinue) - 1)) {
      error_response =
          json_error_response(400, "failed to send 100 Continue response");
      return false;
    }
  }

  request.body = buffer.substr(header_end + 4);
  while (request.body.size() < content_length) {
    const int received =
        connection.receive(chunk, static_cast<int>(sizeof(chunk)));
    if (received <= 0) {
      error_response =
          json_error_response(400,
                              "incomplete HTTP request body: got " +
                                  std::to_string(request.body.size()) + " of " +
                                  std::to_string(content_length) + " bytes");
      return false;
    }
    request.body.append(chunk, static_cast<std::size_t>(received));
  }
  if (request.body.size() > content_length) {
    request.body.resize(content_length);
  }
  return true;
}

void handle_connection(ServerConnection& connection,
                       HttpHandler handler,
                       std::size_t max_body_bytes) {
  HttpRequest request;
  HttpServerResponse error_response;
  if (!read_request(connection, max_body_bytes, request, error_response)) {
    send_response(connection, error_response);
    return;
  }
  HttpServerResponse response;
  try {
    response = handler(request);
  } catch (const std::exception& error) {
    response = json_error_response(
        500, std::string("internal server error: ") + error.what());
  } catch (...) {
    response = json_error_response(500, "unknown internal server error");
  }
  send_response(connection, response);
}

}  // namespace

bool run_http_server(const HttpServerOptions& options,
                     const HttpHandler& handler,
                     std::string* error) {
#ifndef _WIN32
  std::signal(SIGPIPE, SIG_IGN);
#endif
  if (options.use_tls &&
      (options.tls_cert.empty() || options.tls_key.empty())) {
    if (error) {
      *error =
          "TLS server requires both --tls-cert <cert.pem> and --tls-key "
          "<key.pem>";
    }
    return false;
  }
#ifdef SUPERCHARM_HAS_OPENSSL
  SSL_CTX* tls_ctx = nullptr;
  if (options.use_tls) {
    tls_ctx = SSL_CTX_new(TLS_server_method());
    if (tls_ctx == nullptr) {
      if (error) {
        *error = "failed to initialize TLS server context: " +
                 openssl_error_text("unknown OpenSSL error");
      }
      return false;
    }
    SSL_CTX_set_min_proto_version(tls_ctx, TLS1_2_VERSION);
    if (SSL_CTX_use_certificate_chain_file(tls_ctx, options.tls_cert.c_str()) !=
        1) {
      if (error) {
        *error = "failed to load TLS certificate chain \"" + options.tls_cert +
                 "\": " + openssl_error_text("unknown OpenSSL error");
      }
      SSL_CTX_free(tls_ctx);
      return false;
    }
    if (SSL_CTX_use_PrivateKey_file(
            tls_ctx, options.tls_key.c_str(), SSL_FILETYPE_PEM) != 1) {
      if (error) {
        *error = "failed to load TLS private key \"" + options.tls_key +
                 "\": " + openssl_error_text("unknown OpenSSL error");
      }
      SSL_CTX_free(tls_ctx);
      return false;
    }
    if (SSL_CTX_check_private_key(tls_ctx) != 1) {
      if (error) {
        *error = "TLS certificate \"" + options.tls_cert +
                 "\" does not match private key \"" + options.tls_key + "\"";
      }
      SSL_CTX_free(tls_ctx);
      return false;
    }
  }
#else
  if (options.use_tls) {
    if (error) {
      *error =
          "built-in TLS support is not available in this build; rebuild with "
          "OpenSSL or use a TLS reverse proxy";
    }
    return false;
  }
  void* tls_ctx = nullptr;
#endif

#ifdef _WIN32
  WSADATA data;
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
    if (error) {
      *error = "failed to initialize Windows sockets (WSAStartup)";
    }
#ifdef SUPERCHARM_HAS_OPENSSL
    if (tls_ctx != nullptr) {
      SSL_CTX_free(tls_ctx);
    }
#endif
    return false;
  }
#endif

  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_PASSIVE;
  addrinfo* results = nullptr;
  const std::string port_text = std::to_string(options.port);
  const int resolved =
      getaddrinfo(options.host.c_str(), port_text.c_str(), &hints, &results);
  if (resolved != 0 || results == nullptr) {
    if (error) {
      *error = "unable to resolve HTTP server address \"" + options.host + "\"";
    }
#ifdef SUPERCHARM_HAS_OPENSSL
    if (tls_ctx != nullptr) {
      SSL_CTX_free(tls_ctx);
    }
#endif
    return false;
  }

  SocketHandle server = kInvalidSocket;
  int bind_error = 0;
  for (addrinfo* candidate = results; candidate != nullptr;
       candidate = candidate->ai_next) {
    server = ::socket(
        candidate->ai_family, candidate->ai_socktype, candidate->ai_protocol);
    if (server == kInvalidSocket) {
      bind_error = last_socket_error();
      continue;
    }
    int yes = 1;
#ifdef _WIN32
    setsockopt(server,
               SOL_SOCKET,
               SO_REUSEADDR,
               reinterpret_cast<const char*>(&yes),
               sizeof(yes));
#else
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#endif
    if (::bind(server,
               candidate->ai_addr,
               static_cast<int>(candidate->ai_addrlen)) == 0 &&
        ::listen(server, SOMAXCONN) == 0) {
      break;
    }
    bind_error = last_socket_error();
    close_socket(server);
    server = kInvalidSocket;
  }
  freeaddrinfo(results);
  if (server == kInvalidSocket) {
    if (error) {
      *error = "unable to listen on " + options.host + ":" +
               std::to_string(options.port) + " (socket error " +
               std::to_string(bind_error) + ")";
    }
#ifdef SUPERCHARM_HAS_OPENSSL
    if (tls_ctx != nullptr) {
      SSL_CTX_free(tls_ctx);
    }
#endif
    return false;
  }

  auto last_activity =
      std::make_shared<std::atomic<int64_t>>(now_milliseconds());
  auto active_connections = std::make_shared<std::atomic<int>>(0);
  for (;;) {
    if (options.idle_timeout_seconds > 0 && active_connections->load() == 0 &&
        now_milliseconds() - last_activity->load() >=
            static_cast<int64_t>(options.idle_timeout_seconds) * 1000) {
      close_socket(server);
#ifdef SUPERCHARM_HAS_OPENSSL
      if (tls_ctx != nullptr) {
        SSL_CTX_free(tls_ctx);
      }
#endif
      return true;
    }
    fd_set read_fds;
    FD_ZERO(&read_fds);
    FD_SET(server, &read_fds);
    timeval timeout{};
    timeout.tv_sec = 0;
    timeout.tv_usec = 500 * 1000;
#ifdef _WIN32
    const int ready = ::select(0, &read_fds, nullptr, nullptr, &timeout);
#else
    const int ready =
        ::select(server + 1, &read_fds, nullptr, nullptr, &timeout);
#endif
    if (ready < 0) {
      if (last_socket_error() == EINTR) {
        continue;
      }
      if (error) {
        *error = "HTTP select failed (socket error " +
                 std::to_string(last_socket_error()) + ")";
      }
      close_socket(server);
#ifdef SUPERCHARM_HAS_OPENSSL
      if (tls_ctx != nullptr) {
        SSL_CTX_free(tls_ctx);
      }
#endif
      return false;
    }
    if (ready == 0) {
      continue;
    }
    SocketHandle client = kInvalidSocket;
    sockaddr_storage address{};
#ifdef _WIN32
    int address_length = sizeof(address);
#else
    socklen_t address_length = sizeof(address);
#endif
    client = ::accept(
        server, reinterpret_cast<sockaddr*>(&address), &address_length);
    if (client == kInvalidSocket) {
      if (error) {
        *error = "HTTP accept failed (socket error " +
                 std::to_string(last_socket_error()) + ")";
      }
      close_socket(server);
#ifdef SUPERCHARM_HAS_OPENSSL
      if (tls_ctx != nullptr) {
        SSL_CTX_free(tls_ctx);
      }
#endif
      return false;
    }
    last_activity->store(now_milliseconds());
    active_connections->fetch_add(1);
    std::thread([client,
                 handler,
                 max_body = options.max_body_bytes,
                 tls_ctx,
                 last_activity,
                 active_connections]() {
      ConnectionActivity activity(active_connections, last_activity);
      ServerConnection connection(client);
#ifdef SUPERCHARM_HAS_OPENSSL
      if (tls_ctx != nullptr) {
        std::string tls_error;
        if (!connection.accept_tls(tls_ctx, &tls_error)) {
          std::cerr << "TLS connection failed: " << tls_error << "\n";
          return;
        }
      }
#else
      (void)tls_ctx;
#endif
      handle_connection(connection, handler, max_body);
    }).detach();
  }
}

}  // namespace supercharm::net
