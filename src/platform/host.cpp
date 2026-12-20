#include "platform/host.h"

#include <cstdlib>
#include <limits>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#else
#include <unistd.h>
#endif

namespace ft::platform {
namespace {

#if defined(_WIN32)
std::string wide_to_utf8(const wchar_t* text, std::size_t length) {
  if (length == 0) {
    return {};
  }
  if (length > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    return {};
  }
  const int input_size = static_cast<int>(length);
  const int needed =
      WideCharToMultiByte(CP_UTF8, 0, text, input_size, nullptr, 0, nullptr, nullptr);
  if (needed <= 0) {
    return {};
  }
  std::string out(static_cast<std::size_t>(needed), '\0');
  const int written =
      WideCharToMultiByte(CP_UTF8, 0, text, input_size, out.data(), needed, nullptr, nullptr);
  if (written <= 0) {
    return {};
  }
  out.resize(static_cast<std::size_t>(written));
  return out;
}

std::wstring utf8_to_wide(std::string_view text) {
  if (text.empty()) {
    return {};
  }
  if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    return {};
  }
  const int input_size = static_cast<int>(text.size());
  const int needed =
      MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), input_size, nullptr, 0);
  if (needed <= 0) {
    return {};
  }
  std::wstring out(static_cast<std::size_t>(needed), L'\0');
  const int written =
      MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), input_size, out.data(), needed);
  if (written <= 0) {
    return {};
  }
  out.resize(static_cast<std::size_t>(written));
  return out;
}
#endif

}  // namespace

std::string platform_tools_subdir() {
#if defined(_WIN32)
  return "windows";
#elif defined(__APPLE__)
  return "macos";
#else
  return "linux";
#endif
}

std::string executable_suffix() {
#if defined(_WIN32)
  return ".exe";
#else
  return {};
#endif
}

std::optional<std::filesystem::path> current_executable() {
#if defined(_WIN32)
  std::wstring buffer(32768, L'\0');
  const DWORD length =
      GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (length == 0 || static_cast<std::size_t>(length) >= buffer.size()) {
    return std::nullopt;
  }
  buffer.resize(static_cast<std::size_t>(length));
  return std::filesystem::path(buffer);
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  if (size == 0) {
    return std::nullopt;
  }
  std::vector<char> buffer(static_cast<std::size_t>(size));
  if (_NSGetExecutablePath(buffer.data(), &size) != 0) {
    return std::nullopt;
  }
  std::error_code ec;
  const std::filesystem::path resolved =
      std::filesystem::canonical(std::filesystem::path(buffer.data()), ec);
  if (!ec) {
    return resolved;
  }
  return std::filesystem::path(buffer.data());
#else
  for (std::size_t size = 256; size <= 1024 * 1024; size *= 2) {
    std::vector<char> buffer(size);
    const ssize_t length = ::readlink("/proc/self/exe", buffer.data(), buffer.size());
    if (length < 0) {
      return std::nullopt;
    }
    if (static_cast<std::size_t>(length) < buffer.size()) {
      return std::filesystem::path(
          std::string(buffer.data(), static_cast<std::size_t>(length)));
    }
  }
  return std::nullopt;
#endif
}

std::string path_to_utf8(const std::filesystem::path& path) {
#if defined(_WIN32)
  const std::wstring& native = path.native();
  return wide_to_utf8(native.data(), native.size());
#else
  return path.string();
#endif
}

std::filesystem::path path_from_utf8(std::string_view text) {
#if defined(_WIN32)
  return std::filesystem::path(utf8_to_wide(text));
#else
  return std::filesystem::path(std::string(text));
#endif
}

std::optional<std::string> environment_variable_utf8(std::string_view name) {
#if defined(_WIN32)
  const std::wstring wide_name = utf8_to_wide(name);
  if (wide_name.empty()) {
    return std::nullopt;
  }
  const DWORD needed = GetEnvironmentVariableW(wide_name.c_str(), nullptr, 0);
  if (needed == 0) {
    return std::nullopt;
  }
  std::wstring buffer(static_cast<std::size_t>(needed), L'\0');
  const DWORD written =
      GetEnvironmentVariableW(wide_name.c_str(), buffer.data(), needed);
  if (written == 0) {
    return std::nullopt;
  }
  buffer.resize(static_cast<std::size_t>(written));
  std::string value = wide_to_utf8(buffer.data(), buffer.size());
  if (buffer.size() > 0 && value.empty()) {
    return std::nullopt;
  }
  return value;
#else
  const std::string key(name);
  const char* value = std::getenv(key.c_str());
  if (value == nullptr) {
    return std::nullopt;
  }
  return std::string(value);
#endif
}

}  // namespace ft::platform
