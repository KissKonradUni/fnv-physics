#include "src/softbody.h"

#include <algorithm>
#include <cmath>

namespace phys::soft {
namespace {

constexpr float kTwoPi = 6.28318530718f;

void Clear(Particle& particle) {
  particle.offset = particle.previous = {};
  particle.lastVelocity = {};
  particle.lastAngularVelocity = {};
  particle.smoothedAcceleration = particle.smoothedAngularAcceleration = {};
  particle.lastStep = 0;
}

void Remember(Particle& particle, const Vec3& target, const Mat3& anchor, float seconds) {
  particle.lastTarget = target;
  particle.lastAnchor = anchor;
  particle.lastFrame = seconds;
}

// Keeps the offset inside the limit ellipsoid along the anchor's axes. Like Pezzza's
// constraints it moves the position only: the overshoot turns into lost velocity.
bool Limit(Particle& particle, const Mat3& anchor, const Vec3& limit) {
  const Vec3 local = anchor.TransposeTimes(particle.offset);
  const Vec3 scaled{local.x / limit.x, local.y / limit.y, local.z / limit.z};
  const float extent = Dot(scaled, scaled);
  if (extent <= 1.0f) return false;
  particle.offset = anchor * (local / std::sqrt(extent));
  return true;
}

}  // namespace

UnitMap MakeUnitMap(const Shape& shape, const Transform& parentToSpace) {
  // space -> parent -> shape axes (centre at the origin) -> divided by the radii
  const Transform spaceToParent = parentToSpace.Inverted();
  const Mat3 axes = EulerDegrees(shape.rotationDegrees);
  Mat3 inverseRadii;
  inverseRadii.m[0][0] = 1 / shape.radii.x;
  inverseRadii.m[1][1] = 1 / shape.radii.y;
  inverseRadii.m[2][2] = 1 / shape.radii.z;
  const Mat3 toShape = inverseRadii * axes.Transposed();
  // u = toShape * (spaceToParent(p) - centre)
  UnitMap map;
  Mat3 scaledRotate = spaceToParent.rotate;
  for (auto& row : scaledRotate.m)
    for (float& value : row) value *= spaceToParent.scale;
  map.linear = toShape * scaledRotate;
  map.offset = toShape * (spaceToParent.translate - shape.centre);
  return map;
}

MeshEllipsoid InMesh(const Shape& shape, const Mat3& axes, const Transform& boneToMesh,
                     const Vec3& boneOffset) {
  MeshEllipsoid out;
  out.map = MakeUnitMap(shape, boneToMesh * Transform{axes, {}, 1});
  out.displacement = boneToMesh.ApplyDirection(boneOffset) * shape.strength;
  out.falloff = shape.falloff;
  out.centre = boneToMesh.Apply(axes * shape.centre);
  out.inflate = shape.inflate;
  return out;
}

Vec3 Deformed(const MeshEllipsoid& ellipsoid, const Vec3& point) {
  const float w = Weight(ellipsoid.map, point, ellipsoid.falloff);
  return ellipsoid.displacement * w + (point - ellipsoid.centre) * (ellipsoid.inflate * w);
}

float Weight(const UnitMap& map, const Vec3& point, float falloff) {
  const Vec3 u = map.Apply(point);
  const float t = std::max(1.0f - Dot(u, u), 0.0f);
  return std::pow(t, falloff);
}

StepInfo Step(Particle& particle, const Dynamics& dynamics, const Vec3& target,
              const Mat3& anchor, float seconds) {
  StepInfo info;
  if (!(seconds > 0)) return info;  // paused (or a broken clock): nothing moves
  seconds = std::min(seconds, kMaxFrameSeconds);
  if (!particle.primed) {
    Clear(particle);
    Remember(particle, target, anchor, seconds);
    particle.primed = true;
    return info;
  }
  const Vec3 moved = target - particle.lastTarget;
  if (Length(moved) > dynamics.resetDistance || !Finite(target) || !Finite(particle.offset)) {
    Clear(particle);
    Remember(particle, target, anchor, seconds);
    ++particle.resets;
    info.reset = true;
    return info;
  }
  // The target's acceleration over the frame boundary (backward differences).
  const Vec3 velocity = moved / seconds;
  const float between = 0.5f * (seconds + particle.lastFrame);
  // The backward difference describes the previous frame boundary. On a turning body that is
  // a frame behind in direction (the centripetal part points where it pointed then), so it is
  // carried forward by the anchor's rotation over the frame. The low-pass (exact for any frame
  // length) runs in the anchor's local frame, where a steady turn is constant: filtering in
  // world axes would rotate the centripetal part backwards by atan(ω·smoothing).
  const Mat3 frameRotation = anchor * particle.lastAnchor.Transposed();
  const float blend =
      dynamics.smoothing > 0 ? 1.0f - std::exp(-seconds / dynamics.smoothing) : 1.0f;
  const Vec3 rawAcceleration =
      frameRotation * ((velocity - particle.lastVelocity) / between);
  particle.smoothedAcceleration +=
      (anchor.TransposeTimes(rawAcceleration) - particle.smoothedAcceleration) * blend;
  info.targetAcceleration = anchor * particle.smoothedAcceleration;
  // Rotational inertia: Euler and centripetal terms of the anchor's turning at the lever.
  info.angularVelocity = AngularVelocity(particle.lastAnchor, anchor, seconds);
  const Vec3 rawAngularAcceleration =
      (info.angularVelocity - particle.lastAngularVelocity) / between;
  particle.smoothedAngularAcceleration +=
      (anchor.TransposeTimes(rawAngularAcceleration) - particle.smoothedAngularAcceleration) *
      blend;
  const Vec3 angularAcceleration = anchor * particle.smoothedAngularAcceleration;
  const Vec3 lever = anchor * dynamics.lever;
  info.rotationAcceleration =
      Cross(angularAcceleration, lever) +
      Cross(info.angularVelocity, Cross(info.angularVelocity, lever));
  const Vec3 external = Vec3{0, 0, -kGravity * dynamics.gravity} -
                        info.targetAcceleration * dynamics.inertia -
                        info.rotationAcceleration * dynamics.rotation;

  const int substeps =
      std::clamp(int(std::ceil(seconds / kMaxSubstepSeconds)), 1, kMaxSubsteps);
  const float h = seconds / float(substeps);
  const float omega = kTwoPi * dynamics.frequency;
  const float spring = omega * omega;
  // velocity decay of a damped oscillator over one substep: exp(-2 ζ ω h)
  const float decay = std::exp(-2.0f * dynamics.damping * omega * h);
  for (int i = 0; i < substeps; ++i) {
    const float previousStep = particle.lastStep > 0 ? particle.lastStep : h;
    const float ratio = h / previousStep;
    const Vec3 acceleration = external - particle.offset * spring;
    // Damping is internal to the tissue: it resists motion relative to the turning body, not
    // to the world. The part of the step that only carries the offset round with the anchor's
    // rotation (ω × o) is kept undamped; damping world velocity instead drags a steady offset
    // backwards for as long as the body keeps turning.
    const Vec3 carried = Cross(info.angularVelocity, particle.offset) * h;
    const Vec3 moved = (particle.offset - particle.previous) * ratio;
    const Vec3 next = particle.offset + carried + (moved - carried) * decay +
                      acceleration * (h * (h + previousStep) * 0.5f);
    particle.previous = particle.offset;
    particle.offset = next;
    particle.lastStep = h;
    info.limited |= Limit(particle, anchor, dynamics.limit);
  }
  Remember(particle, target, anchor, seconds);
  particle.lastVelocity = velocity;
  particle.lastAngularVelocity = info.angularVelocity;
  info.substeps = substeps;
  return info;
}

void Reset(Particle& particle) {
  Clear(particle);
  particle.primed = false;
}

Vec3 LocalOffset(const Particle& particle, const Mat3& anchor, float anchorScale) {
  return anchor.TransposeTimes(particle.offset) / anchorScale;
}

Vec3 AngularVelocity(const Mat3& from, const Mat3& to, float seconds) {
  // delta = to * from^T (world-space rotation over the frame) as axis * angle
  const Mat3 delta = to * from.Transposed();
  const float trace = delta.m[0][0] + delta.m[1][1] + delta.m[2][2];
  const float cosine = std::clamp((trace - 1.0f) * 0.5f, -1.0f, 1.0f);
  const Vec3 skew{delta.m[2][1] - delta.m[1][2], delta.m[0][2] - delta.m[2][0],
                  delta.m[1][0] - delta.m[0][1]};  // 2 sin(angle) * axis
  const float twiceSine = Length(skew);
  if (twiceSine < 1e-7f || !(seconds > 0)) return {};
  const float angle = std::atan2(0.5f * twiceSine, cosine);
  return skew * (angle / (twiceSine * seconds));
}

Mat3 SwingRotation(const Vec3& rest, const Vec3& current, float maxRadians) {
  const float restLength = Length(rest), currentLength = Length(current);
  if (restLength < 1e-6f || currentLength < 1e-6f) return Mat3::Identity();
  const Vec3 from = rest / restLength, to = current / currentLength;
  const Vec3 axis = Cross(from, to);
  const float sine = Length(axis);
  const float cosine = std::clamp(Dot(from, to), -1.0f, 1.0f);
  if (sine < 1e-6f) return Mat3::Identity();  // parallel (or exactly opposite: no swing)
  const float angle = std::min(std::atan2(sine, cosine), maxRadians);
  return AxisAngle(axis / sine, angle);
}

}  // namespace phys::soft
