// Kept in its own .cpp so <windows.h> and its macros (min, max, ...) never
// leak into the game headers.
#include "AppPath.hpp"

#include <filesystem>
#include <vector>

#if defined(_WIN32)
    #define WIN32_LEAN_AND_MEAN
    #define NOMINMAX
    #include <windows.h>
#elif defined(__APPLE__)
    #include <mach-o/dyld.h>
    #include <cstdint>
#endif

namespace fs = std::filesystem;

namespace {

fs::path executableDir()
{
    std::error_code ec;
#if defined(_WIN32)
    std::vector<wchar_t> buf(MAX_PATH);
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return {};
        if (n < buf.size()) return fs::path(buf.data()).parent_path();
        buf.resize(buf.size() * 2);
    }
#elif defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::vector<char> buf(size);
    if (_NSGetExecutablePath(buf.data(), &size) != 0) return {};
    return fs::weakly_canonical(fs::path(buf.data()), ec).parent_path();
#else
    fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::path{} : exe.parent_path();
#endif
}

bool hasGameData(const fs::path& dir)
{
    std::error_code ec;
    return !dir.empty() && fs::is_directory(dir / "scripts", ec);
}

} // namespace

namespace app {

void enterDataDir()
{
    std::error_code ec;
#ifdef VH_DEV_DATA_DIR
    if (hasGameData(VH_DEV_DATA_DIR)) {
        fs::current_path(VH_DEV_DATA_DIR, ec);
        return;
    }
#endif
    fs::path dir = executableDir();
    if (hasGameData(dir)) fs::current_path(dir, ec);
}

} // namespace app
