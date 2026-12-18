#pragma once

#include <map>
#include <optional>
#include <string>

namespace supercharm::net {

struct HttpResponse {
  int status_code = 0;
  std::string body;
  std::map<std::string, std::string> headers;
};

std::optional<HttpResponse> http_post_json(const std::string& host,
                                           int port,
                                           const std::string& path,
                                           const std::string& body,
                                           const std::string& bearer_token,
                                           std::string* error = nullptr);

}  // namespace supercharm::net
