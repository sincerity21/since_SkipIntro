// Offline unit and reference-image signature tests for SkipIntro v1.1.0.

#include "../src/config.h"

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

    CHECK(std::memcmp(img.data() + 0x00656FC0u, kTickPrefix, sizeof(kTickPrefix)) == 0);
    CHECK(std::memcmp(img.data() + 0x0065724Du, kVisualEndBytes, sizeof(kVisualEndBytes)) == 0);
    CHECK(std::memcmp(img.data() + 0x00657096u, kLoaderWaitBytes, sizeof(kLoaderWaitBytes)) == 0);
    std::printf("[PASS] SkipIntro reference image signatures (3 RVAs)\n");
}

} // namespace

int main(int argc, char** argv) {
    TestConfigParser();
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
