// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/options.h"

#include <cerrno>
#include <cstdlib>
#include <string_view>

#include "uniglow/http.h"

namespace uniglow {

namespace {

constexpr unsigned long kMaxSeconds = 24UL * 60 * 60;

bool parseNumber(const char* text, unsigned long low, unsigned long high, unsigned long& result) {
  if (text[0] < '0' || text[0] > '9') return false;
  char* end = nullptr;
  errno = 0;
  result = std::strtoul(text, &end, 10);
  return errno == 0 && *end == '\0' && result >= low && result <= high;
}

bool parseDmxChoice(std::string_view text, DmxChoice& choice) {
  if (text == "auto") {
    choice = DmxChoice::Auto;
  } else if (text == "udmx") {
    choice = DmxChoice::Udmx;
  } else if (text == "simulated") {
    choice = DmxChoice::Simulated;
  } else {
    return false;
  }
  return true;
}

}  // namespace

std::string defaultDataDirectory() {
  const char* data = std::getenv("XDG_DATA_HOME");
  if (data && data[0] == '/') return std::string(data) + "/uniglow";
  const char* home = std::getenv("HOME");
  if (home && home[0] == '/') return std::string(home) + "/.local/share/uniglow";
  return {};
}

void printUsage(std::FILE* file) {
  std::fputs(
      "Usage: uniglow [options]\n"
      "       uniglow --demo [--seconds N] [--fast]\n"
      "\n"
      "Runs Uniglow with a web interface. Choose there what it listens to: an input or\n"
      "the sound of this computer through PulseAudio or PipeWire, or simulated music.\n"
      "Without them, it listens to the sound cards directly.\n"
      "\n"
      "  --port N           port of the web interface (default: 8080, 0: any free port)\n"
      "  --data DIR         where scenes, fixtures and settings are saved\n"
      "                     (default: ~/.local/share/uniglow)\n"
      "  --dmx OUTPUT       auto: a uDMX USB adapter as soon as one is connected (default),\n"
      "                     udmx: report a fault without an adapter,\n"
      "                     simulated: never send to real lights\n"
      "  --listen ADDRESS   IPv4 address to listen on (default: 127.0.0.1). With 0.0.0.0,\n"
      "                     everyone in the network can control Uniglow without a password\n"
      "  --allow-host NAME  also answer to this host name, can be repeated\n"
      "  --web DIR          development: read the web files from this directory\n"
      "  --help             show this help\n"
      "\n"
      "  --demo             print a demo show to the console instead\n"
      "  --seconds N        length of the demo, 1 to 86400 (default: 40)\n"
      "  --fast             do not wait between the frames of the demo\n",
      file);
}

bool parseOptions(int argc, const char* const* argv, Options& options, std::string& problem) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view name = argv[i];
    if (name == "--help") {
      options.help = true;
      return true;
    }
    if (name == "--demo") {
      options.demo = true;
      continue;
    }
    if (name == "--fast") {
      options.fast = true;
      continue;
    }
    const bool known = name == "--port" || name == "--listen" || name == "--allow-host" ||
                       name == "--web" || name == "--data" || name == "--seconds" ||
                       name == "--dmx";
    if (!known) {
      problem = "unknown option " + std::string(name);
      return false;
    }
    if (i + 1 >= argc) {
      problem = std::string(name) + " needs a value";
      return false;
    }
    const char* value = argv[++i];
    unsigned long number = 0;
    bool valid = true;
    if (name == "--port") {
      valid = parseNumber(value, 0, 65535, number);
      options.port = static_cast<uint16_t>(number);
    } else if (name == "--seconds") {
      valid = parseNumber(value, 1, kMaxSeconds, number);
      options.seconds = static_cast<uint32_t>(number);
    } else if (name == "--listen") {
      valid = isIpv4Address(value);
      options.listenAddress = value;
    } else if (name == "--allow-host") {
      valid = HostPolicy(0).allow(value);
      options.allowedHosts.emplace_back(value);
    } else if (name == "--dmx") {
      valid = parseDmxChoice(value, options.dmx);
    } else if (name == "--data") {
      valid = value[0] != '\0';
      options.dataDirectory = value;
    } else {
      valid = value[0] != '\0';
      options.webDirectory = value;
    }
    if (!valid) {
      problem = "invalid value for " + std::string(name) + ": " + value;
      return false;
    }
  }
  return true;
}

}  // namespace uniglow
