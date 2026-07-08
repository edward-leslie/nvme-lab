#pragma once

#include <cstring>
#include <format>
#include <string>
#include <variant>

namespace nvmelab {

struct syscall_error {
  int number;
};

inline auto message(syscall_error e) -> std::string {
  return std::strerror(e.number);
}

struct logical_error {
  std::string what;
};

inline auto message(logical_error const& e) -> std::string {
  return e.what;
}

template <typename Cause>
struct error {
  std::string context;
  Cause cause;
};

template <typename Cause>
auto message(error<Cause> const& e) -> std::string {
  return std::format("{}: {}", e.context, message(e.cause));
}

template <typename... Ts>
auto message(std::variant<Ts...> const& v) -> std::string {
  return std::visit([](auto const& e) { return message(e); }, v);
}

using failure = error<std::variant<syscall_error, logical_error>>;

}
