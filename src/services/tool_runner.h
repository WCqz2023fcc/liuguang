#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/error.h"
#include "core/result.h"
#include "platform/process.h"

namespace ft::services {

// Runs a tool command through the injected runner. Process failures and
// non-zero exits are mapped to structured errors whose context includes the
// command, process detail, and bounded stdout/stderr tails. Success requires
// ProcessError::None and exit_code == 0.
[[nodiscard]] core::Result<platform::ProcessResult> run_tool(
    const platform::Runner& runner, const std::vector<std::string>& argv,
    const platform::ProcessOptions& options, std::string_view tool, std::string_view path_option);

// Appends command/process/diagnostic context to an existing context vector.
// A merged stream is labelled as "merged stdout+stderr" rather than stderr.
void append_process_context(std::vector<std::string>& context,
                            const std::vector<std::string>& argv,
                            const platform::ProcessResult& result, bool merged_streams);

// Replaces a parser error's context with command and stream context while
// keeping the parser's message and hint.
void replace_with_process_context(core::Error& error, const std::vector<std::string>& argv,
                                  const platform::ProcessResult& result, bool merged_streams);

}  // namespace ft::services
