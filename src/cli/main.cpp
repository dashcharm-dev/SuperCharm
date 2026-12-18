#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "insight/init.h"
#include "supercharm/core/version.h"
#include "supercharm/engine/assets.h"
#include "supercharm/engine/compact_timbre_model.h"
#include "supercharm/engine/device_selection.h"
#include "supercharm/engine/synthesis.h"
#include "supercharm/engine/synthesis_json.h"
#include "supercharm/io/wav.h"
#include "supercharm/net/http_client.h"
#include "supercharm/net/http_server.h"

namespace {

struct CliOptions {
  bool show_help = false;
  bool show_version = false;
  bool list_devices = false;
  bool resampler = false;
  bool client = false;
  bool backend_daemon = false;
  bool synthesize = false;
  bool use_tls = false;
  bool allow_insecure_remote = false;
  std::string host = "127.0.0.1";
  int port = 8693;
  std::string device = "auto";
  std::string auth_token_file;
  std::string assets_dir;
  std::string manifest;
  std::string tls_cert;
  std::string tls_key;
  std::string voicebank_dir;
  std::string vocal_model_path;
  std::string fricative_model_path;
  std::string output_path;
  std::vector<std::string> positional;
};

void print_usage(std::ostream& out) {
  out << "SuperCharm " << supercharm::version() << "\n\n"
      << "Usage:\n"
      << "  SuperCharm.exe --version\n"
      << "  SuperCharm.exe --list-devices\n"
      << "  SuperCharm.exe --synthesize --voicebank <dir> --vocal-model "
         "<vocal.sctm> \\\n"
      << "      --fricative-model <fricative.sctm> --output <out.wav | ->\n"
      << "      (reads a supercharm-synthesis-request-v1 JSON payload from "
         "stdin)\n"
      << "  SuperCharm.exe --client --host 127.0.0.1 --port 8693 "
         "--output <out.wav | ->\n"
      << "      (sends the stdin JSON payload to a running daemon)\n"
      << "  SuperCharm.exe --resampler <arguments...>\n"
      << "  SuperCharm.exe --resampler --client --host 127.0.0.1 --port 8693 "
         "<arguments...>\n"
      << "  SuperCharm.exe --backend-daemon --host 127.0.0.1 --port 8693 "
         "--device auto \\\n"
      << "      --voicebank <dir> --vocal-model <vocal.sctm> "
         "--fricative-model <fricative.sctm>\n\n"
      << "Options:\n"
      << "  --host <address>             Daemon bind or client target address "
         "(default 127.0.0.1)\n"
      << "  --port <port>                Daemon or client port (default 8693)\n"
      << "  --device <spec>              auto | gpu | gpu:N | cpu:0 (default "
         "auto)\n"
      << "  --auth-token-file <path>     Read a remote authentication token "
         "from a file\n"
      << "  --allow-insecure-remote      Allow plain HTTP on a non-loopback "
         "address\n"
      << "  --tls                        Use HTTPS for client requests or "
         "daemon serving\n"
      << "  --tls-cert <cert.pem>        TLS certificate path\n"
      << "  --tls-key <key.pem>          TLS private key path\n"
      << "  --assets-dir <path>          Override the local asset cache "
         "directory\n"
      << "  --manifest <path>            Override the asset manifest path\n"
      << "  --voicebank <dir>            Voicebank asset directory\n"
      << "  --vocal-model <path>         Compact vocal timbre model (.sctm)\n"
      << "  --fricative-model <path>     Compact fricative timbre model "
         "(.sctm)\n"
      << "  --output <path>              Output WAV path, or - for stdout\n";
}

std::string require_value(int argc,
                          char** argv,
                          int& index,
                          const std::string& flag) {
  if (index + 1 >= argc) {
    throw std::invalid_argument("missing value for " + flag);
  }
  ++index;
  return argv[index];
}

CliOptions parse_args(int argc, char** argv) {
  CliOptions options;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      options.show_help = true;
    } else if (arg == "--version") {
      options.show_version = true;
    } else if (arg == "--list-devices") {
      options.list_devices = true;
    } else if (arg == "--resampler") {
      options.resampler = true;
    } else if (arg == "--client") {
      options.client = true;
    } else if (arg == "--backend-daemon") {
      options.backend_daemon = true;
    } else if (arg == "--synthesize") {
      options.synthesize = true;
    } else if (arg == "--voicebank") {
      options.voicebank_dir = require_value(argc, argv, i, arg);
    } else if (arg == "--vocal-model") {
      options.vocal_model_path = require_value(argc, argv, i, arg);
    } else if (arg == "--fricative-model") {
      options.fricative_model_path = require_value(argc, argv, i, arg);
    } else if (arg == "--output") {
      options.output_path = require_value(argc, argv, i, arg);
    } else if (arg == "--tls") {
      options.use_tls = true;
    } else if (arg == "--allow-insecure-remote") {
      options.allow_insecure_remote = true;
    } else if (arg == "--tls-cert") {
      options.tls_cert = require_value(argc, argv, i, arg);
    } else if (arg == "--tls-key") {
      options.tls_key = require_value(argc, argv, i, arg);
    } else if (arg == "--host") {
      options.host = require_value(argc, argv, i, arg);
    } else if (arg == "--port") {
      const std::string value = require_value(argc, argv, i, arg);
      size_t consumed = 0;
      int port = 0;
      try {
        port = std::stoi(value, &consumed);
      } catch (const std::exception&) {
        throw std::invalid_argument(
            "invalid --port value \"" + value +
            "\"; expected an integer in the range 1-65535");
      }
      if (consumed != value.size() || port <= 0 || port > 65535) {
        throw std::invalid_argument(
            "invalid --port value \"" + value +
            "\"; expected an integer in the range 1-65535");
      }
      options.port = port;
    } else if (arg == "--device") {
      options.device = require_value(argc, argv, i, arg);
    } else if (arg == "--auth-token-file") {
      options.auth_token_file = require_value(argc, argv, i, arg);
    } else if (arg == "--assets-dir") {
      options.assets_dir = require_value(argc, argv, i, arg);
    } else if (arg == "--manifest") {
      options.manifest = require_value(argc, argv, i, arg);
    } else if (!arg.empty() && arg[0] == '-') {
      throw std::invalid_argument("unknown option: " + arg);
    } else {
      options.positional.push_back(arg);
    }
  }
  return options;
}

