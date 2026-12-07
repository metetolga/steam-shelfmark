// SPDX-License-Identifier: GPL-3.0-or-later
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <stdexcept>
#include <string>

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

fs::path safeReplace(const fs::path& target, std::span<const std::uint8_t> bytes,
                     const ReplaceHooks& hooks) {
  if (!fs::is_regular_file(target)) throw std::runtime_error(target.string() + " is not a regular file");
  const fs::path dir = target.parent_path().empty() ? fs::path(".") : target.parent_path();

  // copy_file with copy_options::none fails if the destination exists, so a
  // backup is never overwritten; add a suffix when two writes share a second.
  const std::string stem = target.filename().string() + ".bak-" + timestamp();
  fs::path backup = dir / stem;
  for (int i = 1; fs::exists(backup); ++i) backup = dir / (stem + "-" + std::to_string(i));
  fs::copy_file(target, backup, fs::copy_options::none);

  atomicWrite(target, bytes, hooks);
  return backup;
}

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
