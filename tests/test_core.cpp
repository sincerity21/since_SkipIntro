// Offline unit and reference-image signature tests for SkipIntro v1.2.0.

#include "../src/config.h"
#include "../src/portable/hde64_reloc.h"
#include "../src/skip_apply.h"
#ifdef AC7_ENABLE_PORTABLE
#include "../src/skip_resolver.h"
#endif

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

int g_Failures = 0;

void CheckImpl(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] line %d: %s\n", line, expr);
        ++g_Failures;
    }
}

#define CHECK(x) CheckImpl((x), #x, __LINE__)

void TestConfigParser() {
    {
        skip_intro::Config cfg;
        CHECK(cfg.skipLogos && cfg.verboseLog && !cfg.hasOutdatedIni);
    }
    {
        skip_intro::Config cfg;
        skip_intro::ParseIniText(
            "\xEF\xBB\xBF; header\r\n"
            "[General]\r\n"
            "SkipLogos  = 0  ; disable skip\r\n"
            "VerboseLog = 0  ; quiet log\r\n",
            cfg);
        CHECK(!cfg.skipLogos);
        CHECK(!cfg.verboseLog);
        CHECK(!cfg.hasOutdatedIni);
    }
    {
        // Clean break: legacy [SkipIntro] + VerboseLogging warn and stay at defaults.
        skip_intro::Config cfg;
        skip_intro::ParseIniText(
            "[SkipIntro]\n"
            "SkipLogos=0\n"
            "VerboseLogging=0\n",
            cfg);
        CHECK(cfg.skipLogos);
        CHECK(cfg.verboseLog);
        CHECK(cfg.hasOutdatedIni);
        CHECK(cfg.outdatedDetail.find("[SkipIntro]") != std::string::npos);
        CHECK(cfg.outdatedDetail.find("VerboseLogging") != std::string::npos);
    }
    {
        std::string srcPath(__FILE__);
        const std::size_t s1 = srcPath.find_last_of("\\/");
        if (s1 != std::string::npos) srcPath.resize(s1);
        const std::size_t s2 = srcPath.find_last_of("\\/");
        const std::string rootDir = (s2 != std::string::npos) ? srcPath.substr(0, s2) : ".";
        std::ifstream f(rootDir + "/ue4ss/Mods/SkipIntro/SkipIntro.ini", std::ios::binary);
        CHECK(static_cast<bool>(f));
        const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        skip_intro::Config cfg;
        skip_intro::ParseIniText(text, cfg);
        CHECK(cfg.skipLogos && cfg.verboseLog && !cfg.hasOutdatedIni);
    }
    std::printf("[PASS] SkipIntro config parser & shipped INI validation\n");
}

