// SPDX-License-Identifier: GPL-3.0-or-later
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "platform/linux/config_file.h"
#include "platform/linux/console_demo.h"
#include "platform/linux/file_storage.h"
#include "platform/linux/kernel.h"
#include "platform/linux/linux_audio_sources.h"
#include "platform/linux/options.h"
#include "platform/linux/render_thread.h"
#include "platform/linux/simulated_dmx_output.h"
#include "platform/linux/simulated_firmware_target.h"
#include "platform/linux/static_files.h"
#include "platform/linux/steady_clock.h"
#include "platform/linux/udmx_output.h"
#include "platform/sockets/web_server.h"
#include "uniglow/version.h"

namespace {

volatile std::sig_atomic_t stopRequested = 0;

void requestStop(int) { stopRequested = 1; }

int fail(const std::string& problem) {
  std::fprintf(stderr, "uniglow: %s\n", problem.c_str());
  return 1;
}

std::unique_ptr<uniglow::PacedDmxOutput> openDmx(uniglow::DmxChoice choice,
                                                 uniglow::Kernel& kernel) {
  if (choice == uniglow::DmxChoice::Simulated) {
    return std::make_unique<uniglow::SimulatedDmxOutput>(nullptr, 0, 1);
  }
  return std::make_unique<uniglow::UdmxOutput>(kernel, uniglow::udmx::UsbPaths(),
                                               choice == uniglow::DmxChoice::Udmx);
}

const char* describe(uniglow::DmxChoice choice) {
  switch (choice) {
    case uniglow::DmxChoice::Auto:
      return "uDMX adapter, simulated until one is connected";
    case uniglow::DmxChoice::Udmx:
      return "uDMX adapter";
    case uniglow::DmxChoice::Simulated:
      break;
  }
  return "simulated";
}

int serve(const uniglow::Options& options) {
  uniglow::StaticFiles files;
  if (!options.webDirectory.empty() && !files.useDirectory(options.webDirectory)) {
    return fail("cannot open the directory " + options.webDirectory);
  }

  const std::string data =
      options.dataDirectory.empty() ? uniglow::defaultDataDirectory() : options.dataDirectory;
  if (data.empty()) return fail("no home directory, please set --data");
  std::string problem;
  uniglow::FileStorage storage;
  if (!storage.open(data, problem)) return fail(problem);
  // The controller uses it until the end.
  uniglow::LinuxKernel kernel;
  uniglow::LinuxAudioSources audio(kernel, uniglow::soundDeviceDirectory());
  const auto controller = std::make_unique<uniglow::Controller>();
  controller->setAudioSources(audio);
  if (!controller->open(storage)) {
    const uniglow::StorageState state = controller->storageState();
    const char* const reason = state == uniglow::StorageState::Older   ? "an older version has written"
                               : state == uniglow::StorageState::Newer ? "a newer version has written"
                                                                       : "cannot load the show from";
    std::fprintf(stderr, "uniglow: %s %s, using the sample show and saving nothing\n",
                 reason, data.c_str());
  }

  const uniglow::SteadyClock clock;
  const auto server = std::make_unique<uniglow::WebServer>(*controller, files, clock);
  if (!server->open(options.listenAddress, options.port, problem)) return fail(problem);

#ifdef UNIGLOW_SIMULATED_UPDATES
  std::unique_ptr<uniglow::SimulatedFirmwareTarget> firmware;
  if (const char* const path = std::getenv("UNIGLOW_SIMULATED_FIRMWARE")) {
    firmware = std::make_unique<uniglow::SimulatedFirmwareTarget>(path);
    server->setFirmwareTarget(*firmware);
  }
#endif

  const bool isLocal = options.listenAddress.compare(0, 4, "127.") == 0;
  uniglow::HostPolicy hosts(server->port());
  bool allowed = hosts.allow(options.listenAddress);
  if (!isLocal) allowed = hosts.allow("uniglow") && allowed;
  if (options.listenAddress == "0.0.0.0") hosts.allowAnyIpv4();
  for (const std::string& host : options.allowedHosts) allowed = hosts.allow(host) && allowed;
  if (!allowed) return fail("too many host names");
  server->setHostPolicy(hosts);

  struct sigaction action {};
  action.sa_handler = requestStop;
  ::sigaction(SIGINT, &action, nullptr);
  ::sigaction(SIGTERM, &action, nullptr);

  const auto output = openDmx(options.dmx, kernel);
  const uniglow::RenderThread render(*output, [&](uint32_t nowMs) -> const uniglow::Universe& {
    controller->setDmxState(output->state());
    return controller->renderFrame(nowMs);
  });

  std::printf("Uniglow %s\n", uniglow::version());
  if (!options.configFile.empty()) {
    std::printf("Configuration: %s\n", options.configFile.c_str());
  }
  std::printf("DMX output: %s\n", describe(options.dmx));
  std::printf("Data directory: %s\n", data.c_str());
  if (!isLocal) {
    std::printf("Warning: everyone in the network can control Uniglow without a password\n");
  }
  const bool hasLocalhost = isLocal || options.listenAddress == "0.0.0.0";
  std::printf("Open http://%s:%u\n", hasLocalhost ? "localhost" : options.listenAddress.c_str(),
              static_cast<unsigned>(server->port()));
  std::fflush(stdout);
  server->run(stopRequested);
  return controller->saveLiveState(0, true) ? 0 : 1;
}

// Returns the options of the configuration file and, above them, of the command line.
bool addConfigFile(int argc, char** argv, uniglow::Options& options, std::string& problem) {
  const bool required = !options.configFile.empty();
  const std::vector<std::string> paths =
      required ? std::vector<std::string>{options.configFile} : uniglow::defaultConfigFiles();
  uniglow::Options merged;
  for (const std::string& path : paths) {
    const uniglow::ConfigResult result = uniglow::loadConfigFile(path, merged, problem);
    if (result == uniglow::ConfigResult::Invalid) return false;
    if (result == uniglow::ConfigResult::Missing) continue;
    merged.configFile = path;
    break;
  }
  if (merged.configFile.empty()) return !required;
  // Host names on the command line replace those of the file, like any other option.
  if (!options.allowedHosts.empty()) merged.allowedHosts.clear();
  if (!uniglow::parseOptions(argc, argv, merged, problem)) return false;
  options = merged;
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  uniglow::Options options;
  std::string problem;
  if (!uniglow::parseOptions(argc, argv, options, problem)) {
    std::fprintf(stderr, "uniglow: %s\n\n", problem.c_str());
    uniglow::printUsage(stderr);
    return 2;
  }
  if (options.help) {
    uniglow::printUsage(stdout);
    return 0;
  }
  if (options.demo) return uniglow::runConsoleDemo(options.seconds, options.fast);
  if (!addConfigFile(argc, argv, options, problem)) return fail(problem);
  return serve(options);
}