std::string trim_token(std::string value) {
  while (!value.empty() && (value.back() == '\r' || value.back() == '\n' ||
                            value.back() == ' ' || value.back() == '\t')) {
    value.pop_back();
  }
  size_t start = 0;
  while (start < value.size() &&
         (value[start] == ' ' || value[start] == '\t')) {
    start++;
  }
  return value.substr(start);
}

std::string load_auth_token(const CliOptions& options) {
  if (!options.auth_token_file.empty()) {
    std::ifstream file(options.auth_token_file, std::ios::binary);
    if (!file) {
      throw std::runtime_error("unable to open auth token file: " +
                               options.auth_token_file);
    }
    std::string token((std::istreambuf_iterator<char>(file)),
                      std::istreambuf_iterator<char>());
    token = trim_token(std::move(token));
    if (token.empty()) {
      throw std::runtime_error("auth token file is empty: " +
                               options.auth_token_file);
    }
    return token;
  }
#ifdef _WIN32
  char* env_value = nullptr;
  size_t env_length = 0;
  if (_dupenv_s(&env_value, &env_length, "SUPERCHARM_AUTH_TOKEN") == 0 &&
      env_value != nullptr) {
    std::string token = trim_token(env_value);
    std::free(env_value);
    return token;
  }
  return {};
#else
  if (const char* env = std::getenv("SUPERCHARM_AUTH_TOKEN")) {
    return trim_token(env);
  }
  return {};
#endif
}

std::string read_stdin_text() {
  return std::string(std::istreambuf_iterator<char>(std::cin),
                     std::istreambuf_iterator<char>());
}

void register_executable_backend_dir() {
#ifdef _WIN32
  char buffer[MAX_PATH] = {};
  const DWORD length = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return;
  }
  std::string path(buffer, length);
#else
  char buffer[4096] = {};
  const ssize_t length = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
  if (length <= 0) {
    return;
  }
  std::string path(buffer, static_cast<size_t>(length));
#endif
  const std::size_t separator = path.find_last_of("\\/");
  if (separator != std::string::npos) {
    ins::add_backend_search_path(path.substr(0, separator));
  }
}

void write_stdout_binary(const std::string& data,
                         const std::string& description,
                         bool* ok) {
#ifdef _WIN32
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  std::cout.write(data.data(), static_cast<std::streamsize>(data.size()));
  std::cout.flush();
  *ok = static_cast<bool>(std::cout);
  if (!*ok) {
    std::cerr << "error: failed while writing " << description
              << " to stdout\n";
  }
}

