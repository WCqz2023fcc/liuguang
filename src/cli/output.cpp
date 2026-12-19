#include "cli/output.h"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <iostream>
#include <map>
#include <string_view>
#include <utility>

#include "nlohmann/json.hpp"

namespace ft::cli {
namespace {

bool is_safe_shell_char(char c) {
  const auto byte = static_cast<unsigned char>(c);
  return std::isalnum(byte) != 0 || c == '_' || c == '-' || c == '.' || c == '/' || c == ':' ||
         c == '@' || c == '%' || c == '+' || c == '=' || c == ',';
}

std::string shell_quote(std::string_view arg) {
  if (arg.empty()) {
    return "''";
  }
  bool safe = true;
  for (char c : arg) {
    if (!is_safe_shell_char(c)) {
      safe = false;
      break;
    }
  }
  if (safe) {
    return std::string(arg);
  }

  std::string out;
  out.push_back('\'');
  for (char c : arg) {
    if (c == '\'') {
      out += "'\\''";
    } else {
      out.push_back(c);
    }
  }
  out.push_back('\'');
  return out;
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
    std::cerr << "ft: warning: " << warning << '\n';
  }
}

}  // namespace

std::string format_argv(const std::vector<std::string>& argv) {
  std::string out;
  for (std::size_t i = 0; i < argv.size(); ++i) {
    if (i != 0) {
      out.push_back(' ');
    }
    out += shell_quote(argv[i]);
  }
  return out;
}

void print_error(const core::Error& error) {
  std::cerr << "ft: error: " << error.message << '\n';
  if (!error.detail.empty()) {
    std::cerr << error.detail;
    if (error.detail.back() != '\n') {
      std::cerr << '\n';
    }
  }
}

void print_dry_run(const std::vector<domain::Command>& commands, bool json) {
  if (json) {
    nlohmann::json document;
    document["commands"] = nlohmann::json::array();
    for (const auto& command : commands) {
      document["commands"].push_back(command.argv);
    }
    std::cout << document.dump(2) << '\n';
    return;
  }
  for (const auto& command : commands) {
    std::cout << format_argv(command.argv) << '\n';
  }
}

void print_devices(const std::vector<domain::Device>& devices,
                   const std::vector<std::string>& warnings, bool json) {
  if (json) {
    nlohmann::json document;
    document["devices"] = nlohmann::json::array();
    for (const auto& device : devices) {
      nlohmann::json item;
      item["serial"] = device.serial;
      item["transport"] = std::string(domain::to_string(device.transport));
      item["state"] = std::string(domain::to_string(device.state));
      item["raw_state"] = device.raw_state;
      nlohmann::json properties = nlohmann::json::object();
      for (const auto& [key, value] : device.properties) {
        properties[key] = value;
      }
      item["properties"] = std::move(properties);
      document["devices"].push_back(std::move(item));
    }
    document["warnings"] = warnings;
    std::cout << document.dump(2) << '\n';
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

}  // namespace ft::cli
