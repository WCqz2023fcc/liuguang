#include "core/version.h"

#ifndef FT_VERSION
#error "FT_VERSION must be defined by the build system"
#endif

namespace ft::core {

std::string_view version() {
  return FT_VERSION;
}

}  // namespace ft::core
