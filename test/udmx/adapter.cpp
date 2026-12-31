// SPDX-License-Identifier: GPL-3.0-or-later
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <sys/ioctl.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "platform/linux/render_thread.h"
#include "platform/linux/steady_clock.h"
#include "platform/linux/udmx_device.h"
#include "platform/linux/udmx_output.h"
#include "uniglow/dmx.h"

using namespace uniglow;
using namespace uniglow::udmx;

#define CHECK(condition)                                               \
  do {                                                                 \
    if (!(condition)) {                                                \
      std::printf("%s:%d: %s\n", __FILE__, __LINE__, #condition);      \
      std::exit(1);                                                    \
    }                                                                  \
  } while (false)

// --- Simulated adapter ---

// Checks requests like the firmware and remembers the channels.
class FakeKernel : public Kernel {
 public:
  std::mutex mutex;  // for everything below
  std::array<uint8_t, kUniverseSize> channels{};
  std::string path;
  int openError = 0;
  int claimError = 0;
  int sendError = 0;
  int missingBytes = 0;
  int openFiles = 0;
  int transfers = 0;
  std::vector<size_t> lengths;  // of all transfers
  std::function<void(const uint8_t*)> onTransfer;  // at the start of each one
  std::chrono::milliseconds delay{0};

  int open(const std::string& file, int flags) override {
    const std::lock_guard<std::mutex> lock(mutex);
    CHECK((flags & O_ACCMODE) == O_RDWR && (flags & O_CLOEXEC));
    path = file;
    if (openError != 0) return fail(openError);
    ++openFiles;
    return kFile;
  }

  int control(int file, unsigned long request, void* argument) override {
    std::chrono::milliseconds wait{0};
    {
      const std::lock_guard<std::mutex> lock(mutex);
      wait = delay;
      if (request == USBDEVFS_CONTROL && onTransfer) {
        onTransfer(static_cast<const uint8_t*>(
            static_cast<const usbdevfs_ctrltransfer*>(argument)->data));
      }
    }
    std::this_thread::sleep_for(wait);
    const std::lock_guard<std::mutex> lock(mutex);
    CHECK(file == kFile && openFiles == 1);
    if (request == USBDEVFS_CLAIMINTERFACE) {
      CHECK(*static_cast<unsigned*>(argument) == 0);
      return claimError == 0 ? 0 : fail(claimError);
    }
    CHECK(request == USBDEVFS_CONTROL);
    const auto& transfer = *static_cast<const usbdevfs_ctrltransfer*>(argument);
    CHECK(transfer.bRequestType == 0x41 && transfer.bRequest == 2);
    CHECK(transfer.wIndex == 0 && transfer.wValue == transfer.wLength);
    CHECK(transfer.wLength >= 32 && transfer.wLength <= 512 && transfer.wLength % 32 == 0);
    CHECK(transfer.timeout > 0);  // 0 waits forever
    if (sendError != 0) return fail(sendError);
    std::copy_n(static_cast<const uint8_t*>(transfer.data), transfer.wLength,
                channels.begin());
    ++transfers;
    lengths.push_back(transfer.wLength);
    return transfer.wLength - missingBytes;
  }

  void close(int file) override {
    const std::lock_guard<std::mutex> lock(mutex);
    CHECK(file == kFile && openFiles == 1);
    --openFiles;
  }

 private:
  static constexpr int kFile = 1000;

  static int fail(int error) {
    errno = error;
    return -1;
  }
};

// --- Simulated descriptions of USB devices ---

class Usb {
 public:
  Usb() {
    char name[] = "/tmp/uniglow-usb-XXXXXX";
    CHECK(::mkdtemp(name) != nullptr);
    paths = {name, "/fake"};
  }
  ~Usb() { std::filesystem::remove_all(paths.descriptions); }

  void write(const std::string& device, const std::string& file, const std::string& text) {
    std::filesystem::create_directories(paths.descriptions + "/" + device);
    std::ofstream(paths.descriptions + "/" + device + "/" + file) << text << '\n';
  }

  void connect(const std::string& device, const std::string& bus, const std::string& number) {
    write(device, "idVendor", "16c0");
    write(device, "idProduct", "05dc");
    write(device, "manufacturer", "www.anyma.ch");
    write(device, "product", "uDMX");
    write(device, "busnum", bus);
    write(device, "devnum", number);
  }

  UsbPaths paths;
};

// --- Tests ---

static void testFindsTheAdapter() {
  Usb usb;
  CHECK(findAdapter({"/does/not/exist", "/fake"}).empty());
  CHECK(findAdapter(usb.paths).empty());

  usb.write("usb1", "idVendor", "1d6b");
  usb.connect("2-1", "2", "3");
  usb.write("2-1", "product", "USBasp");  // same numbers, other device
  usb.connect("2-3", "2", "5");
  usb.write("2-3", "idVendor", "03eb");  // numbers of two different adapters
  CHECK(findAdapter(usb.paths).empty());

  usb.connect("2-2", "2", "14");
  CHECK(findAdapter(usb.paths) == "/fake/002/014");
  usb.connect("1-1", "1", "127");
  CHECK(findAdapter(usb.paths) == "/fake/001/127");
}

static void testFindsClones() {
  Usb renamed;
  renamed.connect("2-2", "2", "4");
  renamed.write("2-2", "manufacturer", "somebody else");
  CHECK(findAdapter(renamed.paths) == "/fake/002/004");

  Usb clone;  // has its own numbers, the name does not matter
  clone.write("1-2", "idVendor", "03eb");
  clone.write("1-2", "idProduct", "8888");
  clone.write("1-2", "busnum", "1");
  clone.write("1-2", "devnum", "7");
  CHECK(findAdapter(clone.paths) == "/fake/001/007");
  clone.write("1-2", "idProduct", "2044");  // another device by Atmel
  CHECK(findAdapter(clone.paths).empty());
}

static void testIgnoresBrokenDescriptions() {
  for (const char* number : {"", "x", "-1", "1000", "99999999999999999999"}) {
    Usb usb;
    usb.connect("2-2", "2", number);
    CHECK(findAdapter(usb.paths).empty());
    usb.connect("2-2", number, "2");
    CHECK(findAdapter(usb.paths).empty());
  }
}

static void testSendsAllChannels() {
  FakeKernel kernel;
  Universe universe;
  for (size_t i = 0; i < Universe::size(); ++i) universe.set(i, static_cast<uint8_t>(i * 7 + 1));
  {
    Adapter adapter(kernel);
    CHECK(adapter.send(universe) == Problem::Gone);
    CHECK(adapter.open("/fake/002/004") == Problem::None && adapter.isOpen());
    CHECK(kernel.path == "/fake/002/004");
    CHECK(adapter.send(universe) == Problem::None);
    CHECK(std::equal(kernel.channels.begin(), kernel.channels.end(), universe.data()));
    CHECK(kernel.channels[0] == 1 && kernel.channels[511] == uint8_t(511 * 7 + 1));
  }
  CHECK(kernel.openFiles == 0);
}

static void testProblems() {
  FakeKernel kernel;
  Adapter adapter(kernel);

  kernel.openError = EACCES;
  CHECK(adapter.open("/fake/002/004") == Problem::Denied && !adapter.isOpen());
  kernel.openError = ENOENT;
  CHECK(adapter.open("/fake/002/004") == Problem::Gone);
  kernel.openError = 0;
  kernel.claimError = EBUSY;
  CHECK(adapter.open("/fake/002/004") == Problem::Busy && !adapter.isOpen());
  CHECK(kernel.openFiles == 0);
  kernel.claimError = 0;

  CHECK(adapter.open("/fake/002/004") == Problem::None);
  for (const int error : {ETIMEDOUT, EPIPE, EPROTO}) {
    kernel.sendError = error;
    CHECK(adapter.send(Universe()) == Problem::Failed);
  }
  kernel.sendError = ENODEV;
  CHECK(adapter.send(Universe()) == Problem::Gone);
  kernel.sendError = 0;
  kernel.missingBytes = 1;
  CHECK(adapter.send(Universe()) == Problem::Failed);
}

// --- Output ---

using Milliseconds = std::chrono::milliseconds;

static UdmxOutput::Timing fast() {
  UdmxOutput::Timing timing;
  timing.period = timing.answer = Milliseconds(1);
  timing.retry = timing.search = Milliseconds(2);
  return timing;
}

static bool waitFor(const std::function<bool()>& isDone) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (!isDone()) {
    if (std::chrono::steady_clock::now() > end) return false;
    std::this_thread::sleep_for(Milliseconds(1));
  }
  return true;
}

