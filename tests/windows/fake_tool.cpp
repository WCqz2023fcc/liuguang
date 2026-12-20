// Minimal Windows-native adb/fastboot stand-in for the Wine CLI smoke test.
// The role is selected at compile time so the same source builds both tools.

#include <fcntl.h>
#include <io.h>

#include <cstdio>
#include <cstring>
#include <string>

#ifndef FT_FAKE_ROLE
#define FT_FAKE_ROLE "adb"
#endif

namespace {

bool has_argument(int argc, char** argv, const char* value) {
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], value) == 0) {
      return true;
    }
  }
  return false;
}

}  // namespace

int main(int argc, char** argv) {
  const int stdout_mode = _setmode(_fileno(stdout), _O_BINARY);
  const int stderr_mode = _setmode(_fileno(stderr), _O_BINARY);
  (void)stdout_mode;
  (void)stderr_mode;

  const std::string role = FT_FAKE_ROLE;
  if (has_argument(argc, argv, "devices")) {
    if (role == "adb") {
      std::fputs("List of devices attached\nFTADB1\tdevice product:ft model:Smoke\n", stdout);
    } else {
      std::fputs("FTFB1\tfastboot\n", stdout);
    }
    return 0;
  }

  if (role == "fastboot" && has_argument(argc, argv, "getvar")) {
    // Deliberately write the property on stderr: ft getvar must merge both
    // streams at the pipe layer.
    std::fputs("(bootloader) current-slot: a\n", stderr);
    std::fputs("Finished. Total time: 0.001s\n", stdout);
    return 0;
  }

  std::fputs("fake tool: unsupported arguments\n", stderr);
  return 2;
}
