#include "ai/ai_models.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <sstream>

#include <nlohmann/json.hpp>

namespace ft::ai {
namespace {

std::string trim_copy(std::string_view value) {
  const auto not_space = [](unsigned char character) {
    return std::isspace(character) == 0;
  };
  const auto begin = std::find_if(value.begin(), value.end(), not_space);
  if (begin == value.end()) {
    return {};
  }
  const auto end = std::find_if(value.rbegin(), value.rend(), not_space).base();
  return std::string(begin, end);
}

std::string compact_single_line(std::string value, std::size_t limit) {
  std::string output;
  output.reserve(std::min(value.size(), limit));
  bool previous_space = false;
  for (const char character : value) {
    const unsigned char byte = static_cast<unsigned char>(character);
    if (std::isspace(byte) != 0 || byte < 0x20) {
      if (!previous_space && !output.empty()) {
        output.push_back(' ');
      }
      previous_space = true;
      continue;
    }
    previous_space = false;
    if (output.size() < limit) {
      output.push_back(character);
    }
  }
  while (!output.empty() && output.back() == ' ') {
    output.pop_back();
  }
  if (value.size() > limit && output.size() >= limit) {
    output += "…";
  }
  return output;
}

std::string server_message(std::string_view body) {
  try {
    const nlohmann::json document = nlohmann::json::parse(body);
    if (!document.is_object()) {
      return {};
    }
    const auto read = [](const nlohmann::json& value) -> std::string {
      if (value.is_string()) {
        return value.get<std::string>();
      }
      return {};
    };
    if (document.contains("error")) {
      const nlohmann::json& error = document.at("error");
      if (error.is_object()) {
        for (const char* key : {"message", "detail", "type"}) {
          const auto found = error.find(key);
          if (found != error.end()) {
            const std::string message = read(*found);
            if (!message.empty()) {
              return compact_single_line(message, 300);
            }
          }
        }
      } else if (error.is_string()) {
        return compact_single_line(error.get<std::string>(), 300);
      }
    }
    for (const char* key : {"message", "detail"}) {
      const auto found = document.find(key);
      if (found != document.end()) {
        const std::string message = read(*found);
        if (!message.empty()) {
          return compact_single_line(message, 300);
        }
      }
    }
  } catch (const std::exception&) {
  }
  return {};
}

}  // namespace

std::string effective_base_url(std::string_view base_url) {
  std::string value = trim_copy(base_url);
  while (!value.empty() && value.back() == '/') {
    value.pop_back();
  }
  if (value.empty()) {
    return kDefaultBaseUrl;
  }
  return value;
}

std::string models_endpoint(std::string_view base_url) {
  return effective_base_url(base_url) + "/models";
}

ModelListResult parse_model_list(std::string_view body) {
  ModelListResult result;
  nlohmann::json document;
  try {
    document = nlohmann::json::parse(body);
  } catch (const std::exception& error) {
    result.error = "模型列表响应不是有效的 JSON：" + std::string(error.what());
    return result;
  }
  if (!document.is_object()) {
    result.error = "模型列表响应必须是 JSON 对象";
    return result;
  }

  const nlohmann::json* entries = nullptr;
  for (const char* key : {"data", "models"}) {
    const auto found = document.find(key);
    if (found != document.end()) {
      if (!found->is_array()) {
        result.error = std::string("模型列表响应中的 ") + key + " 必须是数组";
        return result;
      }
      entries = &*found;
      break;
    }
  }
  if (entries == nullptr) {
    result.error = "模型列表响应缺少 data 数组";
    return result;
  }

  std::vector<std::string> ids;
  for (const nlohmann::json& entry : *entries) {
    std::string id;
    if (entry.is_string()) {
      id = entry.get<std::string>();
    } else if (entry.is_object()) {
      const auto found = entry.find("id");
      if (found != entry.end() && found->is_string()) {
        id = found->get<std::string>();
      }
    }
    id = trim_copy(id);
    if (!id.empty()) {
      ids.push_back(std::move(id));
    }
  }
  if (ids.empty()) {
    result.error = "模型列表为空";
    return result;
  }
  std::sort(ids.begin(), ids.end());
  ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
  result.ok = true;
  result.models = std::move(ids);
  return result;
}

std::string model_list_http_error(int status, std::string_view body) {
  std::ostringstream message;
  message << "获取模型列表失败（HTTP " << status << "）";
  const std::string detail = server_message(body);
  if (!detail.empty()) {
    message << "：" << detail;
  }
  return message.str();
}

}  // namespace ft::ai