void TestPreArmWidgetLogic() {
    constexpr std::size_t kTimerSrc   = 0x0280u;
    constexpr std::size_t kIsActive   = 0x03B0u;
    constexpr std::size_t kIsFinished = 0x03C5u;
    constexpr std::size_t kEndWait    = 0x04C9u;
    constexpr std::size_t kSeqTimer   = 0x04CCu;

    // 1. CDO (RF_ClassDefaultObject) must be skipped cleanly without modifying fields.
    {
        std::vector<unsigned char> buf(0x0540u, 0u);
        const std::uint32_t cdoFlags = skip_intro::kRfClassDefaultObject;
        std::memcpy(buf.data() + skip_intro::kUObjectFlagsOffset, &cdoFlags, sizeof(cdoFlags));
        const float srcVal = 4.25f;
        std::memcpy(buf.data() + kTimerSrc, &srcVal, sizeof(srcVal));

        const auto st = skip_intro::ApplyCopyrightSkipFields(
            buf.data(), kTimerSrc, kIsFinished, kEndWait, kSeqTimer);
        CHECK(st == skip_intro::WidgetApplyStatus::SkippedTemplate);
        std::uint16_t waitVal = 0xFFFFu;
        std::memcpy(&waitVal, buf.data() + kEndWait, sizeof(waitVal));
        CHECK(waitVal == 0u);
    }

    // 2. Archetype (RF_ArchetypeObject) must also be skipped cleanly.
    {
        std::vector<unsigned char> buf(0x0540u, 0u);
        const std::uint32_t archFlags = skip_intro::kRfArchetypeObject;
        std::memcpy(buf.data() + skip_intro::kUObjectFlagsOffset, &archFlags, sizeof(archFlags));
        const auto st = skip_intro::ApplyCopyrightSkipFields(
            buf.data(), kTimerSrc, kIsFinished, kEndWait, kSeqTimer);
        CHECK(st == skip_intro::WidgetApplyStatus::SkippedTemplate);
    }

    // 3. Pre-active / OnInit state (isActive == 0, isFinished == 0) must arm immediately.
    {
        std::vector<unsigned char> buf(0x0540u, 0u);
        buf[kIsActive] = 0u;
        buf[kIsFinished] = 0u;
        const float srcVal = 3.5f;
        std::memcpy(buf.data() + kTimerSrc, &srcVal, sizeof(srcVal));

        const auto st1 = skip_intro::ApplyCopyrightSkipFields(
            buf.data(), kTimerSrc, kIsFinished, kEndWait, kSeqTimer);
        CHECK(st1 == skip_intro::WidgetApplyStatus::Applied);
        float seqVal = 0.0f;
        std::uint16_t waitVal = 0u;
        std::memcpy(&seqVal, buf.data() + kSeqTimer, sizeof(seqVal));
        std::memcpy(&waitVal, buf.data() + kEndWait, sizeof(waitVal));
        CHECK(seqVal == 3.5f);
        CHECK(waitVal == 1u);

        // Second call is idempotent (AlreadyArmed).
        const auto st2 = skip_intro::ApplyCopyrightSkipFields(
            buf.data(), kTimerSrc, kIsFinished, kEndWait, kSeqTimer);
        CHECK(st2 == skip_intro::WidgetApplyStatus::AlreadyArmed);
    }

    // 4. Already-finished widget must not be overwritten.
    {
        std::vector<unsigned char> buf(0x0540u, 0u);
        buf[kIsFinished] = 1u;
        const auto st = skip_intro::ApplyCopyrightSkipFields(
            buf.data(), kTimerSrc, kIsFinished, kEndWait, kSeqTimer);
        CHECK(st == skip_intro::WidgetApplyStatus::AlreadyFinished);
        std::uint16_t waitVal = 0xFFFFu;
        std::memcpy(&waitVal, buf.data() + kEndWait, sizeof(waitVal));
        CHECK(waitVal == 0u);
    }

    std::printf("[PASS] SkipIntro CDO/archetype rejection & pre-active arming tests\n");
}

#ifdef AC7_ENABLE_PORTABLE
void TestNonAc7Refusal() {
    std::vector<std::uint8_t> fake(0x4000u, 0u);
    fake[0] = 'M'; fake[1] = 'Z';
    const std::uint32_t lfanew = 0x80u;
    std::memcpy(fake.data() + 0x3Cu, &lfanew, sizeof(lfanew));
    std::memcpy(fake.data() + lfanew, "PE\0\0", 4);
    const std::uint16_t machine = 0x8664u;
    const std::uint16_t optMagic = 0x020Bu;
    const std::uint32_t sizeOfImg = 0x4000u;
    std::memcpy(fake.data() + lfanew + 4u, &machine, sizeof(machine));
    std::memcpy(fake.data() + lfanew + 24u, &optMagic, sizeof(optMagic));
    std::memcpy(fake.data() + lfanew + 24u + 56u, &sizeOfImg, sizeof(sizeOfImg));

    ac7p::PeImageInfo pe;
    CHECK(ac7p::ParsePeImage(fake.data(), fake.size(), pe));
    CHECK(!ac7p::LooksLikeAce7Image(pe));
    const skip_intro::ResolvedLayout r = skip_intro::ResolvePortableLayout(pe);
    CHECK(!r.valid);
    std::printf("[PASS] SkipIntro non-AC7 host refusal test\n");
}
#endif

