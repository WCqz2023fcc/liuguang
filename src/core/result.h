#pragma once

#include <utility>
#include <variant>

#include "core/error.h"

namespace ft::core {

// A value or an actionable error. T must not be Error.
template <typename T>
class Result {
 public:
  Result(T value) : state_(std::move(value)) {}
  Result(Error error) : state_(std::move(error)) {}

  [[nodiscard]] bool ok() const noexcept { return std::holds_alternative<T>(state_); }
  explicit operator bool() const noexcept { return ok(); }

  [[nodiscard]] const T& value() const { return std::get<T>(state_); }
  T& value() { return std::get<T>(state_); }
  T&& take() { return std::move(std::get<T>(state_)); }
  [[nodiscard]] const Error& error() const { return std::get<Error>(state_); }

 private:
  std::variant<T, Error> state_;
};

}  // namespace ft::core