int run_synthesize(const CliOptions& options) {
  const auto require_option = [&](const std::string& value,
                                  const std::string& name) {
    if (value.empty()) {
      throw std::invalid_argument("missing required " + name +
                                  " option for --synthesize");
    }
  };
  require_option(options.voicebank_dir, "--voicebank");
  require_option(options.vocal_model_path, "--vocal-model");
  require_option(options.fricative_model_path, "--fricative-model");
  require_option(options.output_path, "--output");

  register_executable_backend_dir();
  ins::init();
  auto voicebank =
      supercharm::engine::loadVoicebankAssetsChecked(options.voicebank_dir);
  if (!voicebank.assets.has_value()) {
    std::cerr << "error: " << voicebank.error << "\n";
    return 1;
  }
  const auto selected_devices =
      supercharm::engine::select_devices(options.device);
  const ins::Place place =
      selected_devices.empty() ? ins::CPUPlace(0) : selected_devices.front();
  const auto vocal_model = supercharm::engine::CompactTimbreModel::load(
      options.vocal_model_path, place);
  const auto fricative_model = supercharm::engine::CompactTimbreModel::load(
      options.fricative_model_path, place);

  const std::string payload = read_stdin_text();
  std::string error;
  auto request =
      supercharm::engine::parse_synthesis_request_json(payload, &error);
  if (!request.has_value()) {
    std::cerr << "error: " << error << "\n";
    return 1;
  }
  auto result = supercharm::engine::synthesize(
      *request, *voicebank.assets, vocal_model, fricative_model, &error);
  if (!result.has_value()) {
    std::cerr << "error: " << error << "\n";
    return 1;
  }
  if (options.output_path == "-") {
    std::ostringstream wav;
    if (!supercharm::io::write_wav_mono16(
            wav,
            result->samples,
            static_cast<uint32_t>(result->sample_rate),
            &error)) {
      std::cerr << "error: " << error << "\n";
      return 1;
    }
    bool ok = false;
    write_stdout_binary(wav.str(), "WAV output", &ok);
    return ok ? 0 : 1;
  }
  if (!supercharm::io::write_wav_mono16(
          options.output_path,
          result->samples,
          static_cast<uint32_t>(result->sample_rate),
          &error)) {
    std::cerr << "error: " << error << "\n";
    return 1;
  }
  std::cout << "rendered " << result->samples.size() << " samples at "
            << result->sample_rate << " Hz to " << options.output_path
            << " (peak=" << result->peak << ", stages=" << result->stages
            << ", notes=" << result->notes << ")\n";
  return 0;
}

int run_client(const CliOptions& options) {
  if (options.output_path.empty()) {
    throw std::invalid_argument(
        "missing required --output option for --client (use - for stdout)");
  }
  if (options.use_tls) {
    std::cerr << "error: built-in TLS client support is not implemented yet; "
              << "use a TLS reverse proxy or plain loopback HTTP\n";
    return 1;
  }
  const std::string token = load_auth_token(options);
  const std::string payload = read_stdin_text();
  std::string error;
  auto response = supercharm::net::http_post_json(
      options.host, options.port, "/v1/synthesize", payload, token, &error);
  if (!response.has_value()) {
    std::cerr << "error: " << error << "\n";
    return 1;
  }
  if (response->status_code != 200) {
    std::cerr << "error: daemon returned HTTP " << response->status_code;
    if (!response->body.empty()) {
      std::cerr << ": " << response->body;
    }
    std::cerr << "\n";
    return 1;
  }
  if (options.output_path == "-") {
    bool ok = false;
    write_stdout_binary(response->body, "WAV response", &ok);
    return ok ? 0 : 1;
  }
  std::ofstream out(options.output_path, std::ios::binary | std::ios::trunc);
  if (!out) {
    std::cerr << "error: unable to open output WAV file: "
              << options.output_path << "\n";
    return 1;
  }
  out.write(response->body.data(),
            static_cast<std::streamsize>(response->body.size()));
  out.close();
  if (!out) {
    std::cerr << "error: failed to write output WAV file: "
              << options.output_path << "\n";
    return 1;
  }
  std::cout << "wrote " << response->body.size() << " bytes to "
            << options.output_path << "\n";
  return 0;
}

bool is_loopback_host(const std::string& host) {
  return host == "127.0.0.1" || host == "localhost" || host == "::1";
}

struct DaemonDevice {
  ins::Place place;
  std::shared_ptr<const supercharm::engine::CompactTimbreModel> vocal_model;
  std::shared_ptr<const supercharm::engine::CompactTimbreModel> fricative_model;
};

