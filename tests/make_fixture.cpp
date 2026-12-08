// SPDX-License-Identifier: GPL-3.0-or-later
// Writes a synthetic appinfo.vdf (fixtures::makeFile) for the CLI test.
// usage: make_fixture <out path> <version 27|28|29> [mixed]
// "mixed": apps with types (a tool, two games, a demo), for filtering.
#include <iostream>
#include <string>

#include "fixtures.hpp"

int main(int argc, char** argv) {
  const bool mixed = argc == 4 && std::string(argv[3]) == "mixed";
  if (argc != 3 && !mixed) {
    std::cerr << "usage: make_fixture <out> <version> [mixed]\n";
    return 2;
  }
  const int version = std::stoi(argv[2]);
  appinfo::writeFile(argv[1], mixed ? fixtures::makeMixedFile(version) : fixtures::makeFile(version));
  return 0;
}