template <typename Function>
static auto locked(FakeKernel& kernel, Function function) {
  const std::lock_guard<std::mutex> lock(kernel.mutex);
  return function();
}

static bool shows(FakeKernel& kernel, const Universe& universe) {
  return waitFor([&] {
    return locked(kernel, [&] {
      return std::equal(kernel.channels.begin(), kernel.channels.end(), universe.data());
    });
  });
}

static bool reaches(const UdmxOutput& output, DmxState state) {
  return waitFor([&] { return output.state() == state; });
}

static void testRepeatsTheLatestFrame() {
  Usb usb;
  usb.connect("2-2", "2", "4");
  FakeKernel kernel;
  kernel.channels.fill(99);  // left over from another program
  UdmxOutput output(kernel, usb.paths, false, fast());
  CHECK(reaches(output, DmxState::Active));
  Universe universe;
  CHECK(shows(kernel, universe));
  universe.set(0, 1);
  universe.set(511, 2);
  CHECK(output.send(universe));
  CHECK(shows(kernel, universe));
  const int transfers = locked(kernel, [&] { return kernel.transfers; });
  CHECK(waitFor([&] { return locked(kernel, [&] { return kernel.transfers >= transfers + 3; }); }));
  CHECK(shows(kernel, universe));
}

static void testSendsOnlyUsedChannels() {
  Usb usb;
  usb.connect("2-2", "2", "4");
  FakeKernel kernel;
  kernel.channels.fill(99);  // left over from another program
  const auto sendsOnly = [&](size_t length) {
    return waitFor([&] {
      return locked(kernel, [&] {
        const std::vector<size_t>& all = kernel.lengths;
        return all.size() >= 3 && std::all_of(all.end() - 3, all.end(),
                                              [&](size_t sent) { return sent == length; });
      });
    });
  };
  const auto fullTransfers = [&] {
    return locked(kernel, [&] {
      return std::count(kernel.lengths.begin(), kernel.lengths.end(), size_t{512});
    });
  };
  UdmxOutput output(kernel, usb.paths, false, fast());
  CHECK(sendsOnly(32) && shows(kernel, Universe()));
  CHECK(locked(kernel, [&] { return kernel.lengths[0]; }) == 512);
  CHECK(fullTransfers() == 1);

  // The values do not matter, only which channels are used.
  Universe universe;
  universe.set(31, 0);
  output.send(universe);
  universe.set(31, 7);
  output.send(universe);
  CHECK(shows(kernel, universe) && sendsOnly(32) && fullTransfers() == 1);

  universe.set(32, 8);
  output.send(universe);
  CHECK(shows(kernel, universe) && sendsOnly(64) && fullTransfers() == 2);

  // The channels of a removed fixture go dark.
  universe.clear();
  universe.set(0, 9);
  output.send(universe);
  CHECK(shows(kernel, universe) && sendsOnly(32) && fullTransfers() == 3);

  universe.set(511, 10);
  output.send(universe);
  CHECK(shows(kernel, universe) && sendsOnly(512));
}

