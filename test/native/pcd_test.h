// Minimal, dependency-free unit test framework for the host-side tests.
#pragma once

#include <cmath>
#include <cstdio>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace pcdtest {

struct Case {
  const char* name;
  std::function<void()> fn;
};

inline std::vector<Case>& registry() {
  static std::vector<Case> r;
  return r;
}

struct Registrar {
  Registrar(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};

inline int& failures() {
  static int f = 0;
  return f;
}
inline int& checks() {
  static int c = 0;
  return c;
}

inline void fail(const char* file, int line, const std::string& msg) {
  ++failures();
  std::printf("    FAIL %s:%d: %s\n", file, line, msg.c_str());
}

template <typename A, typename B>
std::string describe(const A& a, const B& b) {
  std::ostringstream os;
  os << "expected [" << b << "] got [" << a << "]";
  return os.str();
}

// Root of the repository (tests read example configs and fixtures).
std::string root();
std::string readFile(const std::string& relPath);

}  // namespace pcdtest

#define PCD_CAT2(a, b) a##b
#define PCD_CAT(a, b) PCD_CAT2(a, b)
#define TEST(name)                                                                      \
  static void PCD_CAT(test_, name)();                                                   \
  static pcdtest::Registrar PCD_CAT(reg_, name)(#name, PCD_CAT(test_, name));           \
  static void PCD_CAT(test_, name)()

#define CHECK(cond)                                                               \
  do {                                                                            \
    ++pcdtest::checks();                                                          \
    if (!(cond)) pcdtest::fail(__FILE__, __LINE__, "CHECK(" #cond ") failed");   \
  } while (0)

#define CHECK_EQ(a, b)                                                                     \
  do {                                                                                     \
    ++pcdtest::checks();                                                                   \
    auto _va = (a);                                                                        \
    auto _vb = (b);                                                                        \
    if (!(_va == _vb)) pcdtest::fail(__FILE__, __LINE__, #a " == " #b ": " + pcdtest::describe(_va, _vb)); \
  } while (0)

#define CHECK_NEAR(a, b, eps)                                                              \
  do {                                                                                     \
    ++pcdtest::checks();                                                                   \
    double _va = (a), _vb = (b);                                                           \
    if (std::fabs(_va - _vb) > (eps)) pcdtest::fail(__FILE__, __LINE__, #a " ~ " #b ": " + pcdtest::describe(_va, _vb)); \
  } while (0)
