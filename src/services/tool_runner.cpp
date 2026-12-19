#include "services/tool_runner.h"

#include <iterator>
#include <string>
#include <utility>

#include "core/error.h"
#include "core/text.h"

namespace ft::services {
namespace {

void append_tail(std::vector<std::string>& context, std::string_view label,
                 std::string_view text) {
  if (text.empty()) {
    return;
  }
  const std::string tail = core::tail_output(text);
  if (tail.empty()) {
    return;
  }
  context.emplace_back(std::string(label) + ":\n" + tail);
}

std::vector<std::string> process_context(const std::vector<std::string>& argv,
                                         const platform::ProcessResult& result,
                                         bool merged_streams) {
  std::vector<std::string> context;
  context.emplace_back("command: " + core::format_argv(argv));
  if (!result.detail.empty()) {
    context.emplace_back("process: " + result.detail);
  }
  if (merged_streams) {
    append_tail(context, "merged stdout+stderr", result.stdout_text);
    if (!result.stderr_text.empty()) {
      append_tail(context, "stderr", result.stderr_text);
    }
  } else {
    append_tail(context, "stderr", result.stderr_text);
    append_tail(context, "stdout", result.stdout_text);
  }
  return context;
}

}  // namespace

void append_process_context(std::vector<std::string>& context,
                            const std::vector<std::string>& argv,
                            const platform::ProcessResult& result, bool merged_streams) {
  auto extra = process_context(argv, result, merged_streams);
  context.insert(context.end(), std::make_move_iterator(extra.begin()),
                 std::make_move_iterator(extra.end()));
}

void replace_with_process_context(core::Error& error, const std::vector<std::string>& argv,
                                  const platform::ProcessResult& result, bool merged_streams) {
  error.context = process_context(argv, result, merged_streams);
}

core::Result<platform::ProcessResult> run_tool(const platform::Runner& runner,
                                               const std::vector<std::string>& argv,
                                               const platform::ProcessOptions& options,
                                               std::string_view tool,
                                               std::string_view path_option) {
  platform::ProcessResult result = runner(argv, options);
  if (result.error != platform::ProcessError::None) {
    std::vector<std::string> context =
        process_context(argv, result, options.merge_stderr);
    switch (result.error) {
      case platform::ProcessError::None:
        break;
      case platform::ProcessError::EmptyArgv:
        return core::Error{core::ErrorCode::Internal, std::string(tool) + ": command line is empty",
                           "this is an internal error; report it", std::move(context)};
      case platform::ProcessError::ToolNotFound:
        return core::Error{core::ErrorCode::ToolNotFound, std::string(tool) + " is not available",
                           "install Android platform-tools or pass " + std::string(path_option),
                           std::move(context)};
      case platform::ProcessError::SpawnFailed:
        return core::Error{core::ErrorCode::SpawnFailed, "failed to start " + std::string(tool),
                           "check the executable path and permissions", std::move(context)};
      case platform::ProcessError::Timeout:
        return core::Error{core::ErrorCode::Timeout, std::string(tool) + " timed out",
                           "check the device connection and tool state, then retry",
                           std::move(context)};
      case platform::ProcessError::Cancelled:
        return core::Error{core::ErrorCode::Cancelled, std::string(tool) + " was cancelled",
                           "retry the operation if needed", std::move(context)};
      case platform::ProcessError::IoError:
      case platform::ProcessError::WaitFailed:
        return core::Error{core::ErrorCode::IoError,
                           std::string(tool) + " process I/O failed",
                           "check the system state and retry", std::move(context)};
    }
  }

  if (result.exit_code != 0) {
    std::vector<std::string> context =
        process_context(argv, result, options.merge_stderr);
    const int status = result.exit_code;
    return core::Error{
        core::ErrorCode::NonZeroExit,
        std::string(tool) + " exited with status " + std::to_string(status),
        "inspect the tool output and check the device state", std::move(context), status};
  }
  return result;
}

}  // namespace ft::services
