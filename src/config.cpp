#include "src/config.h"

#include <rfl.hpp>
#include <rfl/json.hpp>

#include <array>

// Vectors are written as [x, y, z]; the sex filter as a word.
namespace rfl {
template <>
struct Reflector<phys::Vec3> {
  using ReflType = std::array<float, 3>;
  static phys::Vec3 to(const ReflType& v) noexcept { return {v[0], v[1], v[2]}; }
  static ReflType from(const phys::Vec3& v) { return {v.x, v.y, v.z}; }
};
template <>
struct Reflector<phys::world::Sex> {
  using ReflType = std::string;
  static phys::world::Sex to(const ReflType& v) noexcept {
    return v == "female" ? phys::world::Sex::kFemale
           : v == "male" ? phys::world::Sex::kMale
                         : phys::world::Sex::kAny;
  }
  static ReflType from(const phys::world::Sex& v) {
    return v == phys::world::Sex::kFemale ? "female" : v == phys::world::Sex::kMale ? "male" : "any";
  }
};
}  // namespace rfl

namespace phys::config {

std::string Write(const File& file) {
  return rfl::json::write<rfl::CamelCaseToSnakeCase>(file, rfl::json::pretty) + "\n";
}

bool Read(const std::string& text, File& out, std::string& error) {
  auto result = rfl::json::read<File, rfl::CamelCaseToSnakeCase, rfl::DefaultIfMissing>(text);
  if (!result) {
    error = result.error().what();
    return false;
  }
  out = std::move(*result);
  return true;
}

}  // namespace phys::config
