// Small 3D math in the engine's conventions (Gamebryo): row-major 3x3 rotation matrices that
// act on column vectors (v' = R v), transforms applied as world = R * (s * local) + t.
// Platform independent and header-only; unit-tested natively.
#pragma once
#include <cmath>

namespace phys {

struct Vec3 {
  float x = 0, y = 0, z = 0;
  constexpr Vec3() = default;
  constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
  constexpr Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
  constexpr Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
  constexpr Vec3 operator-() const { return {-x, -y, -z}; }
  constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
  constexpr Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
  constexpr Vec3& operator+=(const Vec3& o) { return *this = *this + o; }
  constexpr Vec3& operator-=(const Vec3& o) { return *this = *this - o; }
  constexpr Vec3& operator*=(float s) { return *this = *this * s; }
};
constexpr Vec3 operator*(float s, const Vec3& v) { return v * s; }
constexpr float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr Vec3 Cross(const Vec3& a, const Vec3& b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
constexpr Vec3 Mul(const Vec3& a, const Vec3& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline float Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }
inline bool Finite(const Vec3& v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// Row-major: m[row][column].
struct Mat3 {
  float m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  static constexpr Mat3 Identity() { return {}; }
  constexpr Vec3 operator*(const Vec3& v) const {
    return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z,
            m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
            m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
  }
  constexpr Mat3 operator*(const Mat3& o) const {
    Mat3 r;
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j)
        r.m[i][j] = m[i][0] * o.m[0][j] + m[i][1] * o.m[1][j] + m[i][2] * o.m[2][j];
    return r;
  }
  constexpr Mat3 Transposed() const {
    Mat3 r;
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) r.m[i][j] = m[j][i];
    return r;
  }
  // The inverse of a rotation is its transpose.
  constexpr Vec3 TransposeTimes(const Vec3& v) const { return Transposed() * v; }
};

// Rotation from Euler angles in degrees, applied X then Y then Z (R = Rz * Ry * Rx).
inline Mat3 EulerDegrees(const Vec3& degrees) {
  constexpr float kRadians = 3.14159265358979f / 180.0f;
  const float cx = std::cos(degrees.x * kRadians), sx = std::sin(degrees.x * kRadians);
  const float cy = std::cos(degrees.y * kRadians), sy = std::sin(degrees.y * kRadians);
  const float cz = std::cos(degrees.z * kRadians), sz = std::sin(degrees.z * kRadians);
  Mat3 rx, ry, rz;
  rx.m[1][1] = cx, rx.m[1][2] = -sx, rx.m[2][1] = sx, rx.m[2][2] = cx;
  ry.m[0][0] = cy, ry.m[0][2] = sy, ry.m[2][0] = -sy, ry.m[2][2] = cy;
  rz.m[0][0] = cz, rz.m[0][1] = -sz, rz.m[1][0] = sz, rz.m[1][1] = cz;
  return rz * ry * rx;
}

// Rotation by `radians` about a unit axis (Rodrigues).
inline Mat3 AxisAngle(const Vec3& axis, float radians) {
  const float c = std::cos(radians), s = std::sin(radians), t = 1 - c;
  const float x = axis.x, y = axis.y, z = axis.z;
  Mat3 r;
  r.m[0][0] = t * x * x + c, r.m[0][1] = t * x * y - s * z, r.m[0][2] = t * x * z + s * y;
  r.m[1][0] = t * x * y + s * z, r.m[1][1] = t * y * y + c, r.m[1][2] = t * y * z - s * x;
  r.m[2][0] = t * x * z - s * y, r.m[2][1] = t * y * z + s * x, r.m[2][2] = t * z * z + c;
  return r;
}

// NiTransform layout: rotate (3x3), translate, scale (uniform).
struct Transform {
  Mat3 rotate;
  Vec3 translate;
  float scale = 1;

  constexpr Vec3 Apply(const Vec3& local) const { return rotate * (local * scale) + translate; }
  constexpr Vec3 ApplyDirection(const Vec3& local) const { return rotate * (local * scale); }
  constexpr Vec3 Inverse(const Vec3& world) const {
    return rotate.TransposeTimes(world - translate) / scale;
  }
  constexpr Vec3 InverseDirection(const Vec3& world) const {
    return rotate.TransposeTimes(world) / scale;
  }
  // this ∘ other: applies `other` first.
  constexpr Transform operator*(const Transform& other) const {
    return {rotate * other.rotate, Apply(other.translate), scale * other.scale};
  }
  constexpr Transform Inverted() const {
    const Mat3 inverse = rotate.Transposed();
    return {inverse, inverse * (-translate) / scale, 1 / scale};
  }
};
static_assert(sizeof(Transform) == 0x34, "NiTransform is 0x34 bytes");

}  // namespace phys
