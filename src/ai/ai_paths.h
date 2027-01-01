#pragma once

#include <filesystem>
#include <string>

namespace ft::ai {

// Paths owned by Liuguang's AI assistant. Everything the AI feature reads or
// writes lives under the application's own data directory; this module never
// falls back to a user-installed DSH or ~/.dsh.
struct Paths {
  std::filesystem::path data_dir;
  // Optional read-only AI directory shipped with the application. When the
  // user data directory has no prepared runtime, runtime_dir() falls back to
  // <bundled_ai_dir>/dsh-runtime. User settings, profiles and sessions always
  // stay under data_dir.
  std::filesystem::path bundled_ai_dir;

  [[nodiscard]] static Paths for_data_dir(std::filesystem::path root);

  [[nodiscard]] std::filesystem::path ai_dir() const;
  [[nodiscard]] std::filesystem::path settings_file() const;
  [[nodiscard]] std::filesystem::path api_key_file() const;
  [[nodiscard]] std::filesystem::path device_token_file() const;
  [[nodiscard]] std::filesystem::path runtime_dir() const;
  [[nodiscard]] std::filesystem::path runtime_node() const;
  [[nodiscard]] std::filesystem::path runtime_dsh_bin() const;
  [[nodiscard]] std::filesystem::path dsh_home() const;
  [[nodiscard]] std::filesystem::path profile_dir() const;
  [[nodiscard]] std::filesystem::path workspace_dir() const;
  [[nodiscard]] std::filesystem::path uploads_dir() const;
  [[nodiscard]] std::filesystem::path backups_dir() const;
  [[nodiscard]] std::filesystem::path sessions_dir() const;
  [[nodiscard]] std::filesystem::path overlay_file() const;
  [[nodiscard]] std::filesystem::path tool_log_file() const;
  [[nodiscard]] std::filesystem::path ai_log_file() const;
  // Local-first device history, recorded recipes and redacted diagnostics.
  [[nodiscard]] std::filesystem::path device_book_file() const;
  [[nodiscard]] std::filesystem::path recipes_dir() const;
  [[nodiscard]] std::filesystem::path diagnostics_dir() const;

  [[nodiscard]] bool runtime_ready() const;
  [[nodiscard]] std::string runtime_problem() const;
};

// Return the AI directory shipped alongside this executable, if it contains a
// complete runtime. LIUGUANG_AI_BUNDLE_DIR overrides the lookup and is
// authoritative when set. Candidate locations are <exe>/ai, <exe>/../ai and
// <exe>/../share/liuguang/ai.
[[nodiscard]] std::filesystem::path find_bundled_ai_dir();

// Copy the clean dsh-home template shipped in bundled_ai_dir into the user's
// data directory when no dsh-home exists yet. Existing data is never
// overwritten.
void seed_bundled_home(const Paths& paths);

}  // namespace ft::ai
