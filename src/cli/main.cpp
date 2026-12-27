#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include "insight/init.h"
#include "supercharm/core/version.h"
#include "supercharm/engine/assets.h"
#include "supercharm/engine/device_batcher.h"
#include "supercharm/engine/device_selection.h"
#include "supercharm/engine/fricative_timbre_generator.h"
#include "supercharm/engine/json.h"
#include "supercharm/engine/resampler.h"
#include "supercharm/engine/synthesis.h"
#include "supercharm/engine/synthesis_json.h"
#include "supercharm/engine/timbre_model.h"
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
  supercharm::engine::ComputeDtype dtype =
      supercharm::engine::ComputeDtype::F64;
  std::string auth_token_file;
  std::string tls_cert;
  std::string tls_key;
  std::string voicebank_dir;
  std::string voicebank_manifest;
  std::string output_path;
  int scheduler_window_ms = 2;
  int micro_batch_window_ms = 1;
  int workers_per_device = 2;
  int idle_exit_seconds = 0;
  bool resampler_only = false;
  std::vector<std::string> positional;
};

void print_usage(std::ostream& out) {
  out << "SuperCharm " << supercharm::version() << "\n\n"
      << "Usage:\n"
      << "  SuperCharm.exe --version\n"
      << "  SuperCharm.exe --list-devices\n"
      << "  SuperCharm.exe --synthesize --voicebank <dir> \\\n"
      << "      --output <out.wav | ->\n"
      << "      (reads a supercharm-synthesis-request-v1 JSON payload from "
         "stdin; timbre curves are included as \"timbre\")\n"
      << "  SuperCharm.exe --client --host 127.0.0.1 --port 8693 "
         "--output <out.wav | ->\n"
      << "      (sends the stdin JSON payload to a running daemon)\n"
      << "  SuperCharm.exe --resampler <arguments...>\n"
      << "  SuperCharm.exe --resampler --client --host 127.0.0.1 --port 8693 "
         "<arguments...>\n"
      << "  SuperCharm.exe --backend-daemon --host 127.0.0.1 --port 8693 "
         "--device auto \\\n"
      << "      --voicebank <dir>\n\n"
      << "Options:\n"
      << "  --host <address>             Daemon bind or client target address "
         "(default 127.0.0.1)\n"
      << "  --port <port>                Daemon or client port (default 8693)\n"
      << "  --device <spec>              auto | gpu | gpu:N | cpu:0 (default "
         "auto)\n"
      << "  --dtype <f32|f64>            Compute precision for synthesis "
         "(default f64)\n"
      << "  --scheduler-window-ms <ms>   Daemon request batching window in "
         "milliseconds (default 2)\n"
      << "  --micro-batch-window-ms <ms> Per-device response batch window in "
         "milliseconds (default 1)\n"
      << "  --workers-per-device <n>     Synthesis workers per device "
         "(default 2)\n"
      << "  --resampler-only             Daemon mode without synthesis "
         "voicebanks (resampler endpoint only)\n"
      << "  --idle-exit-seconds <n>      Exit daemon after n idle seconds "
         "(0 disables, default 0)\n"
      << "  --auth-token-file <path>     Read a remote authentication token "
         "from a file\n"
      << "  --allow-insecure-remote      Allow plain HTTP on a non-loopback "
         "address\n"
      << "  --tls                        Use HTTPS for client requests or "
         "daemon serving\n"
      << "  --tls-cert <cert.pem>        TLS certificate path\n"
      << "  --tls-key <key.pem>          TLS private key path\n"
      << "  --voicebank <dir>            Voicebank asset directory\n"
      << "  --voicebank-manifest <path>  JSON manifest listing multiple named "
         "voicebanks\n"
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
    } else if (arg == "--voicebank-manifest") {
      options.voicebank_manifest = require_value(argc, argv, i, arg);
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
    } else if (arg == "--dtype") {
      const std::string value = require_value(argc, argv, i, arg);
      if (value == "f64") {
        options.dtype = supercharm::engine::ComputeDtype::F64;
      } else if (value == "f32") {
        options.dtype = supercharm::engine::ComputeDtype::F32;
      } else {
        throw std::invalid_argument("invalid --dtype value \"" + value +
                                    "\"; supported values: f32, f64");
      }
    } else if (arg == "--scheduler-window-ms") {
      const std::string value = require_value(argc, argv, i, arg);
      size_t consumed = 0;
      int window = 0;
      try {
        window = std::stoi(value, &consumed);
      } catch (const std::exception&) {
        throw std::invalid_argument(
            "invalid --scheduler-window-ms value \"" + value +
            "\"; expected an integer in the range 0-1000");
      }
      if (consumed != value.size() || window < 0 || window > 1000) {
        throw std::invalid_argument(
            "invalid --scheduler-window-ms value \"" + value +
            "\"; expected an integer in the range 0-1000");
      }
      options.scheduler_window_ms = window;
    } else if (arg == "--micro-batch-window-ms") {
      const std::string value = require_value(argc, argv, i, arg);
      size_t consumed = 0;
      int window = 0;
      try {
        window = std::stoi(value, &consumed);
      } catch (const std::exception&) {
        throw std::invalid_argument(
            "invalid --micro-batch-window-ms value \"" + value +
            "\"; expected an integer in the range 0-100");
      }
      if (consumed != value.size() || window < 0 || window > 100) {
        throw std::invalid_argument(
            "invalid --micro-batch-window-ms value \"" + value +
            "\"; expected an integer in the range 0-100");
      }
      options.micro_batch_window_ms = window;
    } else if (arg == "--workers-per-device") {
      const std::string value = require_value(argc, argv, i, arg);
      size_t consumed = 0;
      int workers = 0;
      try {
        workers = std::stoi(value, &consumed);
      } catch (const std::exception&) {
        throw std::invalid_argument(
            "invalid --workers-per-device value \"" + value +
            "\"; expected an integer in the range 1-64");
      }
      if (consumed != value.size() || workers < 1 || workers > 64) {
        throw std::invalid_argument(
            "invalid --workers-per-device value \"" + value +
            "\"; expected an integer in the range 1-64");
      }
      options.workers_per_device = workers;
    } else if (arg == "--auth-token-file") {
      options.auth_token_file = require_value(argc, argv, i, arg);
    } else if (arg == "--resampler-only") {
      options.resampler_only = true;
    } else if (arg == "--idle-exit-seconds") {
      const std::string value = require_value(argc, argv, i, arg);
      size_t consumed = 0;
      int seconds = 0;
      try {
        seconds = std::stoi(value, &consumed);
      } catch (const std::exception&) {
        throw std::invalid_argument(
            "invalid --idle-exit-seconds value \"" + value +
            "\"; expected an integer in the range 0-86400");
      }
      if (consumed != value.size() || seconds < 0 || seconds > 86400) {
        throw std::invalid_argument(
            "invalid --idle-exit-seconds value \"" + value +
            "\"; expected an integer in the range 0-86400");
      }
      options.idle_exit_seconds = seconds;
    } else if (!arg.empty() && arg.rfind("--", 0) == 0) {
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

bool read_binary_file(const std::string& path,
                      std::vector<uint8_t>* out,
                      std::string* error) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    if (error) {
      *error = "unable to open input file \"" + path +
               "\": file does not exist or is not readable";
    }
    return false;
  }
  std::ostringstream buffer;
  buffer << file.rdbuf();
  if (!file.good() && !file.eof()) {
    if (error) {
      *error = "failed while reading input file \"" + path + "\"";
    }
    return false;
  }
  const std::string bytes = buffer.str();
  out->assign(bytes.begin(), bytes.end());
  return true;
}