struct DaemonState {
  CliOptions options;
  std::string auth_token;
  supercharm::engine::VoicebankAssets voicebank;
  std::vector<DaemonDevice> devices;
  std::atomic<size_t> next_device{0};
};

std::string json_error_body(const std::string& message) {
  std::string escaped;
  for (char c : message) {
    switch (c) {
      case '"':
        escaped += "\\\"";
        break;
      case '\\':
        escaped += "\\\\";
        break;
      case '\n':
        escaped += "\\n";
        break;
      case '\r':
        escaped += "\\r";
        break;
      default:
        escaped.push_back(c);
    }
  }
  return "{\"error\":\"" + escaped + "\"}";
}

supercharm::net::HttpServerResponse daemon_handler(
    const std::shared_ptr<DaemonState>& state,
    const supercharm::net::HttpRequest& request) {
  supercharm::net::HttpServerResponse response;
  if (request.path == "/v1/health") {
    if (request.method != "GET") {
      response.status_code = 405;
      response.headers["Allow"] = "GET";
      response.body =
          json_error_body("method not allowed for /v1/health: got " +
                          request.method + "; supported method: GET");
      return response;
    }
    response.status_code = 200;
    response.content_type = "application/json";
    response.body = "{\"status\":\"ok\",\"version\":\"" +
                    std::string(supercharm::version()) +
                    "\",\"sample_rate\":16000}";
    return response;
  }
  if (request.path == "/v1/synthesize") {
    if (request.method != "POST") {
      response.status_code = 405;
      response.headers["Allow"] = "POST";
      response.body =
          json_error_body("method not allowed for /v1/synthesize: got " +
                          request.method + "; supported method: POST");
      return response;
    }
    if (!state->auth_token.empty()) {
      const auto auth = request.headers.find("authorization");
      const std::string expected = "Bearer " + state->auth_token;
      if (auth == request.headers.end() || auth->second != expected) {
        response.status_code = 401;
        response.headers["WWW-Authenticate"] = "Bearer";
        response.body =
            json_error_body("unauthorized: missing or invalid Bearer token");
        return response;
      }
    }
    std::string error;
    auto synth_request =
        supercharm::engine::parse_synthesis_request_json(request.body, &error);
    if (!synth_request.has_value()) {
      response.status_code = 400;
      response.body = json_error_body(error);
      return response;
    }
    const size_t device_index =
        state->next_device.fetch_add(1, std::memory_order_relaxed) %
        state->devices.size();
    const DaemonDevice& device = state->devices[device_index];
    auto result = supercharm::engine::synthesize(*synth_request,
                                                 state->voicebank,
                                                 *device.vocal_model,
                                                 *device.fricative_model,
                                                 &error);
    if (!result.has_value()) {
      response.status_code = 400;
      response.body = json_error_body(error);
      return response;
    }
    std::ostringstream wav;
    if (!supercharm::io::write_wav_mono16(
            wav,
            result->samples,
            static_cast<uint32_t>(result->sample_rate),
            &error)) {
      response.status_code = 500;
      response.body = json_error_body(error);
      return response;
    }
    response.status_code = 200;
    response.content_type = "audio/wav";
    response.headers["X-SuperCharm-Sample-Rate"] =
        std::to_string(static_cast<uint32_t>(result->sample_rate));
    response.headers["X-SuperCharm-Samples"] =
        std::to_string(result->samples.size());
    response.body = wav.str();
    return response;
  }
  response.status_code = 404;
  response.body = json_error_body(
      "not found: " + request.method + " " + request.path +
      "; supported endpoints: GET /v1/health, POST /v1/synthesize");
  return response;
}