void TestReferenceImage(const char* imagePath) {
    std::ifstream f(imagePath, std::ios::binary);
    CHECK(static_cast<bool>(f));
    if (!f) {
        return;
    }
    f.seekg(0, std::ios::end);
    const std::streamoff sz = f.tellg();
    f.seekg(0, std::ios::beg);
    CHECK(sz == 0x0441A000);
    std::vector<unsigned char> img(static_cast<std::size_t>(sz));
    f.read(reinterpret_cast<char*>(img.data()), sz);

    // Verify PE header identity (TimeDateStamp = 0x6362748E, SizeOfImage = 0x0441A000).
    CHECK(img[0] == 'M' && img[1] == 'Z');
    std::uint32_t lfanew = 0;
    std::memcpy(&lfanew, img.data() + 0x3Cu, sizeof(lfanew));
    CHECK(lfanew >= 0x40u && lfanew <= 0x1000u);
    CHECK(std::memcmp(img.data() + lfanew, "PE\0\0", 4) == 0);
    std::uint16_t machine = 0;
    std::uint32_t stamp = 0;
    std::uint16_t optMagic = 0;
    std::uint32_t sizeOfImage = 0;
    std::memcpy(&machine, img.data() + lfanew + 4u, sizeof(machine));
    std::memcpy(&stamp, img.data() + lfanew + 8u, sizeof(stamp));
    std::memcpy(&optMagic, img.data() + lfanew + 24u, sizeof(optMagic));
    std::memcpy(&sizeOfImage, img.data() + lfanew + 24u + 56u, sizeof(sizeOfImage));
    CHECK(machine == 0x8664u);
    CHECK(optMagic == 0x020Bu);
    CHECK(stamp == 0x6362748Eu);
    CHECK(sizeOfImage == 0x0441A000u);

    const std::uint8_t kOnInitPrologue[20] = {
        0x48u, 0x89u, 0x5Cu, 0x24u, 0x10u,
        0x57u,
        0x48u, 0x83u, 0xECu, 0x20u,
        0x48u, 0x8Bu, 0xD9u,
        0xC6u, 0x81u, 0x2Cu, 0x04u, 0x00u, 0x00u, 0x01u
    };
    const std::uint8_t kIsPreloadingPrologue[16] = {
        0x33u, 0xD2u,
        0x8Bu, 0xC2u,
        0x48u, 0x89u, 0x54u, 0x24u, 0x08u,
        0x48u, 0x39u, 0x91u, 0xB0u, 0x00u, 0x00u, 0x00u
    };
    const unsigned char kIsPreloadingStateBytes[] = {
        0x48, 0x8B, 0x41, 0x38,
        0x44, 0x8B, 0x80, 0x9C, 0x00, 0x00, 0x00
    };
    const unsigned char kTickPrefix[] = {
        0x40, 0x53, 0x48, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00
    };
    const unsigned char kVisualEndBytes[] = {
        0x8B, 0x83, 0x80, 0x02, 0x00, 0x00,
        0x89, 0x83, 0xCC, 0x04, 0x00, 0x00,
        0x66, 0xC7, 0x83, 0xC9, 0x04, 0x00, 0x00, 0x01, 0x00
    };
    const unsigned char kLoaderWaitBytes[] = {
        0x80, 0xBB, 0xC9, 0x04, 0x00, 0x00, 0x00, 0x74, 0x21
    };

    CHECK(std::memcmp(img.data() + 0x00656A30u, kOnInitPrologue, sizeof(kOnInitPrologue)) == 0);
    CHECK(std::memcmp(img.data() + 0x003D8CD0u, kIsPreloadingPrologue, sizeof(kIsPreloadingPrologue)) == 0);
    CHECK(std::memcmp(img.data() + 0x003D8CECu, kIsPreloadingStateBytes, sizeof(kIsPreloadingStateBytes)) == 0);
    CHECK(std::memcmp(img.data() + 0x00656FC0u, kTickPrefix, sizeof(kTickPrefix)) == 0);
    CHECK(std::memcmp(img.data() + 0x0065724Du, kVisualEndBytes, sizeof(kVisualEndBytes)) == 0);
    CHECK(std::memcmp(img.data() + 0x00657096u, kLoaderWaitBytes, sizeof(kLoaderWaitBytes)) == 0);

    CHECK(img[0x00657091u] == 0xE8u);
    std::int32_t setPageDisp = 0;
    std::memcpy(&setPageDisp, img.data() + 0x00657092u, sizeof(setPageDisp));
    CHECK(static_cast<std::int64_t>(0x00657096u) + setPageDisp == 0x00657330LL);

    CHECK(img[0x006570A6u] == 0xE8u);
    std::int32_t giIsPreDisp = 0;
    std::memcpy(&giIsPreDisp, img.data() + 0x006570A7u, sizeof(giIsPreDisp));
    CHECK(static_cast<std::int64_t>(0x006570ABu) + giIsPreDisp == 0x003CE550LL);

    CHECK(img[0x003CE557u] == 0xE9u);
    std::int32_t lmIsPreDisp = 0;
    std::memcpy(&lmIsPreDisp, img.data() + 0x003CE558u, sizeof(lmIsPreDisp));
    CHECK(static_cast<std::int64_t>(0x003CE55Cu) + lmIsPreDisp == 0x003D8CD0LL);
    std::printf("[PASS] SkipIntro reference image signatures (OnInit, IsPreloading, Tick, SetPage, VisEnd, LoaderWait)\n");

    // Verify HDE64 instruction-boundary calculation and relocation on both hooked functions.
    {
        std::size_t stealLen = 0u;
        CHECK(ac7p::ComputeSafeStealLen(img.data() + 0x00656A30u, 32u, 14u, 32u, stealLen, false));
        CHECK(stealLen == 20u);
        std::uint8_t relocBuf[64]{};
        std::size_t relocLen = 0u;
        CHECK(ac7p::RelocatePrologueNear(
            img.data() + 0x00656A30u, stealLen, 0x140656A30ULL,
            relocBuf, 0x144500000ULL, sizeof(relocBuf), relocLen));
        CHECK(relocLen == 20u);
        CHECK(std::memcmp(relocBuf, kOnInitPrologue, 20u) == 0);
    }
    {
        std::size_t stealLen = 0u;
        CHECK(ac7p::ComputeSafeStealLen(img.data() + 0x003D8CD0u, 32u, 14u, 32u, stealLen, false));
        CHECK(stealLen == 16u);
        std::uint8_t relocBuf[64]{};
        std::size_t relocLen = 0u;
        CHECK(ac7p::RelocatePrologueNear(
            img.data() + 0x003D8CD0u, stealLen, 0x1403D8CD0ULL,
            relocBuf, 0x144500060ULL, sizeof(relocBuf), relocLen));
        CHECK(relocLen == 16u);
        CHECK(std::memcmp(relocBuf, kIsPreloadingPrologue, 16u) == 0);
    }
    std::printf("[PASS] SkipIntro HDE64 steal-length & relocation parity (OnInit 20B, IsPreloading 16B)\n");

#ifdef AC7_ENABLE_PORTABLE
    ac7p::PeImageInfo pe;
    CHECK(ac7p::ParsePeImage(img.data(), img.size(), pe));
    CHECK(ac7p::IsNov2022Build(pe, true));
    const skip_intro::ResolvedLayout r = skip_intro::ResolvePortableLayout(pe);
    CHECK(r.valid);
    CHECK(r.copyrightOnInitRva == 0x00656A30u);
    CHECK(r.copyrightTickRva == 0x00656FC0u);
    CHECK(r.copyrightSetPageRva == 0x00657330u);
    CHECK(r.visualEndRva == 0x0065724Du);
    CHECK(r.loaderWaitRva == 0x00657096u);
    CHECK(r.isPreloadingRva == 0x003D8CD0u);
    CHECK(r.timerSourceOff == 0x0280u);
    CHECK(r.isActiveOff == 0x03B0u);
    CHECK(r.isFinishedOff == 0x03C5u);
    CHECK(r.endWaitFlagsOff == 0x04C9u);
    CHECK(r.sequenceTimerOff == 0x04CCu);
    CHECK(r.preloaderPtrOff == 0x0038u);
    CHECK(r.preloaderStateOff == 0x009Cu);
    CHECK(r.preloaderPendingOff == 0x0080u);
    std::printf("[PASS] SkipIntro forced portable resolver parity (100%% match to Nov 2022)\n");

    // Simulate another mod having already installed FF 25 detours at OnInit, Tick, and IsPreloading.
    std::uint8_t savedOnInit[14]{};
    std::uint8_t savedTick[14]{};
    std::uint8_t savedIsPre[14]{};
    std::memcpy(savedOnInit, img.data() + 0x00656A30u, 14u);
    std::memcpy(savedTick,   img.data() + 0x00656FC0u, 14u);
    std::memcpy(savedIsPre,  img.data() + 0x003D8CD0u, 14u);
    const std::uint8_t fakeJmp[14] = {
        0xFFu, 0x25u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0x00u, 0x00u
    };
    std::memcpy(img.data() + 0x00656A30u, fakeJmp, 14u);
    std::memcpy(img.data() + 0x00656FC0u, fakeJmp, 14u);
    std::memcpy(img.data() + 0x003D8CD0u, fakeJmp, 14u);

    const skip_intro::ResolvedLayout rChained = skip_intro::ResolvePortableLayout(pe);
    CHECK(rChained.valid);
    CHECK(rChained.copyrightOnInitRva == 0x00656A30u);
    CHECK(rChained.copyrightTickRva == 0x00656FC0u);
    CHECK(rChained.copyrightSetPageRva == 0x00657330u);
    CHECK(rChained.visualEndRva == 0x0065724Du);
    CHECK(rChained.loaderWaitRva == 0x00657096u);
    CHECK(rChained.isPreloadingRva == 0x003D8CD0u);
    CHECK(rChained.timerSourceOff == 0x0280u);
    CHECK(rChained.isActiveOff == 0x03B0u);
    CHECK(rChained.isFinishedOff == 0x03C5u);
    CHECK(rChained.endWaitFlagsOff == 0x04C9u);
    CHECK(rChained.sequenceTimerOff == 0x04CCu);
    CHECK(rChained.preloaderPtrOff == 0x0038u);
    CHECK(rChained.preloaderStateOff == 0x009Cu);
    CHECK(rChained.preloaderPendingOff == 0x0080u);

    std::memcpy(img.data() + 0x00656A30u, savedOnInit, 14u);
    std::memcpy(img.data() + 0x00656FC0u, savedTick,   14u);
    std::memcpy(img.data() + 0x003D8CD0u, savedIsPre,  14u);
    std::printf("[PASS] SkipIntro 3x FF 25 chained-image portable resolver parity\n");
#endif
}

} // namespace

int main(int argc, char** argv) {
    TestConfigParser();
    TestPreArmWidgetLogic();
#ifdef AC7_ENABLE_PORTABLE
    TestNonAc7Refusal();
#endif
    if (argc >= 2 && argv[1] && argv[1][0] != '\0') {
        TestReferenceImage(argv[1]);
    } else {
        std::printf("[SKIP] Reference image check (pass ac7_image.bin path to verify)\n");
    }
    if (g_Failures != 0) {
        std::fprintf(stderr, "TOTAL FAILURES: %d\n", g_Failures);
        return 1;
    }
    std::printf("ALL TESTS PASSED.\n");
    return 0;
}
