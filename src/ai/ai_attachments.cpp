#include "ai/ai_attachments.h"

#include <system_error>

namespace ft::ai {

bool path_is_within(const std::filesystem::path& path,
                    const std::filesystem::path& root) {
  std::error_code ec;
  const std::filesystem::path candidate = std::filesystem::weakly_canonical(path, ec);
  if (ec) {
    return false;
  }
  const std::filesystem::path base = std::filesystem::weakly_canonical(root, ec);
  if (ec) {
    return false;
  }
  const std::filesystem::path relative = candidate.lexically_relative(base);
  return !relative.empty() && *relative.begin() != "..";
}

AttachmentCopyResult copy_attachment(const std::filesystem::path& source,
                                    const std::filesystem::path& destination) {
  AttachmentCopyResult result;
  std::error_code ec;
  if (!std::filesystem::exists(source, ec) || ec) {
    result.error = "附件源路径不存在或无法访问";
    return result;
  }
  const bool directory = std::filesystem::is_directory(source, ec);
  if (ec) {
    result.error = "无法读取附件类型";
    return result;
  }
  if (!directory && !std::filesystem::is_regular_file(source, ec)) {
    result.error = "仅支持复制普通文件或目录";
    return result;
  }
  if (std::filesystem::exists(destination, ec) || ec) {
    result.error = "附件导入目标已存在";
    return result;
  }
  std::filesystem::create_directories(destination.parent_path(), ec);
  if (ec) {
    result.error = "无法创建附件导入目录：" + ec.message();
    return result;
  }
  if (directory) {
    std::filesystem::copy(source, destination,
                          std::filesystem::copy_options::recursive, ec);
  } else {
    std::filesystem::copy_file(source, destination,
                               std::filesystem::copy_options::none, ec);
  }
  if (ec) {
    result.error = "复制附件失败：" + ec.message();
    std::error_code cleanup;
    std::filesystem::remove_all(destination, cleanup);
    return result;
  }
  result.ok = true;
  return result;
}

}  // namespace ft::ai
