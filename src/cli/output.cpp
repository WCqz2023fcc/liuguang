#include "cli/output.h"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <map>
#include <string_view>
#include <utility>

#include "core/text.h"
#include "core/version.h"
#include "nlohmann/json.hpp"
#include "platform/process.h"
#include "services/device_service.h"

namespace ft::cli {
namespace {

std::string clean(std::string_view value) {
  return platform::sanitize_output(std::string(value));
}

std::string dump_json(const nlohmann::json& document) {
  return document.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
}

std::vector<std::string> clean_list(const std::vector<std::string>& values) {
  std::vector<std::string> cleaned;
  cleaned.reserve(values.size());
  for (const auto& value : values) {
    cleaned.push_back(clean(value));
  }
  return cleaned;
}

nlohmann::json error_to_json(const core::Error& error) {
  nlohmann::json item;
  item["code"] = core::exit_code_value(error.code);
  item["code_name"] = std::string(core::error_code_name(error.code));
  item["message"] = clean(error.message);
  item["hint"] = clean(error.hint);
  item["context"] = clean_list(error.context);
  if (error.exit_status.has_value()) {
    item["exit_status"] = *error.exit_status;
  } else {
    item["exit_status"] = nullptr;
  }
  return item;
}

std::string join_properties(const std::map<std::string, std::string>& properties) {
  std::string out;
  for (const auto& [key, value] : properties) {
    if (!out.empty()) {
      out.push_back(' ');
    }
    out += key;
    out.push_back(':');
    out += value;
  }
  return out;
}

void print_warnings(const std::vector<std::string>& warnings) {
  for (const auto& warning : warnings) {
    std::cerr << "ft: warning: " << clean(warning) << '\n';
  }
}

}  // namespace

void print_error(const core::Error& error, bool json) {
  if (json) {
    nlohmann::json document;
    document["error"] = error_to_json(error);
    std::cout << dump_json(document) << '\n';
    return;
  }

  std::cerr << "ft: error: " << clean(error.message) << '\n';
  if (!error.hint.empty()) {
    std::cerr << "ft: hint: " << clean(error.hint) << '\n';
  }
  for (const auto& entry : error.context) {
    const std::string text = clean(entry);
    if (!text.empty()) {
      std::cerr << text;
    }
    if (text.empty() || text.back() != '\n') {
      std::cerr << '\n';
    }
  }
}

void print_version(bool json) {
  if (json) {
    nlohmann::json document;
    document["version"] = std::string(core::version());
    std::cout << dump_json(document) << '\n';
    return;
  }
  std::cout << "ft " << core::version() << '\n';
}

void print_dry_run(const std::vector<domain::Command>& commands, bool json) {
  const bool has_risk =
      std::any_of(commands.begin(), commands.end(),
                  [](const domain::Command& command) { return !command.risk_note.empty(); });
  if (json) {
    nlohmann::json document;
    document["commands"] = nlohmann::json::array();
    for (const auto& command : commands) {
      std::vector<std::string> argv;
      argv.reserve(command.argv.size());
      for (const auto& arg : command.argv) {
        argv.push_back(clean(arg));
      }
      document["commands"].push_back(std::move(argv));
    }
    if (has_risk) {
      document["risks"] = nlohmann::json::array();
      for (const auto& command : commands) {
        document["risks"].push_back(clean(command.risk_note));
      }
    }
    std::cout << dump_json(document) << '\n';
    return;
  }
  for (const auto& command : commands) {
    std::cout << core::format_argv(command.argv) << '\n';
  }
  for (const auto& command : commands) {
    if (!command.risk_note.empty()) {
      std::cerr << "ft: risk: " << clean(command.risk_note) << '\n';
    }
  }
}

void print_operation_result(const OperationOutput& result, bool json) {
  if (json) {
    nlohmann::json document;
    document["operation"] = clean(result.operation);
    document["serial"] = clean(result.serial);
    document["partition"] = clean(result.partition);
    document["image"] = clean(result.image);
    if (result.image_size.has_value()) {
      document["image_size"] = *result.image_size;
    } else {
      document["image_size"] = nullptr;
    }
    document["image_sha256"] = clean(result.image_sha256);
    document["risk"] = clean(result.risk_note);
    document["completed"] = true;
    std::cout << dump_json(document) << '\n';
    return;
  }

  if (result.operation == "flash") {
    std::cout << "flashed '" << clean(result.image) << "' to partition '"
              << clean(result.partition) << "' on device '" << clean(result.serial) << "'\n";
    return;
  }
  if (result.operation == "erase") {
    std::cout << "erased partition '" << clean(result.partition) << "' on device '"
              << clean(result.serial) << "'\n";
    return;
  }
  if (result.operation == "restore") {
    std::cout << "restored backup '" << clean(result.image) << "' to partition '"
              << clean(result.partition) << "' on device '" << clean(result.serial) << "'\n";
    return;
  }
  std::cout << "'" << clean(result.operation) << "' completed on device '"
            << clean(result.serial) << "'\n";
}

void print_reboot_result(const RebootOutput& result, bool json) {
  if (json) {
    nlohmann::json document;
    document["operation"] = "reboot";
    document["serial"] = clean(result.serial);
    document["target"] = clean(result.target);
    document["risk"] = clean(result.risk_note);
    document["completed"] = true;
    std::cout << dump_json(document) << '\n';
    return;
  }
  std::cout << "reboot to '" << clean(result.target) << "' requested on device '"
            << clean(result.serial) << "'\n";
}

void print_backup_result(const BackupOutput& result, bool json) {
  if (json) {
    nlohmann::json document;
    document["operation"] = "backup";
    document["serial"] = clean(result.serial);
    document["partition"] = clean(result.partition);
    document["image"] = clean(result.image);
    document["manifest"] = clean(result.manifest);
    document["image_size"] = result.image_size;
    document["image_sha256"] = clean(result.image_sha256);
    document["completed"] = true;
    std::cout << dump_json(document) << '\n';
    return;
  }
  std::cout << "backed up partition '" << clean(result.partition) << "' from device '"
            << clean(result.serial) << "' to '" << clean(result.image) << "' ("
            << result.image_size << " bytes, sha256 " << clean(result.image_sha256) << ")\n";
  std::cout << "manifest: " << clean(result.manifest) << '\n';
}

void print_verify_result(const VerifyOutput& result, bool json) {
  if (json) {
    nlohmann::json document;
    document["valid"] = true;
    document["image"] = clean(result.image);
    document["manifest"] = clean(result.manifest);
    document["partition"] = clean(result.partition);
    document["serial"] = clean(result.serial);
    document["image_size"] = result.image_size;
    document["image_sha256"] = clean(result.image_sha256);
    std::cout << dump_json(document) << '\n';
    return;
  }
  std::cout << "backup is valid: '" << clean(result.image) << "' (partition '"
            << clean(result.partition) << "', serial '" << clean(result.serial) << "', "
            << result.image_size << " bytes, sha256 " << clean(result.image_sha256) << ")\n";
}

void print_devices(const std::vector<domain::Device>& devices,
                   const std::vector<std::string>& warnings, bool json) {
  if (json) {
    nlohmann::json document;
    document["devices"] = nlohmann::json::array();
    for (const auto& device : devices) {
      nlohmann::json item;
      item["serial"] = clean(device.serial);
      item["transport"] = std::string(domain::to_string(device.transport));
      item["state"] = std::string(domain::to_string(device.state));
      item["raw_state"] = clean(device.raw_state);
      nlohmann::json properties = nlohmann::json::object();
      for (const auto& [key, value] : device.properties) {
        properties[clean(key)] = clean(value);
      }
      item["properties"] = std::move(properties);
      document["devices"].push_back(std::move(item));
    }
    document["warnings"] = clean_list(warnings);
    std::cout << dump_json(document) << '\n';
    return;
  }

  print_warnings(warnings);
  if (devices.empty()) {
    std::cerr << "No devices detected.\n";
    return;
  }

  std::size_t serial_width = 6;  // "SERIAL"
  std::size_t state_width = 5;   // "STATE"
  std::size_t transport_width = 9;  // "TRANSPORT"
  for (const auto& device : devices) {
    serial_width = std::max(serial_width, device.serial.size());
    state_width = std::max(state_width, domain::to_string(device.state).size());
    transport_width = std::max(transport_width, domain::to_string(device.transport).size());
  }

  std::cout << std::left << std::setw(static_cast<int>(serial_width)) << "SERIAL" << "  "
            << std::setw(static_cast<int>(state_width)) << "STATE" << "  "
            << std::setw(static_cast<int>(transport_width)) << "TRANSPORT" << "  DETAILS\n";
  for (const auto& device : devices) {
    std::cout << std::left << std::setw(static_cast<int>(serial_width)) << device.serial << "  "
              << std::setw(static_cast<int>(state_width))
              << domain::to_string(device.state) << "  "
              << std::setw(static_cast<int>(transport_width))
              << domain::to_string(device.transport) << "  " << join_properties(device.properties)
              << '\n';
  }
}

void print_wait_result(const services::WaitResult& result, bool json,
                       const core::Error* error) {
  if (json) {
    nlohmann::json document;
    document["reached"] = result.reached;
    document["serial"] = clean(result.serial);
    document["target"] = std::string(domain::to_string(result.target));
    if (result.target_device) {
      document["last_state"] = std::string(domain::to_string(result.target_device->state));
    } else {
      document["last_state"] = nullptr;
    }
    document["polls"] = result.polls;
    document["warnings"] = clean_list(result.warnings);
    if (error != nullptr) {
      document["error"] = error_to_json(*error);
    }
    std::cout << dump_json(document) << '\n';
    return;
  }

  print_warnings(result.warnings);
  if (result.reached) {
    const domain::DeviceState state =
        result.target_device ? result.target_device->state : result.target;
    std::cout << "device '" << clean(result.serial) << "' is in state '"
              << domain::to_string(state) << "'\n";
  }
}

void print_getvar_result(const services::GetvarResult& result, bool json) {
  if (json) {
    nlohmann::json document;
    document["serial"] = clean(result.serial);
    document["variable"] = clean(result.variable);
    document["entries"] = nlohmann::json::array();
    for (const auto& entry : result.entries) {
      nlohmann::json item;
      item["key"] = clean(entry.key);
      item["value"] = clean(entry.value);
      document["entries"].push_back(std::move(item));
    }
    document["warnings"] = clean_list(result.warnings);
    std::cout << dump_json(document) << '\n';
    return;
  }

  print_warnings(result.warnings);
  for (const auto& entry : result.entries) {
    std::cout << clean(entry.key) << ": " << clean(entry.value) << '\n';
  }
}

}  // namespace ft::cli
