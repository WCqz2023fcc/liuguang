#include <CLI/CLI.hpp>

#include <iostream>
#include <string>

#include "core/version.h"

int main(int argc, char** argv) {
  CLI::App app{"ft - Android flashing tool"};
  bool version_flag = false;
  app.add_flag("--version", version_flag, "Print version and exit");

  auto* version_cmd = app.add_subcommand("version", "Print version and exit");

  if (argc == 1) {
    std::cout << app.help();
    return 2;
  }

  try {
    app.parse(argc, argv);
  } catch (const CLI::ParseError& e) {
    const int rc = app.exit(e);
    return rc == 0 ? 0 : 2;
  }

  if (version_flag || version_cmd->parsed()) {
    std::cout << "ft " << ft::core::version() << '\n';
    return 0;
  }

  std::cout << app.help();
  return 2;
}