// An adapter that was unplugged has forgotten everything.
static void testSendsAllChannelsAfterConnecting() {
  Usb usb;
  usb.connect("2-2", "2", "4");
  FakeKernel kernel;
  UdmxOutput output(kernel, usb.paths, false, fast());
  CHECK(waitFor([&] { return locked(kernel, [&] { return kernel.transfers >= 3; }); }));
  locked(kernel, [&] { return kernel.sendError = ENODEV; });
  CHECK(reaches(output, DmxState::Failed));
  const size_t before = locked(kernel, [&] {
    kernel.channels.fill(99);
    kernel.sendError = 0;
    return kernel.lengths.size();
  });
  CHECK(shows(kernel, Universe()));
  CHECK(locked(kernel, [&] { return kernel.lengths[before]; }) == 512);
}

static void testGoesDarkAtTheEnd() {
  Usb usb;
  usb.connect("2-2", "2", "4");
  FakeKernel kernel;
  Universe universe;
  universe.set(0, 255);
  universe.set(511, 255);
  {
    UdmxOutput output(kernel, usb.paths, false, fast());
    output.send(universe);
    CHECK(shows(kernel, universe));
  }
  CHECK(shows(kernel, Universe()));
  CHECK(kernel.openFiles == 0);
}

static void testConnectsAgain() {
  Usb usb;
  FakeKernel kernel;
  UdmxOutput output(kernel, usb.paths, false, fast());
  std::this_thread::sleep_for(Milliseconds(20));
  CHECK(output.state() == DmxState::Simulated);

  usb.connect("2-2", "2", "4");
  CHECK(reaches(output, DmxState::Active));

  // Unplugged: from now on it is a fault, and values change meanwhile.
  locked(kernel, [&] { return kernel.sendError = ENODEV; });
  std::filesystem::remove_all(usb.paths.descriptions + "/2-2");
  Universe universe;
  universe.set(100, 50);
  output.send(universe);
  CHECK(reaches(output, DmxState::Failed));
  CHECK(waitFor([&] { return locked(kernel, [&] { return kernel.openFiles == 0; }); }));

  locked(kernel, [&] {
    kernel.channels.fill(0);
    return kernel.sendError = 0;
  });
  usb.connect("2-2", "2", "5");
  CHECK(reaches(output, DmxState::Active) && shows(kernel, universe));
  CHECK(locked(kernel, [&] { return kernel.path; }) == "/fake/002/005");
}

