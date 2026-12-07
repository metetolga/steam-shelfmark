// SPDX-License-Identifier: GPL-3.0-or-later
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "appinfo/appinfo.hpp"
#include "shelfmark/io.hpp"

namespace fs = std::filesystem;

namespace shelfmark {
namespace {

[[noreturn]] void sysFail(const std::string& what, const fs::path& p) {
  throw std::runtime_error(what + " " + p.string() + ": " + std::strerror(errno));
}

std::string timestamp() {
  const std::time_t now = std::time(nullptr);
  std::tm local{};
  localtime_r(&now, &local);
  char buf[32];
  std::strftime(buf, sizeof buf, "%Y%m%d-%H%M%S", &local);
  return buf;
}

void writeAllAndSync(const fs::path& p, std::span<const std::uint8_t> bytes) {
  const int fd = ::open(p.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (fd < 0) sysFail("cannot create", p);
  std::size_t done = 0;
  while (done < bytes.size()) {
    const ssize_t w = ::write(fd, bytes.data() + done, bytes.size() - done);
    if (w < 0) {
      if (errno == EINTR) continue;
      ::close(fd);
      sysFail("cannot write", p);
    }
    done += static_cast<std::size_t>(w);
  }
  if (::fsync(fd) != 0) {
    ::close(fd);
    sysFail("cannot fsync", p);
  }
  if (::close(fd) != 0) sysFail("cannot close", p);
}

void syncDir(const fs::path& dir) {
  const int fd = ::open(dir.c_str(), O_RDONLY);
  if (fd < 0) sysFail("cannot open directory", dir);
  ::fsync(fd);  // best effort; some file systems refuse fsync on directories
  ::close(fd);
}

}  // namespace

void atomicWrite(const fs::path& target, std::span<const std::uint8_t> bytes, const ReplaceHooks& hooks) {
  const fs::path dir = target.parent_path().empty() ? fs::path(".") : target.parent_path();
  fs::create_directories(dir);
  const bool existed = fs::exists(target);
  if (existed && !fs::is_regular_file(target)) throw std::runtime_error(target.string() + " is not a regular file");

  const fs::path temp = dir / ("." + target.filename().string() + ".tmp-" + std::to_string(::getpid()));
  try {
    writeAllAndSync(temp, bytes);
    fs::permissions(temp, existed ? fs::status(target).permissions()
                                  : fs::perms::owner_read | fs::perms::owner_write |
                                        fs::perms::group_read | fs::perms::others_read);
    if (hooks.validate) hooks.validate(appinfo::readFile(temp));
    if (hooks.beforeCommit) hooks.beforeCommit();
    fs::rename(temp, target);
  } catch (...) {
    std::error_code ignored;
    fs::remove(temp, ignored);
    throw;
  }
  syncDir(dir);
}

namespace {

// "<fileName>.bak-YYYYmmdd-HHMMSS[-N]" -> sort key (timestamp, N); nullopt otherwise.
std::optional<std::pair<std::string, unsigned long>> backupKey(std::string_view name, std::string_view fileName) {
  const std::string prefix = std::string(fileName) + ".bak-";
  if (!name.starts_with(prefix)) return std::nullopt;
  std::string_view rest = name.substr(prefix.size());
  if (rest.size() < 15 || rest[8] != '-') return std::nullopt;
  for (std::size_t i = 0; i < 15; ++i)
    if (i != 8 && !std::isdigit(static_cast<unsigned char>(rest[i]))) return std::nullopt;
  const std::string stamp(rest.substr(0, 15));
  rest.remove_prefix(15);
  if (rest.empty()) return std::pair{stamp, 0ul};
  if (rest.size() < 2 || rest[0] != '-') return std::nullopt;
  unsigned long n = 0;
  for (char c : rest.substr(1)) {
    if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
    n = n * 10 + static_cast<unsigned long>(c - '0');
  }
  return std::pair{stamp, n};
}

}  // namespace

std::vector<fs::path> listBackups(const fs::path& dir, std::string_view fileName) {
  std::vector<std::pair<std::pair<std::string, unsigned long>, fs::path>> found;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dir, ec))
    if (const auto key = backupKey(e.path().filename().string(), fileName); key && e.is_regular_file())
      found.emplace_back(*key, e.path());
  std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  std::vector<fs::path> out;
  for (auto& [key, p] : found) out.push_back(std::move(p));
  return out;
}

fs::path safeReplace(const fs::path& target, std::span<const std::uint8_t> bytes, const ReplaceHooks& hooks,
                     const BackupPolicy& policy) {
  if (!fs::is_regular_file(target)) throw std::runtime_error(target.string() + " is not a regular file");
  const fs::path dir = !policy.dir.empty()            ? policy.dir
                       : target.parent_path().empty() ? fs::path(".")
                                                      : target.parent_path();
  fs::create_directories(dir);

  // Several writes in one second get suffixes -1, -2, ... Take one above every
  // existing backup of this second (not the first free one): pruning may have
  // deleted the plain name, and reusing it would sort the newest backup as the
  // oldest. copy_file with copy_options::none never overwrites.
  const std::string fileName = target.filename().string();
  const std::string stamp = timestamp();
  const std::string stem = fileName + ".bak-" + stamp;
  std::optional<unsigned long> highest;
  for (const auto& p : listBackups(dir, fileName))
    if (const auto key = backupKey(p.filename().string(), fileName); key && key->first == stamp)
      highest = std::max(highest.value_or(0), key->second);
  fs::path backup = highest ? dir / (stem + "-" + std::to_string(*highest + 1)) : dir / stem;
  std::error_code ec;
  if (!fs::copy_file(target, backup, fs::copy_options::none, ec) || ec)
    throw std::runtime_error("cannot back up " + target.string() + " to " + backup.string() + ": " + ec.message());

  atomicWrite(target, bytes, hooks);

  if (policy.keep > 0) {
    const auto all = listBackups(dir, fileName);
    for (std::size_t i = policy.keep; i < all.size(); ++i) fs::remove(all[i], ec);  // best effort
  }
  return backup;
}

fs::path defaultBackupDir() { return defaultOverridesPath().parent_path() / "backups"; }

fs::path defaultOverridesPath() {
  const char* home = std::getenv("HOME");
  if (!home || !*home) throw std::runtime_error("HOME is not set; pass --overrides <path>");
#if defined(__APPLE__)
  return fs::path(home) / "Library/Application Support/steam-shelfmark/overrides.json";
#else
  const char* xdg = std::getenv("XDG_CONFIG_HOME");
  return (xdg && *xdg ? fs::path(xdg) : fs::path(home) / ".config") / "steam-shelfmark/overrides.json";
#endif
}

}  // namespace shelfmark
