#include <iostream>
#include <string>

#include "ai/ai_dsh.h"
#include "ai/ai_profile.h"
#include "ai/ai_settings.h"

// Developer helper used by real-DSH integration checks. It calls the same
// profile generation and overlay code as the GUI.
int main(int argc, char** argv) {
  if (argc < 3) {
  std::cerr << "usage: ft_ai_profile_tool <data-dir> "
                 "<ensure|status|prompt on|off|overlay base-url model [standard|extended|full]>\n";
    return 2;
  }
  const ft::ai::Paths paths = ft::ai::Paths::for_data_dir(argv[1]);
  const std::string command = argv[2];
  ft::ai::ProfileResult result;
  if (command == "ensure") {
    result = ft::ai::ensure_profile(paths);
  } else if (command == "status") {
    std::cout << "installed=" << ft::ai::assistant_prompt_bundle_installed(paths)
              << " switch=" << ft::ai::assistant_prompt_switch_enabled(paths)
              << " active=" << ft::ai::assistant_prompt_active(paths, true) << "\n";
    return 0;
  } else if (command == "prompt" && argc >= 4) {
    const std::string value = argv[3];
    if (value != "on" && value != "off") {
      std::cerr << "prompt expects on or off\n";
      return 2;
    }
    result = ft::ai::ensure_profile(paths);
    if (result.ok) {
      const ft::ai::ProfileResult switched =
          ft::ai::set_assistant_prompt_enabled(paths, value == "on");
      if (!switched.ok) {
        result = switched;
      }
    }
  } else if (command == "overlay" && argc >= 5) {
    result = ft::ai::ensure_profile(paths);
    if (!result.ok) {
      std::cerr << result.error << "\n";
      return 1;
    }
    ft::ai::Settings settings;
    settings.enabled = true;
    settings.api_source = ft::ai::ApiSource::Byok;
    settings.base_url = argv[3];
    settings.model = argv[4];
    if (argc >= 6) {
      const auto level = ft::ai::access_level_from_token(argv[5]);
      if (!level.has_value()) {
        std::cerr << "access level must be standard, extended or full\n";
        return 2;
      }
      settings.access_level = *level;
    }
    const bool active = ft::ai::assistant_prompt_active(paths, true);
    result = ft::ai::write_model_overlay(paths, settings, active);
    if (!result.ok) {
      std::cerr << result.error << "\n";
      return 1;
    }
    std::cout << "overlay active=" << active << "\n";
  } else {
    std::cerr << "unknown command\n";
    return 2;
  }
  if (!result.ok) {
    std::cerr << result.error << "\n";
    return 1;
  }
  if (!result.warning.empty()) {
    std::cerr << "warning: " << result.warning << "\n";
  }
  std::cout << "installed=" << ft::ai::assistant_prompt_bundle_installed(paths)
            << " switch=" << ft::ai::assistant_prompt_switch_enabled(paths)
            << " active=" << ft::ai::assistant_prompt_active(paths, true) << "\n";
  return 0;
}