static void testSurvivesErrors() {
  Usb usb;
  FakeKernel kernel;
  UdmxOutput output(kernel, usb.paths, true, fast());
  CHECK(output.state() == DmxState::Failed);  // it is required, but not there

  locked(kernel, [&] { return kernel.openError = EACCES; });
  usb.connect("2-2", "2", "4");
  std::this_thread::sleep_for(Milliseconds(20));
  CHECK(output.state() == DmxState::Failed);
  locked(kernel, [&] { return kernel.openError = 0; });
  CHECK(reaches(output, DmxState::Active));

  Universe universe;
  for (const int error : {EPIPE, ETIMEDOUT}) {
    locked(kernel, [&] { return kernel.sendError = error; });
    universe.set(5, static_cast<uint8_t>(error));
    output.send(universe);
    CHECK(reaches(output, DmxState::Failed));
    locked(kernel, [&] { return kernel.sendError = 0; });
    CHECK(reaches(output, DmxState::Active) && shows(kernel, universe));
  }
}

static void testNeverWaitsForTheAdapter() {
  Usb usb;
  usb.connect("2-2", "2", "4");
  FakeKernel kernel;
  UdmxOutput output(kernel, usb.paths, false, fast());
  CHECK(reaches(output, DmxState::Active));
  const int before = locked(kernel, [&] {
    kernel.delay = Milliseconds(1000);
    return kernel.transfers;
  });
  Universe universe;
  for (int i = 1; i <= 100; ++i) {
    universe.set(0, static_cast<uint8_t>(i));
    const auto start = std::chrono::steady_clock::now();
    output.send(universe);
    CHECK(std::chrono::steady_clock::now() - start < Milliseconds(500));
    std::this_thread::sleep_for(Milliseconds(1));
  }
  CHECK(shows(kernel, universe));  // the latest frame, not a queue of old ones
  CHECK(locked(kernel, [&] { return kernel.transfers; }) - before < 20);
}

