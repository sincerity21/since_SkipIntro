#pragma once

// SkipIntro portable post-Top Gun resolver (compiled when AC7_ENABLE_PORTABLE is defined).
// Pure C++14 (MSVC 14.0 /MT /W4 /WX), KERNEL32.dll-only.

#include "portable/aob_scan.h"
#include "portable/pdata_unwind.h"
#include "portable/pe_sections.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace skip_intro {

struct ResolvedLayout {
    std::uint32_t copyrightOnInitRva;
    std::uint32_t copyrightTickRva;
    std::uint32_t copyrightSetPageRva;
    std::uint32_t visualEndRva;
    std::uint32_t loaderWaitRva;
    std::uint32_t isPreloadingRva;
    std::size_t   timerSourceOff;
    std::size_t   isActiveOff;
    std::size_t   isFinishedOff;
    std::size_t   endWaitFlagsOff;
    std::size_t   sequenceTimerOff;
    std::size_t   preloaderPtrOff;
    std::size_t   preloaderStateOff;
    std::size_t   preloaderPendingOff;
    std::size_t   minWidgetSize;
    bool          valid;
    const char*   failReason;
};

inline ResolvedLayout ResolvePortableLayout(const ac7p::PeImageInfo& pe) {
    ResolvedLayout out;
    std::memset(&out, 0, sizeof(out));
    out.failReason = "unknown";

    if (!ac7p::LooksLikeAce7Image(pe)) {
        out.failReason = "host does not resemble Ace7Game.exe shipping image";
        return out;
    }

    // 1. Unique wildcarded visual-end sequence inside UCopyrightWidget::Tick:
    //    8B 83 [disp32 timerSource]
    //    89 83 [disp32 sequenceTimer]
    //    66 C7 83 [disp32 endWaitFlags] 01 00
    const ac7p::ScanResult vis = ac7p::ScanTextUnique(
        pe, "8B 83 ?? ?? ?? ?? 89 83 ?? ?? ?? ?? 66 C7 83 ?? ?? ?? ?? 01 00");
    if (!vis.IsUnique()) {
        out.failReason = (vis.matchCount == 0u)
            ? "visual-end AoB signature not found"
            : "visual-end AoB signature ambiguous";
        return out;
    }
    out.visualEndRva = vis.firstRva;

    std::uint32_t timerSrc = 0u;
    std::uint32_t seqTimer = 0u;
    std::uint32_t endFlags = 0u;
    if (!ac7p::ReadU32At(pe, vis.firstRva + 2u, timerSrc) ||
        !ac7p::ReadU32At(pe, vis.firstRva + 8u, seqTimer) ||
        !ac7p::ReadU32At(pe, vis.firstRva + 15u, endFlags))
    {
        out.failReason = "failed reading extracted offsets from visual-end sequence";
        return out;
    }
    if (timerSrc < 0x100u || timerSrc > 0x1000u ||
        seqTimer < 0x100u || seqTimer > 0x1000u ||
        endFlags < 0x100u || endFlags > 0x1000u ||
        timerSrc == seqTimer)
    {
        out.failReason = "extracted visual-end field offsets out of plausible range";
        return out;
    }

    // 2. Snap to UCopyrightWidget::Tick root entry via .pdata + UNW_FLAG_CHAININFO.
    std::uint32_t tickRoot = 0u;
    if (!ac7p::ResolveFunctionRootRva(pe, vis.firstRva, tickRoot)) {
        out.failReason = "failed resolving CopyrightWidget::Tick entry via .pdata";
        return out;
    }
    out.copyrightTickRva = tickRoot;

    // 3. Verify loader-wait guard `cmp byte ptr [rbx + endFlags], 0; je rel8; mov rcx, [rbx + loaderOff]`
    //    inside the same function, and extract `isActiveOff` and `isFinishedOff` from the entry guards:
    //      80 BB [isActiveOff] 00 0F 84 ?? ?? ?? ?? 80 BB [isFinishedOff] 00 0F
    ac7p::Pattern waitPat;
    std::memset(&waitPat, 0, sizeof(waitPat));
    waitPat.bytes[0]  = 0x80u; waitPat.mask[0]  = 0xFFu;
    waitPat.bytes[1]  = 0xBBu; waitPat.mask[1]  = 0xFFu;
    std::memcpy(waitPat.bytes + 2, &endFlags, 4);
    waitPat.mask[2] = waitPat.mask[3] = waitPat.mask[4] = waitPat.mask[5] = 0xFFu;
    waitPat.bytes[6]  = 0x00u; waitPat.mask[6]  = 0xFFu;
    waitPat.bytes[7]  = 0x74u; waitPat.mask[7]  = 0xFFu;
    waitPat.bytes[8]  = 0x00u; waitPat.mask[8]  = 0x00u; // rel8 wildcard
    waitPat.bytes[9]  = 0x48u; waitPat.mask[9]  = 0xFFu;
    waitPat.bytes[10] = 0x8Bu; waitPat.mask[10] = 0xFFu;
    waitPat.bytes[11] = 0x8Bu; waitPat.mask[11] = 0xFFu;
    waitPat.length       = 12u;
    waitPat.anchorOffset = 1u;
    waitPat.valid        = true;

    const ac7p::Pattern guardPat = ac7p::ParsePattern(
        "80 BB ?? ?? ?? ?? 00 0F 84 ?? ?? ?? ?? 80 BB ?? ?? ?? ?? 00 0F");

    std::uint32_t waitMatches  = 0u;
    std::uint32_t guardMatches = 0u;
    std::uint32_t waitRva      = 0u;
    std::uint32_t guardRva     = 0u;

    ac7p::ForEachFunctionChunk(pe, tickRoot, [&](std::uint32_t cb, std::uint32_t ce) {
        if (ce <= cb) return;
        const ac7p::ScanResult wr = ac7p::ScanRange(pe, cb, ce - cb, waitPat, 2u);
        if (wr.matchCount > 0u) {
            if (waitMatches == 0u) waitRva = wr.firstRva;
            waitMatches += wr.matchCount;
        }
        const ac7p::ScanResult gr = ac7p::ScanRange(pe, cb, ce - cb, guardPat, 2u);
        if (gr.matchCount > 0u) {
            if (guardMatches == 0u) guardRva = gr.firstRva;
            guardMatches += gr.matchCount;
        }
    });

    if (waitMatches != 1u) {
        out.failReason = "loader-wait guard not uniquely found inside CopyrightWidget::Tick";
        return out;
    }
    if (guardMatches != 1u) {
        out.failReason = "active/finished guard not uniquely found inside CopyrightWidget::Tick";
        return out;
    }
    out.loaderWaitRva = waitRva;

    // 4. Decode UCopyrightWidget::SetPage(self, uint8 page) from the `E8 <rel32>` call
    //    5 bytes directly before loaderWaitRva inside UCopyrightWidget::Tick.
    if (waitRva < pe.secText.rva + 5u || pe.base[waitRva - 5u] != 0xE8u) {
        out.failReason = "expected E8 call to CopyrightWidget::SetPage directly before loader-wait guard";
        return out;
    }
    std::uint32_t setPageRva  = 0u;
    std::uint32_t setPageRoot = 0u;
    if (!ac7p::DecodeRipRel32(pe, waitRva - 5u, 1u, 5u, setPageRva) ||
        setPageRva < pe.secText.rva ||
        setPageRva >= pe.secText.rva + pe.secText.size ||
        !ac7p::ResolveFunctionRootRva(pe, setPageRva, setPageRoot) ||
        setPageRoot != setPageRva)
    {
        out.failReason = "failed resolving CopyrightWidget::SetPage target inside .text";
        return out;
    }
    out.copyrightSetPageRva = setPageRva;

    // 5. Resolve UCopyrightWidget::OnInit (vtable slot +0x408, -0x18 before Tick at +0x420)
    //    and UCopyrightWidget::OnOpen (vtable slot +0x450, +0x30 after Tick)
    //    via unique .rdata pointer scan for copyrightTickRva (ASLR-safe via VaToRva, FF 25-immune).
    if (!pe.secRdata.valid || pe.secRdata.size < 0x50u ||
        static_cast<std::size_t>(pe.secRdata.rva) + pe.secRdata.size > pe.mappedSize)
    {
        out.failReason = "missing or invalid .rdata section for CopyrightWidget vtable lookup";
        return out;
    }
    std::uint32_t tickSlotMatches = 0u;
    std::uint32_t tickSlotOff     = 0u;
    const std::uint8_t* rdataBase = pe.base + pe.secRdata.rva;
    for (std::uint32_t off = 0u; off + 8u <= pe.secRdata.size; off += 8u) {
        std::uint64_t va = 0u;
        std::memcpy(&va, rdataBase + off, sizeof(va));
        std::uint32_t targetRva = 0u;
        if (ac7p::VaToRva(pe, va, targetRva) && targetRva == tickRoot) {
            if (tickSlotMatches == 0u) {
                tickSlotOff = off;
            }
            ++tickSlotMatches;
            if (tickSlotMatches >= 2u) {
                break;
            }
        }
    }
    if (tickSlotMatches != 1u || tickSlotOff < 0x18u || tickSlotOff + 0x38u > pe.secRdata.size) {
        out.failReason = (tickSlotMatches == 0u)
            ? "CopyrightWidget::Tick vtable slot not found in .rdata"
            : "CopyrightWidget::Tick vtable slot ambiguous in .rdata";
        return out;
    }

    std::uint64_t onInitVa   = 0u;
    std::uint32_t onInitRva  = 0u;
    std::uint32_t onInitRoot = 0u;
    std::memcpy(&onInitVa, rdataBase + tickSlotOff - 0x18u, sizeof(onInitVa));
    if (!ac7p::VaToRva(pe, onInitVa, onInitRva) ||
        onInitRva < pe.secText.rva ||
        onInitRva >= pe.secText.rva + pe.secText.size ||
        !ac7p::ResolveFunctionRootRva(pe, onInitRva, onInitRoot) ||
        onInitRoot != onInitRva ||
        onInitRva == tickRoot ||
        onInitRva == setPageRva)
    {
        out.failReason = "failed resolving CopyrightWidget::OnInit from vtable slot -0x18";
        return out;
    }
    out.copyrightOnInitRva = onInitRva;

    // 6. Resolve ULevelManager::IsPreloading from loaderWaitRva + 16:
    //    `call UNimbusGameInstance::IsPreloading` -> `mov rcx, [rcx+levelMgrOff]; jmp ULevelManager::IsPreloading`
    //    and extract preloaderPtrOff (+0x38) and preloaderStateOff (+0x9C) from mid-body (FF 25-immune).
    if (static_cast<std::size_t>(waitRva) + 21u > static_cast<std::size_t>(pe.secText.rva) + pe.secText.size ||
        pe.base[waitRva + 16u] != 0xE8u)
    {
        out.failReason = "expected E8 call to GameInstance::IsPreloading at loaderWaitRva + 16";
        return out;
    }
    std::uint32_t giIsPreloadingRva = 0u;
    if (!ac7p::DecodeRipRel32(pe, waitRva + 16u, 1u, 5u, giIsPreloadingRva) ||
        giIsPreloadingRva < pe.secText.rva ||
        static_cast<std::size_t>(giIsPreloadingRva) + 12u > static_cast<std::size_t>(pe.secText.rva) + pe.secText.size ||
        pe.base[giIsPreloadingRva + 0u] != 0x48u ||
        pe.base[giIsPreloadingRva + 1u] != 0x8Bu ||
        pe.base[giIsPreloadingRva + 2u] != 0x89u ||
        pe.base[giIsPreloadingRva + 7u] != 0xE9u)
    {
        out.failReason = "failed validating GameInstance::IsPreloading forwarding stub";
        return out;
    }
    std::uint32_t isPreloadingRva = 0u;
    if (!ac7p::DecodeRipRel32(pe, giIsPreloadingRva + 7u, 1u, 5u, isPreloadingRva) ||
        isPreloadingRva < pe.secText.rva ||
        static_cast<std::size_t>(isPreloadingRva) + 0x50u > static_cast<std::size_t>(pe.secText.rva) + pe.secText.size)
    {
        out.failReason = "failed resolving ULevelManager::IsPreloading target inside .text";
        return out;
    }
    out.isPreloadingRva = isPreloadingRva;

    // ULevelManager::IsPreloading is an x64 leaf function (no .pdata entry), so scan a tight
    // bounded mid-body window starting past the first 14 bytes (FF 25-immune).
    const ac7p::Pattern preloaderStatePat = ac7p::ParsePattern(
        "48 8B 41 ?? 44 8B 80 ?? ?? ?? ?? 45 85 C0 74 ?? 41 83 F8 0B");
    const std::uint32_t scanStart = isPreloadingRva + 14u;
    std::uint32_t scanLen = 0x52u; // covers [entry+0x0E .. entry+0x60)
    const std::uint32_t textEnd = pe.secText.rva + pe.secText.size;
    if (scanStart + scanLen > textEnd) {
        scanLen = (textEnd > scanStart) ? (textEnd - scanStart) : 0u;
    }
    const ac7p::ScanResult plRes = ac7p::ScanRange(pe, scanStart, scanLen, preloaderStatePat, 2u);
    if (!plRes.IsUnique()) {
        out.failReason = "preloader state check not uniquely found inside ULevelManager::IsPreloading";
        return out;
    }
    const std::uint32_t plHitRva = plRes.firstRva;
    const std::uint32_t preloaderPtrOff = static_cast<std::uint32_t>(pe.base[plHitRva + 3u]);
    std::uint32_t preloaderStateOff = 0u;
    if (!ac7p::ReadU32At(pe, plHitRva + 7u, preloaderStateOff) ||
        preloaderPtrOff < 0x10u || preloaderPtrOff > 0x200u ||
        preloaderStateOff < 0x20u || preloaderStateOff > 0x400u)
    {
        out.failReason = "extracted preloader pointer/state offsets out of plausible range";
        return out;
    }
    out.preloaderPtrOff   = static_cast<std::size_t>(preloaderPtrOff);
    out.preloaderStateOff = static_cast<std::size_t>(preloaderStateOff);

    // 7. Resolve preloaderPendingOff (+0x80) via UCopyrightWidget::OnOpen (vtable slot +0x30 after Tick)
    //    -> tail jmp StartPreload wrapper -> call StartPreload impl -> `movups [rax + disp32], xmm0`.
    std::uint64_t onOpenVa   = 0u;
    std::uint32_t onOpenRva  = 0u;
    std::uint32_t onOpenRoot = 0u;
    std::memcpy(&onOpenVa, rdataBase + tickSlotOff + 0x30u, sizeof(onOpenVa));
    if (!ac7p::VaToRva(pe, onOpenVa, onOpenRva) ||
        onOpenRva < pe.secText.rva ||
        onOpenRva >= pe.secText.rva + pe.secText.size ||
        !ac7p::ResolveFunctionRootRva(pe, onOpenRva, onOpenRoot) ||
        onOpenRoot != onOpenRva)
    {
        out.failReason = "failed resolving CopyrightWidget::OnOpen from vtable slot +0x30";
        return out;
    }

    const ac7p::Pattern onOpenTailPat = ac7p::ParsePattern(
        "48 8B 8B ?? ?? ?? ?? 48 8D 91 ?? ?? ?? ?? 48 83 C4 ?? 5B E9");
    std::uint32_t openTailMatches = 0u;
    std::uint32_t openTailRva     = 0u;
    ac7p::ForEachFunctionChunk(pe, onOpenRva, [&](std::uint32_t cb, std::uint32_t ce) {
        if (ce <= cb) return;
        const ac7p::ScanResult sr = ac7p::ScanRange(pe, cb, ce - cb, onOpenTailPat, 2u);
        if (sr.matchCount > 0u) {
            if (openTailMatches == 0u) openTailRva = sr.firstRva;
            openTailMatches += sr.matchCount;
        }
    });
    std::uint32_t startPreloadWrapRva  = 0u;
    std::uint32_t startPreloadWrapRoot = 0u;
    if (openTailMatches != 1u ||
        !ac7p::DecodeRipRel32(pe, openTailRva + 19u, 1u, 5u, startPreloadWrapRva) ||
        startPreloadWrapRva < pe.secText.rva ||
        startPreloadWrapRva >= pe.secText.rva + pe.secText.size ||
        !ac7p::ResolveFunctionRootRva(pe, startPreloadWrapRva, startPreloadWrapRoot) ||
        startPreloadWrapRoot != startPreloadWrapRva)
    {
        out.failReason = "failed resolving StartPreload wrapper from CopyrightWidget::OnOpen tail jump";
        return out;
    }

    std::uint32_t wrapCallMatches = 0u;
    std::uint32_t wrapCallRva     = 0u;
    ac7p::ForEachFunctionChunk(pe, startPreloadWrapRva, [&](std::uint32_t cb, std::uint32_t ce) {
        for (std::uint32_t pos = cb; pos + 5u <= ce; ++pos) {
            if (pe.base[pos] == 0xE8u) {
                std::uint32_t cand = 0u;
                std::uint32_t candRoot = 0u;
                if (ac7p::DecodeRipRel32(pe, pos, 1u, 5u, cand) &&
                    cand >= pe.secText.rva &&
                    cand < pe.secText.rva + pe.secText.size &&
                    ac7p::ResolveFunctionRootRva(pe, cand, candRoot) &&
                    candRoot == cand)
                {
                    if (wrapCallMatches == 0u) wrapCallRva = cand;
                    ++wrapCallMatches;
                }
            }
        }
    });
    if (wrapCallMatches != 1u) {
        out.failReason = "failed resolving StartPreload implementation from wrapper";
        return out;
    }

    const ac7p::Pattern pendingWritePat = ac7p::ParsePattern("0F 11 80 ?? ?? ?? ??");
    std::uint32_t pendMatches = 0u;
    std::uint32_t pendHitRva  = 0u;
    ac7p::ForEachFunctionChunk(pe, wrapCallRva, [&](std::uint32_t cb, std::uint32_t ce) {
        if (ce <= cb) return;
        const ac7p::ScanResult sr = ac7p::ScanRange(pe, cb, ce - cb, pendingWritePat, 2u);
        if (sr.matchCount > 0u) {
            if (pendMatches == 0u) pendHitRva = sr.firstRva;
            pendMatches += sr.matchCount;
        }
    });
    std::uint32_t preloaderPendingOff = 0u;
    if (pendMatches != 1u ||
        !ac7p::ReadU32At(pe, pendHitRva + 3u, preloaderPendingOff) ||
        preloaderPendingOff < 0x20u || preloaderPendingOff > 0x400u ||
        preloaderPendingOff == preloaderStateOff)
    {
        out.failReason = "failed extracting preloader pendingLevel offset from StartPreload";
        return out;
    }
    out.preloaderPendingOff = static_cast<std::size_t>(preloaderPendingOff);

    std::uint32_t isAct = 0u;
    std::uint32_t isFin = 0u;
    if (!ac7p::ReadU32At(pe, guardRva + 2u, isAct) ||
        !ac7p::ReadU32At(pe, guardRva + 15u, isFin) ||
        isAct < 0x100u || isAct > 0x1000u ||
        isFin < 0x100u || isFin > 0x1000u ||
        isAct == isFin)
    {
        out.failReason = "extracted active/finished offsets out of plausible range";
        return out;
    }

    out.timerSourceOff   = static_cast<std::size_t>(timerSrc);
    out.isActiveOff      = static_cast<std::size_t>(isAct);
    out.isFinishedOff    = static_cast<std::size_t>(isFin);
    out.endWaitFlagsOff  = static_cast<std::size_t>(endFlags);
    out.sequenceTimerOff = static_cast<std::size_t>(seqTimer);

    std::size_t maxOff = out.timerSourceOff + 4u;
    if (out.isActiveOff + 1u > maxOff)      maxOff = out.isActiveOff + 1u;
    if (out.isFinishedOff + 1u > maxOff)    maxOff = out.isFinishedOff + 1u;
    if (out.endWaitFlagsOff + 2u > maxOff)  maxOff = out.endWaitFlagsOff + 2u;
    if (out.sequenceTimerOff + 4u > maxOff) maxOff = out.sequenceTimerOff + 4u;
    out.minWidgetSize = (maxOff < 0x0540u) ? 0x0540u : maxOff;
    out.valid         = true;
    out.failReason    = "ok";
    return out;
}

} // namespace skip_intro