bool write_binary_file(const std::string& path,
                       const std::string& data,
                       const std::string& description,
                       std::string* error) {
  if (path == "nul" || path == "NUL" || path == "/dev/null") {
    return true;
  }
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file) {
    if (error) {
      *error = "unable to open " + description + " file \"" + path +
               "\" for writing";
    }
    return false;
  }
  file.write(data.data(), static_cast<std::streamsize>(data.size()));
  file.close();
  if (!file) {
    if (error) {
      *error = "failed while writing " + description + " file \"" + path + "\"";
    }
    return false;
  }
  return true;
}

struct VoicebankBankConfig {
  std::string name;
  std::string voicebank_dir;
};

bool load_voicebank_manifest(const std::string& path,
                             std::vector<VoicebankBankConfig>* banks,
                             std::string* error) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    if (error) {
      *error = "unable to open voicebank manifest \"" + path +
               "\": file does not exist or is not readable";
    }
    return false;
  }
  std::string text((std::istreambuf_iterator<char>(file)),
                   std::istreambuf_iterator<char>());
  bool ok = false;
  const supercharm::engine::Jv root =
      supercharm::engine::JParser::parse(text, ok);
  if (!ok || root.t != supercharm::engine::Jv::OBJ) {
    if (error) {
      *error =
          "invalid voicebank manifest \"" + path + "\": expected a JSON object";
    }
    return false;
  }
  const supercharm::engine::Jv* format = root.get("format");
  if (!format || format->t != supercharm::engine::Jv::STR ||
      format->s != "supercharm-voicebank-manifest-v1") {
    if (error) {
      *error = "invalid voicebank manifest \"" + path +
               "\": field \"format\" must be "
               "\"supercharm-voicebank-manifest-v1\"";
    }
    return false;
  }
  const supercharm::engine::Jv* entries = root.get("banks");
  if (!entries || entries->t != supercharm::engine::Jv::ARR ||
      entries->a.empty()) {
    if (error) {
      *error = "invalid voicebank manifest \"" + path +
               "\": field \"banks\" must be a non-empty array";
    }
    return false;
  }
  banks->clear();
  for (std::size_t i = 0; i < entries->a.size(); ++i) {
    const supercharm::engine::Jv& entry = entries->a[i];
    const std::string prefix = "voicebank manifest \"" + path +
                               "\" field \"banks[" + std::to_string(i) + "]\"";
    if (entry.t != supercharm::engine::Jv::OBJ) {
      if (error) {
        *error = prefix + ": expected an object";
      }
      return false;
    }
    const auto read_field = [&](const char* key, std::string& out) {
      const supercharm::engine::Jv* value = entry.get(key);
      if (!value || value->t != supercharm::engine::Jv::STR ||
          value->s.empty()) {
        if (error) {
          *error = prefix + "." + key + ": expected a non-empty string";
        }
        return false;
      }
      out = value->s;
      return true;
    };
    VoicebankBankConfig config;
    if (!read_field("name", config.name) ||
        !read_field("voicebank", config.voicebank_dir)) {
      return false;
    }
    for (const auto& existing : *banks) {
      if (existing.name == config.name) {
        if (error) {
          *error = prefix + ".name: duplicate voicebank name \"" + config.name +
                   "\"; names must be unique";
        }
        return false;
      }
    }
    banks->push_back(std::move(config));
  }
  return true;
}

