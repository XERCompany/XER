#include "motion.h"

#include <algorithm>
#include <cmath>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace XER::UI::Motion {
namespace {

float Clamp01(float t) {
    return std::clamp(t, 0.0f, 1.0f);
}

} // namespace

float EaseOutCubic(float t) {
    t = Clamp01(t);
    const float u = 1.0f - t;
    return 1.0f - u * u * u;
}

float EaseOutQuart(float t) {
    t = Clamp01(t);
    const float u = 1.0f - t;
    return 1.0f - u * u * u * u;
}

float EaseInOutCubic(float t) {
    t = Clamp01(t);
    return t < 0.5f ? 4.0f * t * t * t
                    : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f;
}

float EaseOutBack(float t) {
    t = Clamp01(t);
    constexpr float c = 1.70158f;
    const float u = t - 1.0f;
    return 1.0f + (c + 1.0f) * u * u * u + c * u * u;
}

bool ReducedMotion() {
#ifdef _WIN32
    static const bool reduced = [] {
        BOOL on = TRUE;
        // SPI_GETCLIENTAREAANIMATION = "Animate controls and elements
        // inside windows" (Settings > Accessibility > Visual effects).
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
        return on == FALSE;
    }();
    return reduced;
#else
    return false;
#endif
}

bool Spring::Update(float dt_seconds) {
    if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
        return !Settled();
    }
    // A suspended UI can resume beyond the maximum configured duration.
    if (dt_seconds > 10.0f || ReducedMotion() || stiffness <= 0.0f) {
        Snap(target);
        return false;
    }
    // Substep at ~120Hz so the 33ms frame tick stays numerically stable.
    const int steps = std::max(1, static_cast<int>(std::ceil(dt_seconds / 0.008f)));
    const float h = dt_seconds / static_cast<float>(steps);
    for (int i = 0; i < steps; ++i) {
        const float accel = -stiffness * (pos - target) - damping * vel;
        vel += accel * h;
        pos += vel * h;
    }
    if (std::fabs(pos - target) < 0.0005f && std::fabs(vel) < 0.0005f) {
        pos = target;
        vel = 0.0f;
    }
    return !Settled();
}


void Spring::ConfigureDurationBounce(float duration_seconds, float bounce) {
    // Clamp to the ranges the motion.dev implementation supports —
    // outside them the envelope has no useful root.
    duration_seconds = std::clamp(duration_seconds, 0.01f, 10.0f);
    const float damping_ratio = std::clamp(1.0f - bounce, 0.05f, 1.0f);
    const float duration = duration_seconds;
    const float mass = 1.0f;

    // Solve for the undamped angular frequency whose damped response
    // envelope matches the requested duration. The response of the
    // underdamped spring is governed by exp(-w0*zeta*t); the root
    // relation below is the closed envelope/derivative pair of the
    // framer-motion findSpring solver (12 Newton iterations converge
    // far past float precision).
    if (damping_ratio < 1.0f) {
        auto envelope = [&](float w0) {
            const float decay = w0 * damping_ratio;
            const float delta = decay * duration;
            const float a = decay;
            const float b = w0 * std::sqrt(1.0f - damping_ratio * damping_ratio);
            return (b / (a * a + b * b)) * std::exp(-delta) - 0.001f;
        };
        auto derivative = [&](float w0) {
            const float eps = 0.0001f;
            return (envelope(w0 + eps) - envelope(w0 - eps)) / (2.0f * eps);
        };
        // Initial guess from the exponential decay alone.
        float w0 = 5.0f / duration;
        for (int i = 0; i < 12; ++i) {
            const float d = derivative(w0);
            if (std::fabs(d) < 1e-9f) break;
            w0 -= envelope(w0) / d;
            if (w0 <= 0.0f) { w0 = 5.0f / duration; break; }
        }
        stiffness = w0 * w0 * mass;
        damping = 2.0f * damping_ratio * w0 * mass;
    } else {
        // Critically damped or overdamped: the envelope is
        // (1 + w0*t) * exp(-w0*t) — same Newton structure.
        auto envelope = [&](float w0) {
            return (1.0f + w0 * duration) * std::exp(-w0 * duration) - 0.001f;
        };
        float w0 = 5.0f / duration;
        for (int i = 0; i < 12; ++i) {
            const float eps = 0.0001f;
            const float d = (envelope(w0 + eps) - envelope(w0 - eps)) / (2.0f * eps);
            if (std::fabs(d) < 1e-9f) break;
            w0 -= envelope(w0) / d;
            if (w0 <= 0.0f) { w0 = 5.0f / duration; break; }
        }
        stiffness = w0 * w0 * mass;
        damping = 2.0f * damping_ratio * w0 * mass;
    }
}

bool Spring::Settled() const {
    return pos == target && vel == 0.0f;
}

void Tween::Set(float target, float dur_seconds, EaseFn fn) {
    if (ReducedMotion()) {
        from = to = target;
        t = 1.0f;
        duration = dur_seconds;
        ease = fn;
        return;
    }
    from = Value();
    to = target;
    t = 0.0f;
    duration = dur_seconds > 0.0f ? dur_seconds : 0.0001f;
    ease = fn != nullptr ? fn : &EaseOutCubic;
}

float Tween::Update(float dt_seconds) {
    if (t >= 1.0f) {
        return to;
    }
    if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) return Value();
    t = duration > 0.0f ? std::min(1.0f, t + dt_seconds / duration) : 1.0f;
    return Value();
}

float Tween::Value() const {
    if (t >= 1.0f) {
        return to;
    }
    const float e = ease != nullptr ? ease(t) : t;
    return from + (to - from) * e;
}

} // namespace XER::UI::Motion
