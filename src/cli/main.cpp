#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "insight/init.h"
#include "supercharm/core/version.h"
#include "supercharm/engine/device_selection.h"

namespace {

struct CliOptions {
  bool show_help = false;
  bool show_version = false;
  bool list_devices = false;
  bool resampler = false;
  bool client = false;
  bool backend_daemon = false;
  std::string host = "127.0.0.1";
  int port = 8693;
  std::string device = "auto";
  std::string auth_token_file;
  std::string assets_dir;
  std::string manifest;
  std::vector<std::string> positional;
};

void print_usage(std::ostream& out) {
  out << "SuperCharm " << supercharm::version() << "\n\n"
      << "Usage:\n"
      << "  SuperCharm.exe --version\n"
      << "  SuperCharm.exe --list-devices\n"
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
      << "  --manifest <path>            Override the asset manifest path\n";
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
