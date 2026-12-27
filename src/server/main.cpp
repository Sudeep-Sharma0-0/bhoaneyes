/**
 * @file main.cpp
 * @brief Backend executable: configure and run the gRPC server.
 */

#include "server/batch_store.h"
#include "server/session_manager.h"
#include "server/telemetry_service.h"

#include "skeleton_telemetry.grpc.pb.h"

#include <grpcpp/grpcpp.h>

#include <csignal>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>

namespace {

grpc::Server *g_server = nullptr;

void HandleSignal(int) {
  if (g_server != nullptr)
    g_server->Shutdown();
}

struct Options {
  std::string listen = "0.0.0.0:50051";
  std::string database = "data/batches.db";
  std::string devices = "config/devices.conf";
  bool require_signature = true;
};

void PrintUsage() {
  std::cout
      << "Usage: bhoaneyes_backend [options]\n"
      << "\n"
      << "  --listen ADDR           bind address (default 0.0.0.0:50051)\n"
      << "  --db FILE               SQLite path (default data/batches.db)\n"
      << "  --devices FILE          registry (default config/devices.conf)\n"
      << "  --require-signature N   1 or 0 (default 1)\n";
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
    } else if (arg == "--listen") {
      if (!value(&options->listen))
        return false;
    } else if (arg == "--db") {
      if (!value(&options->database))
        return false;
    } else if (arg == "--devices") {
      if (!value(&options->devices))
        return false;
    } else if (arg == "--require-signature") {
      std::string text;
      if (!value(&text))
        return false;
      options->require_signature = text != "0";
    } else {
      *error = "unknown option: " + arg;
      return false;
    }
  }
  return true;
}

} // namespace

int main(int argc, char **argv) {
  using namespace bhoaneyes::server;

  Options options;
  std::string error;
  if (!ParseOptions(argc, argv, &options, &error)) {
    std::cerr << "parsing error: " << error << "\n";
    PrintUsage();
    return 2;
  }

  SessionManager sessions;
  if (!sessions.LoadRegistry(options.devices, &error)) {
    std::cerr << "registry error: " << error << "\n";
    return 1;
  }

  BatchStore store(options.database);
  if (!store.Open(&error)) {
    std::cerr << "storage error: " << error << "\n";
    return 1;
  }

  ServiceConfig config;
  config.require_signature = options.require_signature;

  TelemetryService service(&sessions, &store, config);

  grpc::ServerBuilder builder;
  builder.AddListeningPort(options.listen, grpc::InsecureServerCredentials());
  builder.RegisterService(&service);

  std::unique_ptr<grpc::Server> server = builder.BuildAndStart();
  if (!server) {
    std::cerr << "error: cannot start gRPC server on " << options.listen
              << "\n";
    return 1;
  }

  g_server = server.get();
  std::signal(SIGINT, HandleSignal);
  std::signal(SIGTERM, HandleSignal);

  std::cout << std::unitbuf;
  std::cout << "[backend] listening on " << options.listen << "\n"
            << "[backend] database=" << options.database
            << " devices=" << options.devices
            << " require_signature=" << (config.require_signature ? 1 : 0)
            << "\n";

  server->Wait();
  g_server = nullptr;
  store.Close();
  return 0;
}