bool select_voicebank(const std::vector<VoicebankBankConfig>& banks,
                      const std::string& requested,
                      std::size_t* index,
                      std::string* error) {
  if (banks.empty()) {
    if (error) {
      *error = "no voicebanks are configured";
    }
    return false;
  }
  if (requested.empty()) {
    *index = 0;
    return true;
  }
  for (std::size_t i = 0; i < banks.size(); ++i) {
    if (banks[i].name == requested) {
      *index = i;
      return true;
    }
  }
  std::string available;
  for (const auto& bank : banks) {
    if (!available.empty()) {
      available += ", ";
    }
    available += bank.name;
  }
  if (error) {
    *error = "unsupported voicebank \"" + requested +
             "\"; available voicebanks: " + available;
  }
  return false;
}

std::string executable_path() {
#ifdef _WIN32
  char buffer[MAX_PATH] = {};
  const DWORD length = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return {};
  }
  return std::string(buffer, length);
#else
  char buffer[4096] = {};
  const ssize_t length = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
  if (length <= 0) {
    return {};
  }
  return std::string(buffer, static_cast<size_t>(length));
#endif
}

void register_executable_backend_dir() {
  const std::string path = executable_path();
  if (path.empty()) {
    return;
  }
  const std::size_t separator = path.find_last_of("\\/");
  if (separator != std::string::npos) {
    ins::add_backend_search_path(path.substr(0, separator));
  }
}

bool spawn_detached_resampler_daemon(const std::string& host,
                                     int port,
                                     std::string* error) {
  const std::string exe = executable_path();
  if (exe.empty()) {
    if (error) {
      *error = "unable to locate the SuperCharm executable for auto-start";
    }
    return false;
  }
  const std::string port_text = std::to_string(port);
#ifdef _WIN32
  std::string command_line = "\"" + exe +
                             "\" --backend-daemon --resampler-only "
                             "--idle-exit-seconds 300 --host " +
                             host + " --port " + port_text;
  std::vector<char> mutable_command(command_line.begin(), command_line.end());
  mutable_command.push_back('\0');
  STARTUPINFOA startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  SECURITY_ATTRIBUTES attributes{};
  attributes.nLength = sizeof(attributes);
  attributes.bInheritHandle = TRUE;
  HANDLE null_device = CreateFileA("NUL",
                                   GENERIC_READ | GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   &attributes,
                                   OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL,
                                   nullptr);
  BOOL inherit = FALSE;
  if (null_device != INVALID_HANDLE_VALUE) {
    startup.dwFlags |= STARTF_USESTDHANDLES;
    startup.hStdInput = null_device;
    startup.hStdOutput = null_device;
    startup.hStdError = null_device;
    inherit = TRUE;
  }
  const BOOL launched = CreateProcessA(exe.c_str(),
                                       mutable_command.data(),
                                       nullptr,
                                       nullptr,
                                       inherit,
                                       CREATE_NO_WINDOW,
                                       nullptr,
                                       nullptr,
                                       &startup,
                                       &process);
  const DWORD launch_error = launched ? 0 : GetLastError();
  if (null_device != INVALID_HANDLE_VALUE) {
    CloseHandle(null_device);
  }
  if (!launched) {
    if (error) {
      *error = "failed to auto-start SuperCharm daemon: Win32 error " +
               std::to_string(launch_error);
    }
    return false;
  }
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return true;
#else
  const pid_t pid = fork();
  if (pid < 0) {
    if (error) {
      *error = std::string("failed to auto-start SuperCharm daemon: fork: ") +
               std::strerror(errno);
    }
    return false;
  }
  if (pid == 0) {
    setsid();
    const int null_device = open("/dev/null", O_RDWR);
    if (null_device >= 0) {
      dup2(null_device, STDIN_FILENO);
      dup2(null_device, STDOUT_FILENO);
      dup2(null_device, STDERR_FILENO);
      if (null_device > STDERR_FILENO) {
        close(null_device);
      }
    }
    execl(exe.c_str(),
          exe.c_str(),
          "--backend-daemon",
          "--resampler-only",
          "--idle-exit-seconds",
          "300",
          "--host",
          host.c_str(),
          "--port",
          port_text.c_str(),
          static_cast<char*>(nullptr));
    _exit(127);
  }
  return true;
#endif
}

