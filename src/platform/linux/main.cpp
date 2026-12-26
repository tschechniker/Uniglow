// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>

#include "uniglow/version.h"

int main() {
  std::printf("Uniglow %s\n", uniglow::version());
  return 0;
}
