#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ft::ai {

// Device serials are personal identifiers. Share cards and diagnostics keep
// only the first/last two characters.
[[nodiscard]] std::string mask_serial(std::string_view serial);

// Redacts credentials and GitHub/cookie/password fields from free-form text.
// Exact secrets (API key, device token, bridge token) should be passed in
// `secrets`; generic patterns catch the common header/key-value forms even
// when the original secret is not available to the caller.
[[nodiscard]] std::string redact_sensitive_text(
    std::string_view input, const std::vector<std::string_view>& secrets = {});

// Convenience wrapper for diagnostics: exact secrets, known device serials and
// generic credential patterns are all redacted.
[[nodiscard]] std::string redact_diagnostics_text(
    std::string_view input, const std::vector<std::string_view>& secrets,
    const std::vector<std::string_view>& serials);

}  // namespace ft::ai
