#pragma once

#include <functional>
#include <map>
#include <string>

namespace supercharm::net {

struct HttpRequest {
  std::string method;
  std::string path;
  std::string version;
  std::map<std::string, std::string> headers;
  std::string body;
};

struct HttpServerResponse {
  int status_code = 200;
  std::string content_type = "application/json";
  std::map<std::string, std::string> headers;
  std::string body;
};

struct HttpServerOptions {
  std::string host = "127.0.0.1";
  int port = 8693;
  std::string auth_token;
  std::size_t max_body_bytes = 64 * 1024 * 1024;
  bool use_tls = false;
  std::string tls_cert;
  std::string tls_key;
  int idle_timeout_seconds = 0;
};

using HttpHandler = std::function<HttpServerResponse(const HttpRequest&)>;

bool run_http_server(const HttpServerOptions& options,
                     const HttpHandler& handler,
                     std::string* error = nullptr);

}  // namespace supercharm::net
