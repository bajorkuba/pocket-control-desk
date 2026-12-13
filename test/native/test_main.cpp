#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "pcd_test.h"

namespace pcdtest {
std::string root() {
#ifdef PCD_REPO_ROOT
  return PCD_REPO_ROOT;
#else
  return "../..";
#endif
}
std::string readFile(const std::string& rel) {
  std::ifstream f(root() + "/" + rel, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}
}  // namespace pcdtest

int main(int argc, char** argv) {
  const char* filter = argc > 1 ? argv[1] : nullptr;
  int ran = 0, failedCases = 0;
  for (auto& c : pcdtest::registry()) {
    if (filter && !std::strstr(c.name, filter)) continue;
    int before = pcdtest::failures();
    c.fn();
    ++ran;
    bool ok = pcdtest::failures() == before;
    if (!ok) ++failedCases;
    std::printf("%s %s\n", ok ? "[ OK ]" : "[FAIL]", c.name);
  }
  std::printf("\n%d test cases, %d checks, %d failed checks, %d failed cases\n", ran, pcdtest::checks(),
              pcdtest::failures(), failedCases);
  return pcdtest::failures() ? 1 : 0;
}
