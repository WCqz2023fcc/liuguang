#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "ai/ai_paths.h"

namespace ft::ai {

// Inputs for a failure-scene diagnostics bundle. The bundle is created locally
// under `<data>/diagnostics/`; nothing is uploaded automatically.
struct DiagnosticContext {
  std::string app_version;
  std::string generated_at;  // optional; filled with current UTC time when empty
  std::string trigger;       // manual / ai_tool_failure / flash_failure / ...
  std::string failing_tool;
  std::string failing_command;
  std::string error;
  // Timestamped device snapshot (may contain the raw serial; it is masked).
  nlohmann::json device = nlohmann::json::object();
  // Package parse results collected by the AI/host for this failure.
  nlohmann::json packages = nlohmann::json::array();
  // Tail of the application run log (raw; redaction is applied here).
  std::vector<std::string> recent_log_lines;
  std::vector<std::string> extra_secrets;
};

struct DiagnosticFile {
  std::string name;
  std::string content;
};

struct DiagnosticsResult {
  bool ok = false;
  std::string error;
  std::filesystem::path zip_path;
  std::string report;
  std::vector<std::string> files;
  bool redacted = true;
};

// Builds the text files that go into the ZIP. Exposed for tests and for a
// possible future local-only preview; all content is already redacted.
[[nodiscard]] std::vector<DiagnosticFile> build_diagnostic_files(
    const Paths& paths, const DiagnosticContext& context);

// Writes a stored (uncompressed) ZIP under `<data>/diagnostics/` and returns
// its path. API keys, tokens, GitHub information, cookies, passwords and
// device serials are redacted before writing.
[[nodiscard]] DiagnosticsResult create_diagnostics_zip(const Paths& paths,
                                                       const DiagnosticContext& context);

}  // namespace ft::ai
