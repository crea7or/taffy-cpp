#pragma once
#include <cmath>
#include <iostream>
#include <source_location>
#include <stdexcept>
#include <string>
#include <utility>

inline void check(bool ok, const std::string& message, std::source_location at = std::source_location::current()) {
  if (!ok)
    throw std::runtime_error(std::string(at.file_name()) + ":" + std::to_string(at.line()) + " " + message);
}
inline void near(float actual, float expected, std::source_location at = std::source_location::current()) {
  check(std::abs(actual - expected) <= .001f,
        "expected " + std::to_string(expected) + " got " + std::to_string(actual),
        at);
}
template <class Error, class Fn>
void rejects(Fn&& f, std::source_location at = std::source_location::current()) {
  try {
    std::forward<Fn>(f)();
  } catch (const Error&) {
    return;
  }
  check(false, "expected exception", at);
}
struct TestRunner {
  int failures = 0;
  template <class Fn>
  void operator()(const char* name, Fn f) {
    try {
      f();
      std::cout << "PASS " << name << '\n';
    } catch (const std::exception& e) {
      ++failures;
      std::cerr << "FAIL " << name << " " << e.what() << '\n';
    }
  }
};
