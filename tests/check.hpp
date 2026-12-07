// SPDX-License-Identifier: GPL-3.0-or-later
// Minimal test helpers shared by the test executables (no framework).
#pragma once

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>

inline int failures = 0;

#define CHECK(cond)                                                              \
  do {                                                                           \
    if (!(cond)) {                                                               \
      std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK failed: " #cond "\n"; \
      ++failures;                                                                \
    }                                                                            \
  } while (0)

// True if f throws; if `contains` is given, what() must contain it.
template <typename F>
bool throws(F&& f, const char* contains = nullptr) {
  try {
    f();
  } catch (const std::exception& e) {
    if (contains && std::string(e.what()).find(contains) == std::string::npos) {
      std::cerr << "  threw, but with: " << e.what() << "\n";
      return false;
    }
    return true;
  }
  return false;
}

inline int testResult() {
  if (failures) {
    std::cerr << failures << " check(s) failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "all tests passed\n";
  return EXIT_SUCCESS;
}
