#include <cstdint>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "insight/init.h"
#include "supercharm/core/version.h"
#include "supercharm/engine/assets.h"
#include "supercharm/engine/compact_timbre_model.h"
#include "supercharm/engine/device_selection.h"
#include "supercharm/engine/synthesis.h"
#include "supercharm/engine/synthesis_json.h"
#include "supercharm/io/wav.h"

namespace {

struct CliOptions {
  bool show_help = false;
  bool show_version = false;
  bool list_devices = false;
  bool resampler = false;
  bool client = false;
  bool backend_daemon = false;
  bool synthesize = false;
  std::string host = "127.0.0.1";
  int port = 8693;
  std::string device = "auto";
  std::string auth_token_file;
  std::string assets_dir;
  std::string manifest;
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
      << "  SuperCharm.exe --resampler <arguments...>\n"
      << "  SuperCharm.exe --resampler --client --host 127.0.0.1 --port 8693 "
         "<arguments...>\n"
      << "  SuperCharm.exe --backend-daemon --host 127.0.0.1 --port 8693 "
         "--device auto\n\n"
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
      << "  --voicebank <dir>            Voicebank asset directory for "
         "--synthesize\n"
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
      // Parsed for CLI compatibility; transport is wired with the
      // daemon/client.
    } else if (arg == "--allow-insecure-remote") {
      // Parsed for CLI compatibility; transport is wired with the
      // daemon/client.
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
    } else if (arg == "--tls-cert" || arg == "--tls-key") {
      require_value(argc, argv, i, arg);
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

std::string read_stdin_text() {
  return std::string(std::istreambuf_iterator<char>(std::cin),
                     std::istreambuf_iterator<char>());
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

  ins::init();
  auto voicebank =
      supercharm::engine::loadVoicebankAssetsChecked(options.voicebank_dir);
  if (!voicebank.assets.has_value()) {
    std::cerr << "error: " << voicebank.error << "\n";
    return 1;
  }
  const auto vocal_model = supercharm::engine::CompactTimbreModel::load(
      options.vocal_model_path, ins::CPUPlace());
  const auto fricative_model = supercharm::engine::CompactTimbreModel::load(
      options.fricative_model_path, ins::CPUPlace());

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
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    if (!supercharm::io::write_wav_mono16(
            std::cout,
            result->samples,
            static_cast<uint32_t>(result->sample_rate),
            &error)) {
      std::cerr << "error: " << error << "\n";
      return 1;
    }
  } else {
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
  }
  return 0;
}

void list_devices() {
  ins::init();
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
      std::cerr << "error: backend daemon mode is not implemented yet\n";
      return 2;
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
