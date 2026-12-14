/**
 * @file keygen.cpp
 * @brief Generates an edge device UUID and Ed25519 key pair.
 */

#include "common/ed25519.h"
#include "common/hex.h"
#include "common/uuid.h"

#include <sys/stat.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

struct Options {
  std::string private_key_out = "keys/edge.key";
  std::string public_key_out = "keys/edge.pub";
  std::string registry_line_out = "config/devices.conf";
};

void PrintUsage() {
  std::cout << "Usage: bhoaneyes_keygen [options]\n"
            << "\n"
            << "  --private-key-out FILE   write the 64-char private key hex\n"
            << "  --registry-line-out FILE write '<device-id> <public-key>'\n"
            << "\n"
            << "Without options the identity is printed to stdout only.\n";
}

bool ParseOptions(int argc, char **argv, Options *options, std::string *error) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto value = [&](std::string *out) {
      if (i + 1 >= argc) {
        *error = "missing value for " + arg;
        return false;
      }
      *out = argv[++i];
      return true;
    };

    if (arg == "--help" || arg == "-h") {
      PrintUsage();
      std::exit(0);
    } else if (arg == "--private-key-out") {
      if (!value(&options->private_key_out))
        return false;
    } else if (arg == "--registry-line-out") {
      if (!value(&options->registry_line_out))
        return false;
    } else if (arg == "--public-key-out") {
      if (!value(&options->public_key_out))
        return false;
    } else {
      *error = "unknown option: " + arg;
      return false;
    }
  }
  return true;
}

bool WriteFile(const std::string &path, const std::string &content,
               bool private_file, bool append, std::string *error) {
  std::error_code ec;
  const std::filesystem::path fs_path(path);
  if (fs_path.has_parent_path()) {
    std::filesystem::create_directories(fs_path.parent_path(), ec);
    if (ec) {
      *error = "cannot create directory for " + path + ": " + ec.message();
      return false;
    }
  }

  const std::ios::openmode mode = append ? (std::ios::out | std::ios::app)
                                         : (std::ios::out | std::ios::trunc);
  std::ofstream file(path, mode);
  if (!file) {
    *error = "cannot write " + path;
    return false;
  }
  file << content;
  if (!file) {
    *error = "cannot write " + path;
    return false;
  }
  if (private_file) {
    chmod(path.c_str(), 0600);
  }
  return true;
}

} // namespace

int main(int argc, char **argv) {
  using namespace bhoaneyes::common;

  Options options;
  std::string error;
  if (!ParseOptions(argc, argv, &options, &error)) {
    std::cerr << "error: " << error << "\n";
    PrintUsage();
    return 2;
  }

  Key private_key{};
  Key public_key{};
  if (!GenerateEd25519KeyPair(&private_key, &public_key, &error)) {
    std::cerr << "error: " << error << "\n";
    return 1;
  }

  const std::string device_id = GenerateUuidV7();
  const std::string private_hex =
      HexEncode(private_key.data(), private_key.size());
  const std::string public_hex =
      HexEncode(public_key.data(), public_key.size());
  const std::string registry_line = device_id + " " + public_hex + "\n";

  if (!options.private_key_out.empty()) {
    if (!WriteFile(options.private_key_out, private_hex + "\n",
                   /*private_file=*/true, /*append=*/false, &error)) {
      std::cerr << "error: " << error << "\n";
      return 1;
    }
  }
  if (!options.public_key_out.empty()) {
    if (!WriteFile(options.public_key_out, public_hex + "\n",
                   /*private_file=*/false, /*append=*/false, &error)) {
      std::cerr << "error: " << error << "\n";
      return 1;
    }
  }
  if (!options.registry_line_out.empty()) {
    if (!WriteFile(options.registry_line_out, registry_line,
                   /*private_file=*/false, /*append=*/true, &error)) {
      std::cerr << "error: " << error << "\n";
      return 1;
    }
  }

  std::cout << "device_id   " << device_id << "\n"
            << "private_key " << private_hex << "\n"
            << "public_key  " << public_hex << "\n"
            << "registry    " << device_id << " " << public_hex << "\n";
  return 0;
}
