// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "shelfmark/io.hpp"

#if defined(__APPLE__)
#include <libproc.h>
#include <sys/param.h>
#endif

namespace shelfmark {
namespace {

// Testing hook: SHELFMARK_STEAM_PROCESS_NAME replaces "steam_osx", so tests can
// play Steam with a process of their own. Not for normal use.
std::string_view steamProcessName() {
  const char* name = std::getenv("SHELFMARK_STEAM_PROCESS_NAME");
  return name && *name ? name : "steam_osx";
}

}  // namespace

bool isSteamRunning() {
#if defined(__APPLE__)
  // proc_listallpids returns the number of pids; size the buffer with headroom
  // since processes may start between the two calls.
  const int count = proc_listallpids(nullptr, 0);
  if (count <= 0) throw std::runtime_error("cannot list processes");
  std::vector<pid_t> pids(static_cast<std::size_t>(count) + 64);
  const int n = proc_listallpids(pids.data(), static_cast<int>(pids.size() * sizeof(pid_t)));
  if (n <= 0) throw std::runtime_error("cannot list processes");
  for (int i = 0; i < n; ++i) {
    char name[2 * MAXCOMLEN + 1] = {};
    if (proc_name(pids[static_cast<std::size_t>(i)], name, sizeof name) > 0 &&
        std::string_view(name) == steamProcessName())
      return true;
  }
  return false;
#else
  throw std::runtime_error("checking whether Steam is running is only implemented on macOS");
#endif
}

}  // namespace shelfmark
