#include "update_host.h"
#include "update_package.h"

namespace {
using namespace ib::update;

// This executable links the production verifier, never the lab verifier.
void TestRelease(const fs::path& package, const fs::path& dll) {
    Require(TrustedKey(), "missing production public key");
    Game game(true, dll, package);
    Package signedImage;
    auto result = ReadPackage(game.package.c_str(), signedImage);
    Require(result == PackageResult::Ok, "production package rejected " + std::to_string(int(result)));
    Require(signedImage.build == 1501003 && signedImage.version == "1.5.1", "wrong release identity");
    Digest digest{};
    const auto expected = Read(dll);
    Require(FileHash(dll.c_str(), digest) && digest == signedImage.digest &&
            expected.size() == signedImage.dll.size() &&
            !std::memcmp(expected.data(), signedImage.dll.data(), expected.size()), "wrong release DLL");
    game.ExpectClean();
    CheckInHost(game, L"--current");

    auto reject = [&](const std::string& bytes, PackageResult status, const char* label) {
        Write(game.package, bytes);
        Package invalid;
        Require(ReadPackage(game.package.c_str(), invalid) == status && invalid.dll.empty(), label);
        CheckInHost(game, status == PackageResult::Integrity ? L"--integrity" : L"--signature");
    };
    auto bytes = Read(package);
    const auto end = bytes.rfind("PK\x05\x06");
    constexpr char prefix[] = "IBUP/1\nworkshop=3867049601\ntarget=IntelligentBracelet.dll\narch=x86\napi=2\n";
    Require(end != bytes.npos && end + 22 < bytes.size() &&
            bytes.compare(end + 22, sizeof(prefix) - 1, prefix) == 0, "workshop identity");
    // Keep the signature well-formed. Rejection must reach signature verification.
    auto& digit = bytes.at(bytes.size() - 2);
    const char saved = digit;
    digit = saved == '0' ? '1' : '0';
    reject(bytes, PackageResult::Signature, "changed signature accepted");
    digit = saved;
    bytes.at(bytes.size() / 2) ^= 1;
    reject(bytes, PackageResult::Integrity, "changed DLL accepted");
    bytes.at(bytes.size() / 2) ^= 1;
    bytes.resize(end + 22);
    bytes[end + 20] = bytes[end + 21] = 0;
    reject(bytes, PackageResult::Signature, "unsigned package accepted");
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 2) return HostMain(argv[1]);
        Require(argc == 3, "usage: release.exe <package.vpk> <expected.dll>");
        TestRelease(fs::absolute(argv[1]), fs::absolute(argv[2]));
        std::puts("PASS: 1.5.1 production signature, workshop identity, exact DLL and isolated host checks");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