// Each frame carries the time for which it was computed. Fades are only even if all
// frames have the same age when they are sent.
static void testComputesFramesRightBeforeSending() {
  for (const Milliseconds delay : {Milliseconds(6), Milliseconds(40)}) {
    Usb usb;
    usb.connect("2-2", "2", "4");
    FakeKernel kernel;
    kernel.delay = delay;
    const SteadyClock clock;
    std::vector<int> ages;
    kernel.onTransfer = [&](const uint8_t* data) {
      ages.push_back(static_cast<uint16_t>(clock.nowMs() - (data[0] | data[1] << 8)));
    };
    std::chrono::steady_clock::duration time{};
    {
      UdmxOutput output(kernel, usb.paths, false);
      Universe universe;
      const RenderThread render(output, [&](uint32_t nowMs) -> const Universe& {
        universe.clear();
        universe.set(0, static_cast<uint8_t>(nowMs));
        universe.set(1, static_cast<uint8_t>(nowMs >> 8));
        return universe;
      });
      const auto count = [&] { return locked(kernel, [&] { return ages.size(); }); };
      CHECK(waitFor([&] { return count() >= 5; }));
      const auto start = std::chrono::steady_clock::now();
      locked(kernel, [&] { ages.clear(); });
      CHECK(waitFor([&] { return count() >= 40; }));
      time = std::chrono::steady_clock::now() - start;
      locked(kernel, [&] { kernel.onTransfer = nullptr; });
    }
    // Some may be late on a busy computer.
    const auto fresh = std::count_if(ages.begin(), ages.end(), [](int age) { return age <= 4; });
    std::printf("delay %d ms: %d of %d frames are fresh, %d ms per frame\n",
                static_cast<int>(delay.count()), static_cast<int>(fresh),
                static_cast<int>(ages.size()),
                static_cast<int>(std::chrono::duration_cast<Milliseconds>(time / 40).count()));
    CHECK(fresh * 10 >= static_cast<int>(ages.size()) * 8);
    CHECK(time >= std::max(delay, Milliseconds(25)) * 38);  // not more than 40 per second
  }
}

// The preview and the automation continue while the adapter is slow or missing.
static void testComputesFramesWithoutRequests() {
  for (const bool isConnected : {false, true}) {
    Usb usb;
    if (isConnected) usb.connect("2-2", "2", "4");
    FakeKernel kernel;
    UdmxOutput output(kernel, usb.paths, false);
    std::atomic<int> frames{0};
    const Universe universe;
    const RenderThread render(output, [&](uint32_t) -> const Universe& {
      ++frames;
      return universe;
    });
    if (isConnected) {
      CHECK(reaches(output, DmxState::Active));
      locked(kernel, [&] { kernel.delay = Milliseconds(3000); });
      std::this_thread::sleep_for(Milliseconds(100));
    }
    const int before = frames;
    const auto start = std::chrono::steady_clock::now();
    CHECK(waitFor([&] { return frames >= before + 10; }));
    CHECK(std::chrono::steady_clock::now() - start < Milliseconds(2000));
    locked(kernel, [&] { kernel.delay = Milliseconds(0); });
  }
}

int main() {
  testFindsTheAdapter();
  testFindsClones();
  testIgnoresBrokenDescriptions();
  testSendsAllChannels();
  testProblems();
  testRepeatsTheLatestFrame();
  testSendsOnlyUsedChannels();
  testSendsAllChannelsAfterConnecting();
  testGoesDarkAtTheEnd();
  testConnectsAgain();
  testSurvivesErrors();
  testNeverWaitsForTheAdapter();
  testComputesFramesRightBeforeSending();
  testComputesFramesWithoutRequests();
}
