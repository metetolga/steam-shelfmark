// SPDX-License-Identifier: GPL-3.0-or-later
// Writes a synthetic appinfo.vdf (fixtures::makeFile) for the CLI test.
// usage: make_fixture <out path> <version 27|28|29>
#include <iostream>
#include <string>

#include "fixtures.hpp"

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: make_fixture <out> <version>\n";
    return 2;
  }
  appinfo::writeFile(argv[1], fixtures::makeFile(std::stoi(argv[2])));
  return 0;
}
