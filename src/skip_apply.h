#pragma once

// Pure C++14 state-transition helper for SkipIntro v1.2.0.
// Shared between src/dllmain.cpp and tests/test_core.cpp.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace skip_intro {

constexpr std::size_t   kUObjectFlagsOffset   = 0x08u;
constexpr std::uint32_t kRfClassDefaultObject = 0x00000010u;
constexpr std::uint32_t kRfArchetypeObject    = 0x00000020u;
constexpr std::uint32_t kTemplateObjectFlags  = kRfClassDefaultObject | kRfArchetypeObject;

enum class WidgetApplyStatus {
    Applied,
    AlreadyFinished,
    AlreadyArmed,
    SkippedTemplate
};

// Pre-arms a verified live UCopyrightWidget instance into AC7's native
// loader-wait completion state without waiting for IsActive / Frame 0.
// Caller must have already verified memory readability and vtable identity.
inline WidgetApplyStatus ApplyCopyrightSkipFields(
    unsigned char* widget,
    std::size_t    offTimerSource,
    std::size_t    offIsFinished,
    std::size_t    offEndWaitFlags,
    std::size_t    offSequenceTimer)
{
    std::uint32_t objectFlags = 0u;
    std::memcpy(&objectFlags, widget + kUObjectFlagsOffset, sizeof(objectFlags));
    if ((objectFlags & kTemplateObjectFlags) != 0u) {
        return WidgetApplyStatus::SkippedTemplate;
    }
    if (widget[offIsFinished] != 0u) {
        return WidgetApplyStatus::AlreadyFinished;
    }

    std::uint16_t currentWaitFlags = 0u;
    std::memcpy(&currentWaitFlags, widget + offEndWaitFlags, sizeof(currentWaitFlags));
    if ((currentWaitFlags & 0x00FFu) != 0u) {
        return WidgetApplyStatus::AlreadyArmed;
    }

    float timerSource = 0.0f;
    std::memcpy(&timerSource, widget + offTimerSource, sizeof(timerSource));
    std::memcpy(widget + offSequenceTimer, &timerSource, sizeof(timerSource));
    const std::uint16_t armed = 1u;
    std::memcpy(widget + offEndWaitFlags, &armed, sizeof(armed));
    return WidgetApplyStatus::Applied;
}

} // namespace skip_intro
