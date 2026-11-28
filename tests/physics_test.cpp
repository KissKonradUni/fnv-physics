// Out-of-game tests of src/softbody (owner request): the ellipsoid falloff on a 2D lattice, and
// the Verlet particle against known dynamics (sag, no lag at constant speed, step response
// and damping, frame-rate independence, hitches, limits, resets, pauses, turning).
// Numeric checks decide pass/fail; SVG plots go to the directory given as argv[1].
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include "src/softbody.h"
#include "tests/svg.h"

using namespace phys;
using namespace phys::soft;

namespace {

int g_failures = 0;
std::string g_plots = ".";

#define CHECK(condition, ...)                                         \
  do {                                                                \
    if (!(condition)) {                                               \
      std::printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #condition); \
      std::printf(__VA_ARGS__);                                       \
      std::printf("\n");                                              \
      ++g_failures;                                                   \
    }                                                                 \
  } while (0)

constexpr float kPi = 3.14159265358979f;

// --- Falloff -------------------------------------------------------------------------------

void TestFalloffBasics() {
  Shape shape;
  shape.centre = {1, 2, 3};
  shape.rotationDegrees = {10, 20, 30};
  shape.radii = {6, 4, 3};
  const UnitMap map = MakeUnitMap(shape, Transform{});
  CHECK(std::fabs(Weight(map, shape.centre, 1.5f) - 1.0f) < 1e-5f, "centre weight %f",
        Weight(map, shape.centre, 1.5f));
  const Mat3 axes = EulerDegrees(shape.rotationDegrees);
  // on each semi-axis end the weight is 0, half way it is (1 - 0.25)^falloff
  const Vec3 directions[] = {{shape.radii.x, 0, 0}, {0, shape.radii.y, 0}, {0, 0, shape.radii.z}};
  for (const Vec3& d : directions) {
    const Vec3 end = shape.centre + axes * d, half = shape.centre + axes * (d * 0.5f);
    CHECK(Weight(map, end, 1.5f) < 1e-4f, "surface weight %f", Weight(map, end, 1.5f));
    CHECK(std::fabs(Weight(map, half, 2.0f) - 0.5625f) < 1e-4f, "half-way weight %f",
          Weight(map, half, 2.0f));
    CHECK(Weight(map, shape.centre + axes * (d * 1.5f), 1.5f) == 0.0f, "outside weight");
  }
  // weights fall monotonically along random rays from the centre
  std::mt19937 random(7);
  std::uniform_real_distribution<float> unit(-1, 1);
  for (int ray = 0; ray < 200; ++ray) {
    const Vec3 direction{unit(random), unit(random), unit(random)};
    float last = 2;
    for (int step = 0; step <= 40; ++step) {
      const float w = Weight(map, shape.centre + direction * (0.25f * step), 1.5f);
      CHECK(w <= last + 1e-6f, "ray %d step %d rises %f > %f", ray, step, w, last);
      last = w;
    }
  }
}

// The same shape seen through a parent transform weighs the same points the same.
void TestFalloffFrames() {
  Shape shape;
  shape.centre = {3.3f, 5.6f, 4.4f};  // breast.L from Bip01 Spine2 in the installed skeleton
  shape.rotationDegrees = {0, -15, 40};
  shape.radii = {5, 6, 5};
  const UnitMap local = MakeUnitMap(shape, Transform{});
  auto worstDifference = [&](const Vec3& origin) {
    Transform parent;
    parent.rotate = EulerDegrees({35, -70, 120});
    parent.translate = origin;
    parent.scale = 1.1f;
    const UnitMap moved = MakeUnitMap(shape, parent);
    std::mt19937 random(3);
    std::uniform_real_distribution<float> unit(-8, 8);
    float worst = 0;
    for (int i = 0; i < 1000; ++i) {
      const Vec3 p = shape.centre + Vec3{unit(random), unit(random), unit(random)};
      worst = std::max(worst,
                       std::fabs(Weight(local, p, 1.5f) - Weight(moved, parent.Apply(p), 1.5f)));
    }
    return worst;
  };
  // Mesh bind space keeps coordinates small: there the maps agree to float rounding.
  const float small = worstDifference({15, -20, 30});
  CHECK(small < 1e-4f, "weights differ by %f near the origin", small);
  // At world scale (Kora stands at y = 107856) a float steps by about 0.008 units: this is why
  // the GPU weighs vertices in bind space, never in world space.
  const float world = worstDifference({1544.2f, 107857.4f, 4415.5f});
  std::printf("  falloff: largest weight error %.5f at the origin, %.5f at world scale\n", small,
              world);
  CHECK(world < 1e-2f, "weights differ by %f at world scale", world);
}

// A 2D lattice under an ellipsoid: which points it takes and how far it moves them (the plot).
void TestLattice() {
  Shape shape;
  shape.radii = {8, 4, 4};
  shape.rotationDegrees = {0, 0, 30};
  shape.strength = 1;
  shape.falloff = 1.5f;
  const UnitMap map = MakeUnitMap(shape, Transform{});
  const Vec3 displacement{3, 1.5f, 0};
  constexpr int kHalf = 24;
  constexpr float kSpacing = 0.5f;
  std::vector<svg::Dot> dots;
  std::vector<svg::Segment> moved, outline;
  auto at = [&](int i, int j) {
    const Vec3 p{i * kSpacing, j * kSpacing, 0};
    return p + displacement * (shape.strength * Weight(map, p, shape.falloff));
  };
  float maxMove = 0;
  int inside = 0;
  for (int i = -kHalf; i <= kHalf; ++i)
    for (int j = -kHalf; j <= kHalf; ++j) {
      const Vec3 p{i * kSpacing, j * kSpacing, 0};
      const float w = Weight(map, p, shape.falloff);
      inside += w > 0;
      maxMove = std::max(maxMove, w * Length(displacement));
      dots.push_back({p.x, p.y, w});
      const Vec3 a = at(i, j);
      if (i < kHalf) {
        const Vec3 b = at(i + 1, j);
        moved.push_back({a.x, a.y, b.x, b.y});
      }
      if (j < kHalf) {
        const Vec3 b = at(i, j + 1);
        moved.push_back({a.x, a.y, b.x, b.y});
      }
    }
  const Mat3 axes = EulerDegrees(shape.rotationDegrees);
  for (int k = 0; k < 64; ++k) {
    const float a0 = 2 * kPi * k / 64, a1 = 2 * kPi * (k + 1) / 64;
    const Vec3 p0 = axes * Vec3{shape.radii.x * std::cos(a0), shape.radii.y * std::sin(a0), 0};
    const Vec3 p1 = axes * Vec3{shape.radii.x * std::cos(a1), shape.radii.y * std::sin(a1), 0};
    outline.push_back({p0.x, p0.y, p1.x, p1.y});
  }
  CHECK(std::fabs(maxMove - Length(displacement)) < 1e-4f, "centre moves %f", maxMove);
  // area of the 8x4 ellipse / cell area: about pi*8*4/0.25 = 402 points inside
  CHECK(inside > 360 && inside < 440, "%d lattice points inside", inside);
  svg::Scatter(g_plots + "/lattice.svg",
               "Ellipsoid 8x4 at 30°, falloff 1.5: lattice weight (dots) and displaced lattice "
               "(blue), displacement (3, 1.5)",
               13, dots, moved, outline);
}

// --- Dynamics ------------------------------------------------------------------------------

struct Sample {
  float time;
  Vec3 offset;
};

// Runs a particle along target(t) / anchor(t) with the given frame times; samples each frame.
std::vector<Sample> Run(const Dynamics& d, const std::function<Vec3(float)>& target,
                        const std::function<Mat3(float)>& anchor,
                        const std::function<float(int)>& frameSeconds, float duration,
                        Particle* out = nullptr) {
  Particle particle;
  std::vector<Sample> samples;
  float time = 0;
  for (int frame = 0; time < duration; ++frame) {
    const float dt = frameSeconds(frame);
    time += dt;
    Step(particle, d, target(time), anchor(time), dt);
    samples.push_back({time, particle.offset});
  }
  if (out) *out = particle;
  return samples;
}

auto Fixed(float fps) {
  return [fps](int) { return 1.0f / fps; };
}
auto Still() {
  return [](float) { return Vec3{100, 200, 300}; };
}
auto Upright() {
  return [](float) { return Mat3::Identity(); };
}

Dynamics Loose() {
  Dynamics d;
  d.limit = {1000, 1000, 1000};  // the limit off unless a test wants it
  return d;
}

float Omega(const Dynamics& d) { return 2 * kPi * d.frequency; }

void TestSag() {
  const Dynamics d = Loose();
  const auto samples = Run(d, Still(), Upright(), Fixed(60), 6);
  const float expected = -kGravity * d.gravity / (Omega(d) * Omega(d));
  const float z = samples.back().offset.z;
  CHECK(std::fabs(z - expected) < 0.01f * std::fabs(expected), "sag %f, expected %f", z, expected);
}

// Constant speed: no lag (the offset settles to the same sag as standing still).
void TestNoLag() {
  const Dynamics d = Loose();
  const auto samples = Run(
      d, [](float t) { return Vec3{400 * t, 0, 0}; }, Upright(), Fixed(60), 6);
  CHECK(std::fabs(samples.back().offset.x) < 0.01f, "lag %f at 400 units/s",
        samples.back().offset.x);
}

// A constant acceleration A for a while holds the offset at -A/ω²; after it stops the region
// swings back with the damping ratio's decay (logarithmic decrement).
void TestStepResponse() {
  Dynamics d = Loose();
  d.gravity = 0;
  std::vector<svg::Series> plot;
  for (float damping : {0.1f, 0.25f, 0.5f, 1.0f}) {
    d.damping = damping;
    constexpr float kAccel = 600, kUntil = 1.5f;
    auto target = [=](float t) {
      const float a = std::min(t, kUntil);
      const float x = 0.5f * kAccel * a * a + (t > kUntil ? kAccel * kUntil * (t - kUntil) : 0);
      return Vec3{x, 0, 0};
    };
    const auto samples = Run(d, target, Upright(), Fixed(144), 4);
    svg::Series s{"damping " + std::to_string(damping).substr(0, 4), "", {}, {}};
    // mean over three whole periods before the release: residual swinging averages out
    float held = 0;
    int heldCount = 0;
    for (const Sample& sample : samples) {
      s.x.push_back(sample.time);
      s.y.push_back(sample.offset.x);
      if (sample.time > kUntil - 1.0f && sample.time <= kUntil) held += sample.offset.x, ++heldCount;
    }
    held /= float(heldCount);
    plot.push_back(s);
    const float expected = -kAccel / (Omega(d) * Omega(d));
    CHECK(std::fabs(held - expected) < 0.03f * std::fabs(expected), "held %f, expected %f (ζ %f)",
          held, expected, damping);
    if (damping < 0.5f) {
      // successive positive peaks after the release
      std::vector<float> peaks;
      for (size_t i = 1; i + 1 < samples.size(); ++i)
        if (samples[i].time > kUntil && samples[i].offset.x > samples[i - 1].offset.x &&
            samples[i].offset.x >= samples[i + 1].offset.x && samples[i].offset.x > 0)
          peaks.push_back(samples[i].offset.x);
      CHECK(peaks.size() >= 2, "only %zu peaks", peaks.size());
      if (peaks.size() >= 2) {
        const float decrement = std::log(peaks[0] / peaks[1]);
        const float expectedDecrement = 2 * kPi * damping / std::sqrt(1 - damping * damping);
        CHECK(std::fabs(decrement - expectedDecrement) < 0.15f * expectedDecrement,
              "decrement %f, expected %f (ζ %f)", decrement, expectedDecrement, damping);
      }
    }
  }
  svg::LinePlot(g_plots + "/step_response.svg",
                "Offset under 600 u/s² for 1.5 s, then released (3 Hz)", "seconds",
                "offset along the motion (units)", plot);
}

// Walking: forward speed with a 1.8 Hz vertical bob and a sideways sway. The same motion at
// 30, 60, 144 fps and jittered frame times against a 1000 fps reference.
void TestFrameRates() {
  Dynamics d = Loose();
  auto target = [](float t) {
    return Vec3{150 * t, 2.0f * std::sin(2 * kPi * 0.9f * t), 3.0f * std::sin(2 * kPi * 1.8f * t)};
  };
  constexpr float kDuration = 4;
  const auto reference = Run(d, target, Upright(), Fixed(1000), kDuration);
  auto valueAt = [](const std::vector<Sample>& samples, float time) {
    for (size_t i = 1; i < samples.size(); ++i)
      if (samples[i].time >= time) {
        const float u = (time - samples[i - 1].time) / (samples[i].time - samples[i - 1].time);
        return samples[i - 1].offset + (samples[i].offset - samples[i - 1].offset) * u;
      }
    return samples.back().offset;
  };
  float referenceRms = 0;
  int count = 0;
  for (float t = 1; t < kDuration - 0.05f; t += 0.02f, ++count) {
    const Vec3 r = valueAt(reference, t);
    referenceRms += Dot(r, r);
  }
  referenceRms = std::sqrt(referenceRms / count);

  std::mt19937 random(11);
  std::uniform_real_distribution<float> jitter(1.0f / 200, 1.0f / 25);
  struct Case {
    std::string name;
    std::function<float(int)> frames;
  };
  std::vector<float> jittered(10000);
  for (float& v : jittered) v = jitter(random);
  // world scale: the same motion at y = 107856 quantized by float storage, like engine data
  {
    Dynamics quantized = d;
    auto far = [&](float t) {
      const Vec3 v = target(t);
      volatile float y = 107856.0f + v.y, x = 1542.0f + v.x, z = 4392.0f + v.z;
      return Vec3{x - 1542.0f, y - 107856.0f, z - 4392.0f};
    };
    for (float fps : {60.0f, 144.0f}) {
      for (float smoothing : {0.0f, quantized.smoothing}) {
        Dynamics run = quantized;
        run.smoothing = smoothing;
        const auto clean = Run(run, target, Upright(), Fixed(fps), kDuration);
        const auto noisy = Run(run, far, Upright(), Fixed(fps), kDuration);
        float error = 0;
        int n = 0;
        for (float t = 1; t < kDuration - 0.05f; t += 0.02f, ++n) {
          const Vec3 e = valueAt(noisy, t) - valueAt(clean, t);
          error += Dot(e, e);
        }
        error = std::sqrt(error / n);
        std::printf("  quantization: %3.0f fps, smoothing %.3f s: rms noise %.4f units\n", fps,
                    smoothing, error);
        if (smoothing > 0)
          CHECK(error < 0.05f, "quantization noise %f at %.0f fps", error, fps);
      }
    }
  }
  const Case cases[] = {{"30 fps", Fixed(30)},
                        {"60 fps", Fixed(60)},
                        {"144 fps", Fixed(144)},
                        {"jittered 25-200 fps", [&](int f) { return jittered[f]; }}};
  std::vector<svg::Series> plot;
  svg::Series ref{"1000 fps", "#eeeeee", {}, {}};
  for (const Sample& s : reference) ref.x.push_back(s.time), ref.y.push_back(s.offset.z);
  plot.push_back(ref);
  for (const Case& c : cases) {
    const auto samples = Run(d, target, Upright(), c.frames, kDuration);
    float error = 0;
    int n = 0;
    for (float t = 1; t < kDuration - 0.05f; t += 0.02f, ++n) {
      const Vec3 e = valueAt(samples, t) - valueAt(reference, t);
      error += Dot(e, e);
    }
    error = std::sqrt(error / n);
    std::printf("  frame rates: %-20s rms error %.4f of rms %.4f (%.1f%%)\n", c.name.c_str(), error,
                referenceRms, 100 * error / referenceRms);
    CHECK(error < 0.15f * referenceRms, "%s: rms error %f of %f", c.name.c_str(), error,
          referenceRms);
    svg::Series s{c.name, "", {}, {}};
    for (const Sample& sample : samples) s.x.push_back(sample.time), s.y.push_back(sample.offset.z);
    plot.push_back(s);
  }
  svg::LinePlot(g_plots + "/frame_rates.svg",
                "Walking bob (1.8 Hz, 3 units) at several frame rates: vertical offset", "seconds",
                "offset z (units)", plot);
}

void TestHitchLimitResetPause() {
  // a 0.5 s hitch is clamped to 0.1 s and stays finite and inside the limit
  Dynamics d;
  d.limit = {3, 3, 3};
  Particle p;
  Step(p, d, {0, 0, 0}, Mat3::Identity(), 1.0f / 60);
  Step(p, d, {0, 0, 1}, Mat3::Identity(), 1.0f / 60);
  const StepInfo hitch = Step(p, d, {0, 0, 150}, Mat3::Identity(), 0.5f);
  CHECK(Finite(p.offset), "hitch made the offset non-finite");
  CHECK(hitch.substeps <= kMaxSubsteps, "hitch took %d substeps", hitch.substeps);

  // a violent shake never leaves the limit ellipsoid
  float worst = 0;
  Particle q;
  const Mat3 tilted = EulerDegrees({20, 30, 40});
  for (int f = 0; f < 600; ++f) {
    const float t = f / 60.0f;
    Step(q, d, Vec3{40 * std::sin(17 * t), 30 * std::cos(13 * t), 20 * std::sin(23 * t)}, tilted,
         1.0f / 60);
    const Vec3 local = tilted.TransposeTimes(q.offset);
    const Vec3 scaled{local.x / d.limit.x, local.y / d.limit.y, local.z / d.limit.z};
    worst = std::max(worst, Dot(scaled, scaled));
  }
  CHECK(worst <= 1.0f + 1e-4f, "limit exceeded: %f", worst);

  // a teleport resets
  const uint32_t before = q.resets;
  const StepInfo jump = Step(q, d, {5000, 0, 0}, tilted, 1.0f / 60);
  CHECK(jump.reset && q.resets == before + 1 && Length(q.offset) == 0, "teleport did not reset");

  // paused frames change nothing
  Step(q, d, {5000, 0, 10}, tilted, 1.0f / 60);
  const Vec3 frozen = q.offset;
  for (int f = 0; f < 10; ++f) Step(q, d, {5000, 0, 50}, tilted, 0.0f);
  CHECK(Length(q.offset - frozen) == 0, "a paused frame moved the region");
}

// Turning in place: the anchor spins up about Z to one turn per second, holds, stops.
void TestTurning() {
  auto anchor = [](float t) {
    // angle: accelerate 0.4 s to 2π rad/s, hold until 1.5 s, decelerate 0.4 s
    constexpr float kSpin = 2 * kPi, kRamp = 0.4f, kHold = 1.5f;
    float angle;
    if (t < kRamp)
      angle = 0.5f * kSpin / kRamp * t * t;
    else if (t < kHold)
      angle = 0.5f * kSpin * kRamp + kSpin * (t - kRamp);
    else {
      const float u = std::min(t - kHold, kRamp);
      angle = 0.5f * kSpin * kRamp + kSpin * (kHold - kRamp) + kSpin * u - 0.5f * kSpin / kRamp * u * u;
    }
    return AxisAngle({0, 0, 1}, angle);
  };
  const Vec3 centreLocal{0, 7, 0};  // 7 units in front of the axis, like breast.L from Spine2
  auto target = [&](float t) { return anchor(t) * centreLocal; };

  std::vector<svg::Series> plot;
  for (float rotation : {0.0f, 1.0f}) {
    Dynamics d = Loose();
    d.gravity = 0;
    d.lever = {0, 4, 0};  // the mass reaches 4 units further out
    d.rotation = rotation;
    std::vector<Sample> samples;
    Particle p;
    float t = 0, radialDuringSpin = 0, tangentialDuringSpin = 0;
    svg::Series tangential{rotation > 0 ? "tangential, lever on" : "tangential, lever off", "", {}, {}};
    svg::Series radial{rotation > 0 ? "radial, lever on" : "radial, lever off", "", {}, {}};
    for (int f = 0; f < 3 * 120; ++f) {
      t += 1.0f / 120;
      Step(p, d, target(t), anchor(t), 1.0f / 120);
      const Vec3 local = anchor(t).TransposeTimes(p.offset);
      tangential.x.push_back(t), tangential.y.push_back(local.x);
      radial.x.push_back(t), radial.y.push_back(local.y);
      if (t > 1.2f && t < 1.5f) radialDuringSpin = local.y, tangentialDuringSpin = local.x;
    }
    plot.push_back(tangential);
    plot.push_back(radial);
    // A steady spin flings the region outwards. The offset itself turns with the body, which
    // costs centripetal force too: o = ω²(|centre| + rotation·|lever|) / (ω_spring² - ω²).
    const float spin = 2 * kPi, spring = Omega(d);
    const float expected = spin * spin * (7 + rotation * 4) / (spring * spring - spin * spin);
    // A steady turn has no angular acceleration: nothing should push the region sideways. The
    // first-order carry of the offset round with the rotation (ω × o · h) leaves about 2% of
    // the radial offset at one turn per second (was 22% before damping went relative to the
    // body and the acceleration filter moved into the anchor's frame).
    CHECK(std::fabs(tangentialDuringSpin) < 0.03f * radialDuringSpin,
          "tangential offset %f during a steady spin (radial %f)", tangentialDuringSpin,
          radialDuringSpin);
    std::printf("  turning: rotation %.0f: radial %.3f (expected %.3f), tangential %.4f\n", rotation,
                radialDuringSpin, spin * spin * (7 + rotation * 4) / (Omega(d) * Omega(d) - spin * spin),
                tangentialDuringSpin);
    CHECK(std::fabs(radialDuringSpin - expected) < 0.1f * expected,
          "radial offset %f during the spin, expected %f (rotation %f)", radialDuringSpin, expected,
          rotation);
  }
  svg::LinePlot(g_plots + "/turning.svg",
                "Turning in place to 1 turn/s and back: offset in the anchor's frame (3 Hz)",
                "seconds", "offset (units)", plot);
}

void TestAngularVelocity() {
  const Mat3 a = EulerDegrees({10, 20, 30});
  const Vec3 axis = Vec3{1, 2, 2} / 3.0f;
  const Mat3 b = AxisAngle(axis, 0.3f) * a;
  const Vec3 w = AngularVelocity(a, b, 0.1f);
  CHECK(Length(w - axis * 3.0f) < 1e-3f, "angular velocity (%f %f %f)", w.x, w.y, w.z);
}

void TestSwing() {
  const Mat3 r = SwingRotation({0, 0, -1}, {1, 0, -1}, 1.0f);
  const Vec3 turned = r * Vec3{0, 0, -1};
  CHECK(std::fabs(std::atan2(turned.x, -turned.z) - kPi / 4) < 1e-4f, "swing to 45°");
  const Mat3 limited = SwingRotation({0, 0, -1}, {1, 0, 0}, 0.2f);
  const Vec3 limitedTurn = limited * Vec3{0, 0, -1};
  CHECK(std::fabs(std::acos(-limitedTurn.z) - 0.2f) < 1e-4f, "swing limited to 0.2 rad");
  const Mat3 none = SwingRotation({0, 0, -1}, {0, 0, -2}, 1.0f);
  CHECK(Length(none * Vec3{1, 2, 3} - Vec3{1, 2, 3}) < 1e-6f, "parallel gives identity");
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 1) g_plots = argv[1];
  TestFalloffBasics();
  TestFalloffFrames();
  TestLattice();
  TestSag();
  TestNoLag();
  TestStepResponse();
  TestFrameRates();
  TestHitchLimitResetPause();
  TestTurning();
  TestAngularVelocity();
  TestSwing();
  std::printf("physics_test: %s (plots in %s)\n", g_failures ? "FAILED" : "ok", g_plots.c_str());
  return g_failures ? 1 : 0;
}