bool is_loopback_host(const std::string& host);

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
  require_option(options.output_path, "--output");
  std::string error;
  std::vector<VoicebankBankConfig> bank_configs;
  if (!options.voicebank_manifest.empty()) {
    if (!load_voicebank_manifest(
            options.voicebank_manifest, &bank_configs, &error)) {
      std::cerr << "error: " << error << "\n";
      return 1;
    }
  } else {
    require_option(options.voicebank_dir, "--voicebank");
    bank_configs.push_back(
        VoicebankBankConfig{"default", options.voicebank_dir});
  }

  const std::string payload = read_stdin_text();
  auto request =
      supercharm::engine::parse_synthesis_request_json(payload, &error);
  if (!request.has_value()) {
    std::cerr << "error: " << error << "\n";
    return 1;
  }
  std::size_t bank_index = 0;
  if (!select_voicebank(
          bank_configs, request->voicebank, &bank_index, &error)) {
    std::cerr << "error: " << error << "\n";
    return 1;
  }
  const VoicebankBankConfig& bank = bank_configs[bank_index];

  register_executable_backend_dir();
  ins::init();
  auto voicebank =
      supercharm::engine::loadVoicebankAssetsChecked(bank.voicebank_dir);
  if (!voicebank.assets.has_value()) {
    std::cerr << "error: " << voicebank.error << "\n";
    return 1;
  }
  const auto selected_devices =
      supercharm::engine::select_devices(options.device);
  const ins::Place place =
      selected_devices.empty() ? ins::CPUPlace(0) : selected_devices.front();
  const std::string fricative_source =
      supercharm::engine::resolve_fricative_source_path(bank.voicebank_dir);
  const auto fricative_model =
      supercharm::engine::TimbreModel::from_fricative_source(
          fricative_source, place, options.dtype);

  auto result = supercharm::engine::synthesize(
      *request, *voicebank.assets, nullptr, fricative_model, &error);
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

int run_resampler(const CliOptions& options) {
  std::string error;
  auto invocation =
      supercharm::engine::parse_resampler_args(options.positional, &error);
  if (!invocation.has_value()) {
    std::cerr << "error: " << error << "\n";
    return 1;
  }
  if (options.client) {
    std::vector<uint8_t> input_wav;
    if (!read_binary_file(invocation->input_path, &input_wav, &error)) {
      std::cerr << "error: " << error << "\n";
      return 1;
    }
    const std::string token = load_auth_token(options);
    const std::string payload = supercharm::engine::make_resampler_request_json(
        invocation->params, input_wav);
    supercharm::net::HttpClientOptions client_options;
    client_options.use_tls = options.use_tls;
    client_options.ca_file = options.tls_cert;
    auto response = supercharm::net::http_post_json(options.host,
                                                    options.port,
                                                    "/v1/resample",
                                                    payload,
                                                    token,
                                                    &error,
                                                    client_options);
    if (!response.has_value() && is_loopback_host(options.host) &&
        !options.use_tls) {
      std::string start_error;
      if (spawn_detached_resampler_daemon(
              options.host, options.port, &start_error)) {
        for (int attempt = 0; attempt < 50 && !response.has_value();
             ++attempt) {
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
          response = supercharm::net::http_post_json(options.host,
                                                     options.port,
                                                     "/v1/resample",
                                                     payload,
                                                     token,
                                                     &error,
                                                     client_options);
        }
      } else if (error.empty()) {
        error = start_error;
      }
    }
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
    if (!write_binary_file(
            invocation->output_path, response->body, "WAV", &error)) {
      std::cerr << "error: " << error << "\n";
      return 1;
    }
    return 0;
  }

  supercharm::io::WavData wav;
  if (!supercharm::io::read_wav_file(invocation->input_path, &wav, &error)) {
    std::cerr << "error: " << error << "\n";
    return 1;
  }
  auto rendered = supercharm::engine::render_resampler(
      wav.samples, wav.sample_rate, invocation->params, &error);
  if (!rendered.has_value()) {
    std::cerr << "error: " << error << "\n";
    return 1;
  }
  if (invocation->output_path == "nul" || invocation->output_path == "NUL" ||
      invocation->output_path == "/dev/null") {
    return 0;
  }
  if (!supercharm::io::write_wav_mono16(invocation->output_path,
                                        rendered->samples,
                                        rendered->sample_rate,
                                        &error)) {
    std::cerr << "error: " << error << "\n";
    return 1;
  }
  return 0;
}