int run_daemon(const CliOptions& options) {
  if (options.voicebank_dir.empty() || options.vocal_model_path.empty() ||
      options.fricative_model_path.empty()) {
    throw std::invalid_argument(
        "backend daemon requires --voicebank, --vocal-model, and "
        "--fricative-model");
  }
  if (options.use_tls) {
    std::cerr << "error: built-in TLS server support is not implemented yet; "
              << "terminate TLS at a reverse proxy or use loopback/trusted LAN "
                 "HTTP\n";
    return 1;
  }
  const bool loopback = is_loopback_host(options.host);
  const std::string token = load_auth_token(options);
  if (!loopback) {
    if (token.empty() && !options.allow_insecure_remote) {
      std::cerr << "error: refusing to bind daemon to non-loopback address \""
                << options.host
                << "\" without authentication; provide --auth-token-file "
                   "<path> or set SUPERCHARM_AUTH_TOKEN, or pass "
                   "--allow-insecure-remote for trusted LAN debugging\n";
      return 1;
    }
    if (!options.allow_insecure_remote) {
      std::cerr << "error: serving plain HTTP on non-loopback address \""
                << options.host
                << "\" requires --allow-insecure-remote because built-in TLS "
                   "is not implemented yet\n";
      return 1;
    }
    if (token.empty()) {
      std::cerr << "warning: binding to non-loopback address \"" << options.host
                << "\" without authentication because "
                   "--allow-insecure-remote was set\n";
    }
  }

  register_executable_backend_dir();
  ins::init();
  const auto devices = supercharm::engine::select_devices(options.device);
  auto state = std::make_shared<DaemonState>();
  state->options = options;
  state->auth_token = token;
  auto voicebank =
      supercharm::engine::loadVoicebankAssetsChecked(options.voicebank_dir);
  if (!voicebank.assets.has_value()) {
    std::cerr << "error: " << voicebank.error << "\n";
    return 1;
  }
  state->voicebank = std::move(*voicebank.assets);
  for (const ins::Place& place : devices) {
    DaemonDevice device;
    device.place = place;
    device.vocal_model =
        std::make_shared<supercharm::engine::CompactTimbreModel>(
            supercharm::engine::CompactTimbreModel::load(
                options.vocal_model_path, place));
    device.fricative_model =
        std::make_shared<supercharm::engine::CompactTimbreModel>(
            supercharm::engine::CompactTimbreModel::load(
                options.fricative_model_path, place));
    state->devices.push_back(std::move(device));
  }

  std::string device_summary;
  for (const auto& device : state->devices) {
    if (!device_summary.empty()) {
      device_summary += ",";
    }
    device_summary += supercharm::engine::place_to_string(device.place);
  }
  std::cout << "SuperCharm daemon listening on http://" << options.host << ":"
            << options.port << " (devices=" << device_summary
            << ", auth=" << (state->auth_token.empty() ? "disabled" : "bearer")
            << ")\n"
            << std::flush;

  supercharm::net::HttpServerOptions server_options;
  server_options.host = options.host;
  server_options.port = options.port;
  server_options.auth_token = state->auth_token;
  std::string error;
  if (!supercharm::net::run_http_server(
          server_options,
          [state](const supercharm::net::HttpRequest& request) {
            return daemon_handler(state, request);
          },
          &error)) {
    std::cerr << "error: " << error << "\n";
    return 1;
  }
  return 0;
}

void list_devices() {
  register_executable_backend_dir();
  ins::init();
  const std::string backend = ins::active_gpu_backend_name();
  std::cout << "active gpu backend: "
            << (backend.empty()
                    ? "none"
                    : backend + " " + ins::active_gpu_backend_version())
            << "\n";
  std::cout << "available devices:\n";
  for (const std::string& name : ins::get_available_device_strings()) {
    std::cout << "  " << name;
    if (name == "cpu") {
      std::cout << " (" << ins::device_name(ins::DeviceKind::CPU, 0) << ")";
    } else if (name.rfind("gpu:", 0) == 0) {
      const int index = std::stoi(name.substr(4));
      const ins::DeviceMemoryInfo memory =
          ins::device_memory_info(ins::DeviceKind::GPU, index);
      std::cout << " (" << ins::device_name(ins::DeviceKind::GPU, index) << ", "
                << (memory.total / (1024ULL * 1024ULL)) << " MiB)";
    }
    std::cout << "\n";
  }
}

}  // namespace

int main(int argc, char** argv) {
  try {
    const CliOptions options = parse_args(argc, argv);
    if (options.show_help) {
      print_usage(std::cout);
      return 0;
    }
    if (options.show_version) {
      std::cout << "SuperCharm " << supercharm::version() << "\n";
      return 0;
    }
    if (options.list_devices) {
      list_devices();
      return 0;
    }
    if (options.synthesize) {
      return run_synthesize(options);
    }
    if (options.backend_daemon) {
      return run_daemon(options);
    }
    if (options.client && !options.resampler) {
      return run_client(options);
    }
    if (options.resampler) {
      if (options.client) {
        std::cerr << "error: resampler client mode is not implemented yet\n";
      } else {
        std::cerr << "error: resampler mode is not implemented yet\n";
      }
      return 2;
    }
    print_usage(std::cout);
    return 2;
  } catch (const std::exception& error) {
    std::cerr << "error: " << error.what() << "\n";
    return 2;
  }
}
