// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/file_storage.h"

#include "contract.h"

int main(int argc, char** argv) {
  CHECK(argc == 2);
  const std::string directory = argv[1];
  std::unique_ptr<uniglow::FileStorage> storage;
  testContract([&]() -> uniglow::Storage& {
    storage.reset();  // releases the lock
    storage = std::make_unique<uniglow::FileStorage>();
    std::string problem;
    CHECK(storage->open(directory, problem));
    return *storage;
  });
}
