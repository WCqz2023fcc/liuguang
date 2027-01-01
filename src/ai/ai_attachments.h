#pragma once

#include <filesystem>
#include <string>

namespace ft::ai {

struct AttachmentCopyResult {
  bool ok = false;
  std::string error;
};

// True when `path` is the same as `root` or lives below it. Both values are
// resolved with weakly_canonical so symlinked workspaces behave consistently.
[[nodiscard]] bool path_is_within(const std::filesystem::path& path,
                                  const std::filesystem::path& root);

// Copies one regular file or directory tree from `source` to `destination`.
// The destination must not already exist. Parent directories are created; a
// failed copy removes the partial destination. No file contents are read or
// interpreted beyond copying.
[[nodiscard]] AttachmentCopyResult copy_attachment(
    const std::filesystem::path& source,
    const std::filesystem::path& destination);

}  // namespace ft::ai
