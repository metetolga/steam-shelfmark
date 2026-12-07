// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>

namespace appinfo {

using Sha1Digest = std::array<std::uint8_t, 20>;

// Plain SHA-1, dependency-free so the core builds the same on every platform.
Sha1Digest sha1(std::span<const std::uint8_t> data);

std::string toHex(const Sha1Digest& digest);

}  // namespace appinfo
