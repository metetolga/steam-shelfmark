// SPDX-License-Identifier: GPL-3.0-or-later
#include <charconv>
#include <system_error>

#include "shelfmark/io.hpp"

namespace fs = std::filesystem;

namespace shelfmark {

std::set<std::uint32_t> appsOpenedInLibrary(const fs::path& appinfo) noexcept {
  std::set<std::uint32_t> ids;
  try {
    if (appinfo.parent_path().filename() != "appcache") return ids;
    const fs::path userdata = appinfo.parent_path().parent_path() / "userdata";
    std::error_code ec;
    for (const auto& account : fs::directory_iterator(userdata, ec)) {
      std::error_code inner;
      for (const auto& f : fs::directory_iterator(account.path() / "config" / "librarycache", inner)) {
        if (f.path().extension() != ".json") continue;
        const std::string stem = f.path().stem().string();
        std::uint32_t id = 0;
        const auto [p, err] = std::from_chars(stem.data(), stem.data() + stem.size(), id);
        if (err == std::errc() && p == stem.data() + stem.size() && id != 0) ids.insert(id);
      }
    }
  } catch (...) {
    ids.clear();  // e.g. a directory vanishing mid-iteration: report nothing rather than part
  }
  return ids;
}

}  // namespace shelfmark
