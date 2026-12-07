// SPDX-License-Identifier: GPL-3.0-or-later
// Little helpers for reading and writing the little-endian binary layout.
// Internal to the core library (not installed under include/).
#pragma once

#include <bit>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

static_assert(std::endian::native == std::endian::little,
              "appinfo.vdf is little-endian; big-endian hosts are not supported");

namespace appinfo::detail {

class ByteReader {
 public:
  explicit ByteReader(std::span<const std::uint8_t> data) : data_(data) {}

  std::size_t pos() const { return pos_; }
  std::size_t size() const { return data_.size(); }
  std::size_t remaining() const { return data_.size() - pos_; }
  bool atEnd() const { return pos_ == data_.size(); }

  void seek(std::size_t p) {
    if (p > data_.size()) fail("seek past end of data");
    pos_ = p;
  }

  template <typename T>
  T read() {
    static_assert(std::is_trivially_copyable_v<T>);
    need(sizeof(T));
    T v;
    std::memcpy(&v, data_.data() + pos_, sizeof(T));
    pos_ += sizeof(T);
    return v;
  }

  std::span<const std::uint8_t> bytes(std::size_t n) {
    need(n);
    auto s = data_.subspan(pos_, n);
    pos_ += n;
    return s;
  }

  // NUL-terminated 8-bit string; the terminator is consumed, not returned.
  std::string cstring() {
    const std::size_t start = pos_;
    while (true) {
      need(1);
      if (data_[pos_++] == 0) break;
    }
    return {reinterpret_cast<const char*>(data_.data() + start), pos_ - start - 1};
  }

  // UTF-16 string terminated by 0x0000; returned as raw bytes, terminator consumed.
  std::string wideCstring() {
    const std::size_t start = pos_;
    while (true) {
      need(2);
      const bool end = data_[pos_] == 0 && data_[pos_ + 1] == 0;
      pos_ += 2;
      if (end) break;
    }
    return {reinterpret_cast<const char*>(data_.data() + start), pos_ - start - 2};
  }

  [[noreturn]] void fail(const std::string& msg) const {
    throw std::runtime_error(msg + " (at offset " + std::to_string(pos_) + ")");
  }

 private:
  void need(std::size_t n) const {
    if (n > remaining()) fail("unexpected end of data");
  }

  std::span<const std::uint8_t> data_;
  std::size_t pos_ = 0;
};

class ByteWriter {
 public:
  std::size_t size() const { return buf_.size(); }
  std::vector<std::uint8_t>& buffer() { return buf_; }
  std::vector<std::uint8_t> take() { return std::move(buf_); }

  template <typename T>
  void put(T v) {
    static_assert(std::is_trivially_copyable_v<T>);
    const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
    buf_.insert(buf_.end(), p, p + sizeof(T));
  }

  // Overwrite an already-written value (e.g. a size or offset placeholder).
  template <typename T>
  void patch(std::size_t at, T v) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (at + sizeof(T) > buf_.size()) throw std::logic_error("patch out of range");
    std::memcpy(buf_.data() + at, &v, sizeof(T));
  }

  void bytes(std::span<const std::uint8_t> s) { buf_.insert(buf_.end(), s.begin(), s.end()); }

  void raw(const std::string& s) {
    buf_.insert(buf_.end(), s.begin(), s.end());
  }

  void cstring(const std::string& s) {
    raw(s);
    buf_.push_back(0);
  }

  void wideCstring(const std::string& rawUtf16) {
    raw(rawUtf16);
    buf_.push_back(0);
    buf_.push_back(0);
  }

 private:
  std::vector<std::uint8_t> buf_;
};

}  // namespace appinfo::detail
