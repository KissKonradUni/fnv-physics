// Soft-body regions: the ellipsoid falloff and the particle that drives it (DESIGN.md §4, §5).
// Platform independent: the same code runs in the game and in the native tests
// (tests/physics_test.cpp). Units are game units (about 70 per metre) and seconds.
//
// The particle simulates the region's offset from its target (where the region sits when
// rigid) in the anchor's moving frame. Only the target's acceleration and gravity drive it,
// so an actor moving at constant speed shows no lag; steps, stops, turns and bobbing make it
// swing. Integration is Verlet on positions (position and previous position, no stored
// velocity, constraints project the position only; after Pezzza's VerletSFML), with each
// frame split into equal substeps and time-corrected for changing step lengths.
#pragma once
#include <cstdint>

#include "src/math.h"

namespace phys::soft {

// 9.81 m/s² at the engine's scale of about 70 units per metre.
inline constexpr float kGravity = 686.7f;
inline constexpr float kMaxFrameSeconds = 0.1f;   // a longer frame is a hitch: clamped
inline constexpr float kMaxSubstepSeconds = 1.0f / 240.0f;
inline constexpr int kMaxSubsteps = 32;

// --- Shape and falloff ----------------------------------------------------------------------

// An ellipsoid in some parent frame (an anchor bone's local frame in the game).
struct Shape {
  Vec3 centre;              // in the parent frame
  Vec3 rotationDegrees;     // orientation of its axes in the parent frame (X, then Y, then Z)
  Vec3 radii{6, 6, 6};      // semi-axes along its own axes
  float strength = 1;       // multiplies the displacement
  float falloff = 1.5f;     // exponent: 1 soft, higher tighter (> 0)
  // Static inflate (> 0) or deflate (< 0): points move away from (towards) the centre by
  // (p - centre) * inflate * weight, on top of the simulated displacement.
  float inflate = 0;
};

// Affine map from a space to unit-ellipsoid coordinates: u = linear * p + offset.
struct UnitMap {
  Mat3 linear;
  Vec3 offset;
  Vec3 Apply(const Vec3& p) const { return linear * p + offset; }
};

// The unit map of `shape` for points given in a space where the shape's parent frame is
// `parentToSpace`. For the parent frame itself pass an identity transform.
UnitMap MakeUnitMap(const Shape& shape, const Transform& parentToSpace);

// The falloff weight of a point: max(1 - |u|², 0)^falloff, 1 at the centre, 0 on the surface
// and outside. This is the reference the GPU patch reproduces.
float Weight(const UnitMap& map, const Vec3& point, float falloff);

// One ellipsoid as a skinned mesh sees it (DESIGN.md §5): the unit map and the displacement in
// the mesh's bind space, which is where the GPU patch evaluates them. `boneToMesh` is the
// region bone's frame in that space (skin-to-bone of the skin bone the region hangs from,
// inverted, after the rest chain down to the region bone); `axes` the shape's parent axes in
// the bone's frame; `boneOffset` the particle's offset in the bone's frame (LocalOffset).
struct MeshEllipsoid {
  UnitMap map;
  Vec3 displacement;  // strength already applied
  float falloff = 1;
  Vec3 centre;        // in mesh space
  float inflate = 0;
};
// Where a mesh point moves under one ellipsoid (the CPU reference of the GPU patch).
Vec3 Deformed(const MeshEllipsoid& ellipsoid, const Vec3& point);
MeshEllipsoid InMesh(const Shape& shape, const Mat3& axes, const Transform& boneToMesh,
                     const Vec3& boneOffset);

// --- Dynamics -------------------------------------------------------------------------------

struct Dynamics {
  float frequency = 3.0f;   // natural frequency of the spring, Hz
  float damping = 0.25f;    // damping ratio: 1 critical, below that it swings
  float gravity = 1.0f;     // multiplies kGravity (sag is gravity / (2π frequency)²)
  float inertia = 1.0f;     // how much of the target's linear acceleration the region feels
  // Rotational inertia: the region's mass reaches `lever` (anchor-local units) from the
  // anchor's origin, so the anchor's turning adds α × r + ω × (ω × r), scaled by `rotation`.
  // The target point's own motion on its circle is already part of the linear acceleration.
  Vec3 lever{0, 0, 0};
  float rotation = 1.0f;
  Vec3 limit{3, 3, 3};      // largest offset along the anchor's axes, units
  float resetDistance = 200.0f;  // a target jump larger than this in one frame resets
  // Low-pass time constant of the accelerations, seconds. World positions near 1e5 units are
  // quantized to about 0.008 units (float), and a second difference of them at 144 fps is
  // noise of several hundred units/s²: comparable to a walking bob. 0 disables.
  float smoothing = 0.025f;
};

struct Particle {
  Vec3 offset, previous;      // world-space offset from the target, now and one substep ago
  Vec3 lastTarget, lastVelocity;
  Mat3 lastAnchor;
  Vec3 lastAngularVelocity;   // world space, radians per second
  // low-passed accelerations, kept in the anchor's local frame (a steady turn looks constant
  // there, so the filter adds no lag to it)
  Vec3 smoothedAcceleration, smoothedAngularAcceleration;
  float lastStep = 0;         // length of the previous substep (time-corrected Verlet)
  float lastFrame = 0;        // length of the previous frame
  bool primed = false;
  uint32_t resets = 0;
};

struct StepInfo {
  int substeps = 0;
  bool reset = false, limited = false;
  Vec3 targetAcceleration;   // linear, of the target point
  Vec3 rotationAcceleration;  // from the anchor's turning at the lever
  Vec3 angularVelocity;
};

// Advances the particle by one game frame of `seconds` (0 while paused: nothing moves).
// `target` is the rigid position this frame (world), `anchor` the anchor's world rotation:
// its frame-to-frame change gives the angular velocity, and it orients the limit.
StepInfo Step(Particle& particle, const Dynamics& dynamics, const Vec3& target,
              const Mat3& anchor, float seconds);

// Forgets the motion; the next Step primes it at its target again.
void Reset(Particle& particle);

// The offset in the anchor's local frame (what deforms meshes and the debug view shows).
Vec3 LocalOffset(const Particle& particle, const Mat3& anchor, float anchorScale);

// --- Swing (holstered weapons) ------------------------------------------------------------

// The angular velocity (world, radians per second) that turns `from` into `to` in `seconds`.
Vec3 AngularVelocity(const Mat3& from, const Mat3& to, float seconds);

// The rotation that turns direction `rest` towards `current`, limited to `maxRadians`.
// Both need not be unit length; a degenerate input gives the identity.
Mat3 SwingRotation(const Vec3& rest, const Vec3& current, float maxRadians);

}  // namespace phys::soft
