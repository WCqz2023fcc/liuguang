#pragma once

#include "platform/process.h"

namespace ft::services {

// Observation commands should keep a normal tool timeout. Write/backup
// commands usually use timeout == 0 so an in-progress transfer is never killed
// by a short default timeout.
struct OperationProcessOptions {
  platform::ProcessOptions observe;
  platform::ProcessOptions execute;
};

}  // namespace ft::services