int run_client(const CliOptions& options) {
  if (options.output_path.empty()) {
    throw std::invalid_argument(
        "missing required --output option for --client (use - for stdout)");
  }
  const std::string token = load_auth_token(options);
  const std::string payload = read_stdin_text();
  std::string error;
  supercharm::net::HttpClientOptions client_options;
  client_options.use_tls = options.use_tls;
  client_options.ca_file = options.tls_cert;
  auto response = supercharm::net::http_post_json(options.host,
                                                  options.port,
                                                  "/v1/synthesize",
                                                  payload,
                                                  token,
                                                  &error,
                                                  client_options);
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

struct DaemonBank {
  std::string name;
  supercharm::engine::VoicebankAssets voicebank;
};

struct DaemonJob {
  supercharm::engine::SynthesisRequest request;
  std::size_t bank_index = 0;
  std::mutex mutex;
  std::condition_variable cv;
  bool completed = false;
  bool ok = false;
  supercharm::engine::SynthesisResult result;
  std::string error;
};

struct DaemonDevice {
  ins::Place place;
  supercharm::engine::ComputeDtype dtype =
      supercharm::engine::ComputeDtype::F64;
  std::vector<std::shared_ptr<const supercharm::engine::TimbreModel>>
      fricative_models;
  std::mutex mutex;
  std::condition_variable cv;
  std::deque<std::shared_ptr<DaemonJob>> queue;
  std::vector<std::thread> workers;
  std::unique_ptr<supercharm::engine::DeviceBatcher> batcher;
  std::atomic<int64_t> load{0};
  std::mutex vocal_models_mutex;
  using VocalModel = std::shared_ptr<const supercharm::engine::TimbreModel>;
  std::mutex recording_mutex;
  supercharm::engine::RecordedTimbre recording;
  VocalModel recording_model;
  std::map<uint64_t, VocalModel> vocal_models;
  std::map<uint64_t, std::shared_future<VocalModel>> generating;
  std::deque<uint64_t> vocal_model_lru;
};

// Four compact 504-band models occupy about as much as two padded models.
constexpr std::size_t kMaxCachedVocalModels = 4;

struct DaemonState {
  CliOptions options;
  std::string auth_token;
  std::vector<DaemonBank> banks;
  std::vector<std::unique_ptr<DaemonDevice>> devices;
  std::atomic<bool> stop{false};
  std::mutex schedule_mutex;
  std::condition_variable schedule_cv;
  std::deque<std::shared_ptr<DaemonJob>> pending_jobs;
  std::thread scheduler_thread;
};

int64_t estimate_job_units(
    const supercharm::engine::SynthesisRequest& request) {
  const double units =
      (request.total_seconds > 0.0 ? request.total_seconds : 0.0) * 1000.0 +
      static_cast<double>(request.notes.size()) * 50.0;
  const int64_t rounded = static_cast<int64_t>(std::llround(units));
  return rounded > 0 ? rounded : 1;
}

void start_daemon_workers(const std::shared_ptr<DaemonState>& state) {
  state->scheduler_thread = std::thread([state]() {
    const auto window =
        std::chrono::milliseconds(state->options.scheduler_window_ms);
    for (;;) {
      std::vector<std::shared_ptr<DaemonJob>> batch;
      {
        std::unique_lock<std::mutex> lock(state->schedule_mutex);
        if (state->pending_jobs.empty()) {
          state->schedule_cv.wait(lock, [&] {
            return state->stop.load() || !state->pending_jobs.empty();
          });
          if (state->stop.load() && state->pending_jobs.empty()) {
            return;
          }
        }
        if (state->options.scheduler_window_ms > 0) {
          state->schedule_cv.wait_for(
              lock, window, [&] { return state->stop.load(); });
        }
        while (!state->pending_jobs.empty()) {
          batch.push_back(state->pending_jobs.front());
          state->pending_jobs.pop_front();
        }
      }
      for (const auto& job : batch) {
        DaemonDevice* chosen = nullptr;
        int64_t best_load = 0;
        for (const auto& device : state->devices) {
          const int64_t load = device->load.load(std::memory_order_relaxed);
          if (chosen == nullptr || load < best_load) {
            chosen = device.get();
            best_load = load;
          }
        }
        if (chosen == nullptr) {
          std::lock_guard<std::mutex> lock(job->mutex);
          job->error =
              "daemon has no available synthesis device; check --device";
          job->completed = true;
          job->cv.notify_all();
          continue;
        }
        chosen->load.fetch_add(estimate_job_units(job->request),
                               std::memory_order_relaxed);
        {
          std::lock_guard<std::mutex> lock(chosen->mutex);
          chosen->queue.push_back(job);
        }
        chosen->cv.notify_one();
      }
    }
  });

  for (const auto& device_ptr : state->devices) {
    DaemonDevice* device = device_ptr.get();
    auto* batcher = device->batcher.get();
    supercharm::engine::TimbreResponseEvaluator evaluator =
        [batcher](const supercharm::engine::TimbreModel& model,
                  const ins::RowDotBatch<double>& batch) {
          return batcher->submit(model, batch);
        };
    const int worker_count = (std::max)(1, state->options.workers_per_device);
    for (int worker_index = 0; worker_index < worker_count; ++worker_index) {
      device->workers.emplace_back([state, device, evaluator]() {
        for (;;) {
          std::shared_ptr<DaemonJob> job;
          {
            std::unique_lock<std::mutex> lock(device->mutex);
            device->cv.wait(lock, [&] {
              return state->stop.load() || !device->queue.empty();
            });
            if (device->queue.empty()) {
              if (state->stop.load()) {
                return;
              }
              continue;
            }
            job = device->queue.front();
            device->queue.pop_front();
          }
          std::optional<supercharm::engine::SynthesisResult> result;
          std::string error;
          try {
            const auto& bank = state->banks[job->bank_index];
            std::shared_ptr<const supercharm::engine::TimbreModel> vocal_model;
            if (job->request.recorded_timbre) {
              // Keep one recording per device. Concurrent rows share the
              // matrix while their requests retain the original source.
              std::lock_guard<std::mutex> lock(device->recording_mutex);
              const auto& source = *job->request.recorded_timbre;
              if (!device->recording_model ||
                  device->recording.sample_rate != source.sample_rate ||
                  device->recording.frame_size != source.frame_size ||
                  device->recording.reference_hz != source.reference_hz ||
                  device->recording.bins != source.bins ||
                  device->recording.peaks != source.peaks ||
                  device->recording.knots != source.knots ||
                  device->recording.thickness != source.thickness ||
                  device->recording.shaping != source.shaping ||
                  device->recording.regions != source.regions ||
                  device->recording.samples != source.samples) {
                auto model = std::make_shared<supercharm::engine::TimbreModel>(
                    supercharm::engine::TimbreModel::from_recording(
                        source, device->place));
                auto copy = source;
                device->recording = std::move(copy);
                device->recording_model = std::move(model);
              }
              vocal_model = device->recording_model;
            } else if (job->request.vocal_timbre.has_value()) {
              const uint64_t key = supercharm::engine::timbre_curves_checksum(
                  *job->request.vocal_timbre);
              const auto mark_recent = [device](uint64_t cached_key) {
                auto lru_it = std::find(device->vocal_model_lru.begin(),
                                        device->vocal_model_lru.end(),
                                        cached_key);
                if (lru_it != device->vocal_model_lru.end()) {
                  device->vocal_model_lru.erase(lru_it);
                }
                device->vocal_model_lru.push_back(cached_key);
              };
              std::shared_future<DaemonDevice::VocalModel> pending;
              std::optional<std::promise<DaemonDevice::VocalModel>> producer;
              {
                std::lock_guard<std::mutex> lock(device->vocal_models_mutex);
                const auto cached = device->vocal_models.find(key);
                const auto active = device->generating.find(key);
                if (cached != device->vocal_models.end()) {
                  vocal_model = cached->second;
                  mark_recent(key);
                } else if (active != device->generating.end()) {
                  pending = active->second;
                } else {
                  producer.emplace();
                  device->generating.emplace(key,
                                             producer->get_future().share());
                }
              }
              // Never wait or generate under the cache lock. Different timbres
              // may build concurrently, identical requests share one result.
              if (pending.valid()) {
                vocal_model = pending.get();
              } else if (producer) {
                try {
                  vocal_model =
                      std::make_shared<supercharm::engine::TimbreModel>(
                          supercharm::engine::TimbreModel::from_timbre_curves(
                              *job->request.vocal_timbre,
                              device->place,
                              device->dtype));
                  std::lock_guard<std::mutex> lock(device->vocal_models_mutex);
                  while (device->vocal_models.size() >= kMaxCachedVocalModels) {
                    const uint64_t evicted = device->vocal_model_lru.front();
                    device->vocal_model_lru.pop_front();
                    device->vocal_models.erase(evicted);
                  }
                  device->vocal_model_lru.push_back(key);
                  device->vocal_models.emplace(key, vocal_model);
                  device->generating.erase(key);
                } catch (...) {
                  std::lock_guard<std::mutex> lock(device->vocal_models_mutex);
                  device->generating.erase(key);
                  producer->set_exception(std::current_exception());
                  throw;
                }
                producer->set_value(vocal_model);
              }
            }
            result = supercharm::engine::synthesize(
                job->request,
                bank.voicebank,
                vocal_model.get(),
                *device->fricative_models[job->bank_index],
                &error,
                &evaluator);
          } catch (const std::exception& exception) {
            error = exception.what();
          } catch (...) {
            error = "unknown synthesis error";
          }
          device->load.fetch_sub(estimate_job_units(job->request),
                                 std::memory_order_relaxed);
          {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->completed = true;
            if (result.has_value()) {
              job->ok = true;
              job->result = std::move(*result);
            } else {
              job->ok = false;
              job->error = error;
            }
          }
          job->cv.notify_all();
        }
      });
    }
  }
}

void stop_daemon_workers(const std::shared_ptr<DaemonState>& state) {
  state->stop.store(true);
  state->schedule_cv.notify_all();
  for (const auto& device : state->devices) {
    device->cv.notify_all();
  }
  if (state->scheduler_thread.joinable()) {
    state->scheduler_thread.join();
  }
  for (const auto& device : state->devices) {
    for (auto& worker : device->workers) {
      if (worker.joinable()) {
        worker.join();
      }
    }
  }
  for (const auto& device : state->devices) {
    if (device->batcher) {
      device->batcher->stop();
    }
  }
}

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
    if (state->banks.empty()) {
      response.status_code = 400;
      response.body = json_error_body(
          "daemon was started with --resampler-only and has no synthesis "
          "voicebank; start it with --voicebank or --voicebank-manifest");
      return response;
    }
    std::string error;
    auto synth_request =
        supercharm::engine::parse_synthesis_request_json(request.body, &error);
    if (!synth_request.has_value()) {
      response.status_code = 400;
      response.body = json_error_body(error);
      return response;
    }
    std::size_t bank_index = 0;
    if (!synth_request->voicebank.empty()) {
      bool found = false;
      for (std::size_t i = 0; i < state->banks.size(); ++i) {
        if (state->banks[i].name == synth_request->voicebank) {
          bank_index = i;
          found = true;
          break;
        }
      }
      if (!found) {
        std::string available;
        for (const auto& bank : state->banks) {
          if (!available.empty()) {
            available += ", ";
          }
          available += bank.name;
        }
        response.status_code = 400;
        response.body = json_error_body(
            "unsupported voicebank \"" + synth_request->voicebank +
            "\"; available voicebanks: " + available);
        return response;
      }
    }
    auto job = std::make_shared<DaemonJob>();
    job->request = std::move(*synth_request);
    job->bank_index = bank_index;
    {
      std::lock_guard<std::mutex> lock(state->schedule_mutex);
      state->pending_jobs.push_back(job);
    }
    state->schedule_cv.notify_one();
    {
      std::unique_lock<std::mutex> lock(job->mutex);
      job->cv.wait(lock, [&] { return job->completed; });
    }
    if (!job->ok) {
      response.status_code = 400;
      response.body = json_error_body(job->error);
      return response;
    }
    std::ostringstream wav;
    if (!supercharm::io::write_wav_mono16(
            wav,
            job->result.samples,
            static_cast<uint32_t>(job->result.sample_rate),
            &error)) {
      response.status_code = 500;
      response.body = json_error_body(error);
      return response;
    }
    response.status_code = 200;
    response.content_type = "audio/wav";
    response.headers["X-SuperCharm-Sample-Rate"] =
        std::to_string(static_cast<uint32_t>(job->result.sample_rate));
    response.headers["X-SuperCharm-Samples"] =
        std::to_string(job->result.samples.size());
    response.body = wav.str();
    return response;
  }
  if (request.path == "/v1/resample") {
    if (request.method != "POST") {
      response.status_code = 405;
      response.headers["Allow"] = "POST";
      response.body =
          json_error_body("method not allowed for /v1/resample: got " +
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
    auto parsed =
        supercharm::engine::parse_resampler_request_json(request.body, &error);
    if (!parsed.has_value()) {
      response.status_code = 400;
      response.body = json_error_body(error);
      return response;
    }
    const std::string wav_bytes(parsed->input_wav.begin(),
                                parsed->input_wav.end());
    supercharm::io::WavData wav;
    if (!supercharm::io::read_wav_bytes(wav_bytes, &wav, &error)) {
      response.status_code = 400;
      response.body = json_error_body(error);
      return response;
    }
    auto rendered = supercharm::engine::render_resampler(
        wav.samples, wav.sample_rate, parsed->params, &error);
    if (!rendered.has_value()) {
      response.status_code = 400;
      response.body = json_error_body(error);
      return response;
    }
    std::ostringstream wav_output;
    if (!supercharm::io::write_wav_mono16(
            wav_output, rendered->samples, rendered->sample_rate, &error)) {
      response.status_code = 500;
      response.body = json_error_body(error);
      return response;
    }
    response.status_code = 200;
    response.content_type = "audio/wav";
    response.headers["X-SuperCharm-Sample-Rate"] =
        std::to_string(rendered->sample_rate);
    response.headers["X-SuperCharm-Samples"] =
        std::to_string(rendered->samples.size());
    response.body = wav_output.str();
    return response;
  }
  response.status_code = 404;
  response.body = json_error_body(
      "not found: " + request.method + " " + request.path +
      "; supported endpoints: GET /v1/health, POST /v1/synthesize, "
      "POST /v1/resample");
  return response;
}

int run_daemon(const CliOptions& options) {
  std::vector<VoicebankBankConfig> bank_configs;
  std::string manifest_error;
  if (!options.resampler_only) {
    if (!options.voicebank_manifest.empty()) {
      if (!load_voicebank_manifest(
              options.voicebank_manifest, &bank_configs, &manifest_error)) {
        std::cerr << "error: " << manifest_error << "\n";
        return 1;
      }
    } else {
      if (options.voicebank_dir.empty()) {
        throw std::invalid_argument(
            "backend daemon requires --voicebank or --voicebank-manifest "
            "<path> (or pass --resampler-only)");
      }
      bank_configs.push_back(
          VoicebankBankConfig{"default", options.voicebank_dir});
    }
  }
  if (options.use_tls &&
      (options.tls_cert.empty() || options.tls_key.empty())) {
    std::cerr << "error: --tls on --backend-daemon requires --tls-cert "
                 "<cert.pem> and --tls-key <key.pem>\n";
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
    if (!options.use_tls && !options.allow_insecure_remote) {
      std::cerr << "error: serving plain HTTP on non-loopback address \""
                << options.host
                << "\" requires --tls with --tls-cert/--tls-key, or "
                   "--allow-insecure-remote for trusted LAN debugging\n";
      return 1;
    }
    if (!options.use_tls && token.empty()) {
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
  for (const auto& config : bank_configs) {
    auto voicebank =
        supercharm::engine::loadVoicebankAssetsChecked(config.voicebank_dir);
    if (!voicebank.assets.has_value()) {
      std::cerr << "error: voicebank \"" << config.name
                << "\": " << voicebank.error << "\n";
      return 1;
    }
    DaemonBank bank;
    bank.name = config.name;
    bank.voicebank = std::move(*voicebank.assets);
    state->banks.push_back(std::move(bank));
  }
  for (const ins::Place& place : devices) {
    auto device = std::make_unique<DaemonDevice>();
    device->place = place;
    device->dtype = options.dtype;
    for (const auto& config : bank_configs) {
      const std::string fricative_source =
          supercharm::engine::resolve_fricative_source_path(
              config.voicebank_dir);
      device->fricative_models.push_back(
          std::make_shared<supercharm::engine::TimbreModel>(
              supercharm::engine::TimbreModel::from_fricative_source(
                  fricative_source, place, options.dtype)));
    }
    device->batcher = std::make_unique<supercharm::engine::DeviceBatcher>(
        2048, options.micro_batch_window_ms);
    state->devices.push_back(std::move(device));
  }
  start_daemon_workers(state);

  std::string device_summary;
  for (const auto& device : state->devices) {
    if (!device_summary.empty()) {
      device_summary += ",";
    }
    device_summary += supercharm::engine::place_to_string(device->place);
  }
  std::cout << "SuperCharm daemon listening on "
            << (options.use_tls ? "https://" : "http://") << options.host << ":"
            << options.port << " (devices=" << device_summary
            << ", voicebanks=" << state->banks.size() << ", mode="
            << (options.resampler_only ? "resampler-only" : "synthesis")
            << ", auth=" << (state->auth_token.empty() ? "disabled" : "bearer")
            << ")\n"
            << std::flush;

  supercharm::net::HttpServerOptions server_options;
  server_options.host = options.host;
  server_options.port = options.port;
  server_options.auth_token = state->auth_token;
  server_options.use_tls = options.use_tls;
  server_options.tls_cert = options.tls_cert;
  server_options.tls_key = options.tls_key;
  server_options.idle_timeout_seconds = options.idle_exit_seconds;
  std::string error;
  const bool served = supercharm::net::run_http_server(
      server_options,
      [state](const supercharm::net::HttpRequest& request) {
        return daemon_handler(state, request);
      },
      &error);
  stop_daemon_workers(state);
  if (!served) {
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
      std::cout << "SuperCharm " << supercharm::version() << " (TLS: "
#ifdef SUPERCHARM_HAS_OPENSSL
                << "OpenSSL"
#else
                << "disabled"
#endif
                << ")\n";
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
    if (options.client && !options.resampler && options.positional.size() < 2) {
      return run_client(options);
    }
    if (options.resampler ||
        (!options.client && options.positional.size() >= 2)) {
      return run_resampler(options);
    }
    print_usage(std::cout);
    return 2;
  } catch (const std::exception& error) {
    std::cerr << "error: " << error.what() << "\n";
    return 2;
  }
}
