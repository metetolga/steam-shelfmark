// SPDX-License-Identifier: GPL-3.0-or-later
// Sleeps until killed (or for argv[1] seconds). The CLI test copies it under a
// unique name and points SHELFMARK_STEAM_PROCESS_NAME at it to play Steam.
// (A copy of /bin/sleep can't be used: macOS kills relocated system binaries.)
#include <chrono>
#include <cstdlib>
#include <thread>

int main(int argc, char** argv) {
  std::this_thread::sleep_for(std::chrono::seconds(argc > 1 ? std::atoi(argv[1]) : 300));
}
