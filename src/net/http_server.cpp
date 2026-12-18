#include "supercharm/net/http_server.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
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

int receive_bytes(SocketHandle socket, char* data, int size) {
#ifdef _WIN32
  return recv(socket, data, size, 0);
#else
  return static_cast<int>(recv(socket, data, static_cast<size_t>(size), 0));
#endif
}

bool send_all(SocketHandle socket, const char* data, std::size_t size) {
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
      return false;
    }
    sent += static_cast<std::size_t>(written);
  }
  return true;
}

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

bool send_response(SocketHandle socket, const HttpServerResponse& response) {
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
  return send_all(socket, head_text.data(), head_text.size()) &&
         send_all(socket, response.body.data(), response.body.size());
}

bool read_request(SocketHandle socket,
                  std::size_t max_body_bytes,
                  HttpRequest& request,
                  HttpServerResponse& error_response) {
  std::string buffer;
  char chunk[16384];
  std::size_t header_end = std::string::npos;
  while (header_end == std::string::npos) {
    const int received = receive_bytes(socket, chunk, sizeof(chunk));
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
    if (!send_all(socket, kContinue, sizeof(kContinue) - 1)) {
      error_response =
          json_error_response(400, "failed to send 100 Continue response");
      return false;
    }
  }

  request.body = buffer.substr(header_end + 4);
  while (request.body.size() < content_length) {
    const int received = receive_bytes(socket, chunk, sizeof(chunk));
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

void handle_connection(SocketHandle socket,
                       HttpHandler handler,
                       std::size_t max_body_bytes) {
  HttpRequest request;
  HttpServerResponse error_response;
  if (!read_request(socket, max_body_bytes, request, error_response)) {
    send_response(socket, error_response);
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
  send_response(socket, response);
}

}  // namespace

bool run_http_server(const HttpServerOptions& options,
                     const HttpHandler& handler,
                     std::string* error) {
#ifdef _WIN32
  WSADATA data;
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
    if (error) {
      *error = "failed to initialize Windows sockets (WSAStartup)";
    }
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
    return false;
  }

  for (;;) {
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
      return false;
    }
    std::thread([client, handler, max_body = options.max_body_bytes]() {
      handle_connection(client, handler, max_body);
      close_socket(client);
    }).detach();
  }
}

}  // namespace supercharm::net
