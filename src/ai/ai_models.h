#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ft::ai {

inline constexpr const char* kDefaultBaseUrl = "https://api.deepseek.com/v1";

struct ModelListResult {
  bool ok = false;
  std::string error;
  std::vector<std::string> models;
};

// Trims surrounding whitespace and trailing slashes. An empty value resolves to
// the default DeepSeek-compatible endpoint.
[[nodiscard]] std::string effective_base_url(std::string_view base_url);

// Builds {base}/models from the effective base URL.
[[nodiscard]] std::string models_endpoint(std::string_view base_url);

// Parses an OpenAI-compatible GET /models response. Both the standard
// {"data":[{"id":"..."}]} shape and a simple {"models":[...]} shape are
// accepted. Models are de-duplicated and sorted for deterministic UI order.
[[nodiscard]] ModelListResult parse_model_list(std::string_view body);

// Produces a short, single-line description for a failed /models response.
[[nodiscard]] std::string model_list_http_error(int status, std::string_view body);

}  // namespace ft::ai
