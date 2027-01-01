#include "ai/ai_redaction.h"

#include <regex>

#include "ai/ai_settings.h"

namespace ft::ai {
namespace {

std::string replace_regex(const std::string& input, const std::regex& pattern,
                          const std::string& replacement) {
  return std::regex_replace(input, pattern, replacement);
}

}  // namespace

std::string mask_serial(std::string_view serial) {
  if (serial.empty()) {
    return {};
  }
  if (serial.size() <= 4) {
    return "****";
  }
  std::string masked;
  masked.reserve(8);
  masked.append(serial.substr(0, 2));
  masked.append("****");
  masked.append(serial.substr(serial.size() - 2));
  return masked;
}

std::string redact_sensitive_text(std::string_view input,
                                  const std::vector<std::string_view>& secrets) {
  std::string output = redact_secrets(input, secrets);

  // Bearer/Basic authorization values and GitHub token prefixes.
  static const std::regex bearer(
      R"(\b(bearer|basic)\s+[A-Za-z0-9._~+/=-]{8,})",
      std::regex_constants::icase);
  output = replace_regex(output, bearer, "$1 ***");
  static const std::regex github_token(
      R"(\b(gh[pousr]_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,})\b)");
  output = replace_regex(output, github_token, "***");

  // Cookie headers may contain a whole jar; redact the entire value.
  static const std::regex cookie_header(
      R"((^|\n)([ \t]*(?:set-)?cookie\s*:\s*)[^\r\n]*)",
      std::regex_constants::icase);
  output = replace_regex(output, cookie_header, "$1$2***");

  // Common key=value / JSON key forms. This intentionally masks the whole
  // value, not just part of it, and preserves the field name for readability.
  static const std::regex key_value(
      R"((["']?(?:api[_-]?key|access[_-]?token|refresh[_-]?token|id[_-]?token|device[_-]?token|auth[_-]?token|client[_-]?secret|github[_-]?token|token|password|passwd|pwd|secret|user[_-]?code|device[_-]?code|flow[_-]?id|cookie|set-cookie)["']?\s*[:=]\s*)(?:"[^"]*"|'[^']*'|[^\s,;}\]]+))",
      std::regex_constants::icase);
  output = replace_regex(output, key_value, "$1***");

  // GitHub URLs can disclose the signed-in login or API resource. Keep the
  // host but drop the path.
  static const std::regex github_url(
      R"((https?://(?:www\.|api\.)?github\.com/)[^\s"'<>]+)",
      std::regex_constants::icase);
  output = replace_regex(output, github_url, "$1***");

  // The settings page shows "GitHub 已绑定：<login>".
  static const std::regex github_binding(
      R"((GitHub\s*已绑定\s*[：:]\s*)[^\s,]+)",
      std::regex_constants::icase);
  output = replace_regex(output, github_binding, "$1***");

  return output;
}

std::string redact_diagnostics_text(std::string_view input,
                                    const std::vector<std::string_view>& secrets,
                                    const std::vector<std::string_view>& serials) {
  std::string output(input);
  for (const std::string_view serial : serials) {
    if (serial.empty()) {
      continue;
    }
    const std::string masked = mask_serial(serial);
    std::size_t position = 0;
    while ((position = output.find(std::string(serial), position)) !=
           std::string::npos) {
      output.replace(position, serial.size(), masked);
      position += masked.size();
    }
  }
  return redact_sensitive_text(output, secrets);
}

}  // namespace ft::ai
