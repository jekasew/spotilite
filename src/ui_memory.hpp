#pragma once

#include <windows.h>
#include <psapi.h>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>

namespace sl {

// Older Windows builds only expose the total working set through PSAPI.
// Count resident, non-shareable pages there, without loading performance counters.
inline std::optional<SIZE_T> private_bytes_from_pages() {
    PROCESS_MEMORY_COUNTERS counters{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) return {};
    SYSTEM_INFO sys{};
    GetSystemInfo(&sys);
    // QueryWorkingSet writes a count followed by one ULONG_PTR per page. Include
    // headroom for this buffer and other pages faulted in since the first query.
    const SIZE_T capacity = counters.WorkingSetSize / sys.dwPageSize + 512;
    if (capacity >= MAXDWORD / sizeof(PSAPI_WORKING_SET_BLOCK)) return {};
    std::unique_ptr<PSAPI_WORKING_SET_BLOCK[]> pages(new (std::nothrow) PSAPI_WORKING_SET_BLOCK[capacity + 1]);
    const auto buffer_size = static_cast<DWORD>((capacity + 1) * sizeof(PSAPI_WORKING_SET_BLOCK));
    if (!pages || !QueryWorkingSet(GetCurrentProcess(), pages.get(), buffer_size)) return {};
    const SIZE_T count = pages[0].Flags;
    if (count > capacity) return {};
    SIZE_T private_pages = 0;
    for (SIZE_T i = 1; i <= count; ++i) if (!pages[i].Shared) ++private_pages;
    return private_pages * sys.dwPageSize;
}

inline std::optional<SIZE_T> ui_private_working_set() {
    // PROCESS_MEMORY_COUNTERS_EX2 layout for MinGW headers that stop at EX.
    struct Counters {
        PROCESS_MEMORY_COUNTERS_EX base;
        SIZE_T private_working_set = SIZE_MAX;
        ULONG64 shared_commit;
    } counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)) &&
        counters.base.cb == sizeof(counters) && counters.private_working_set <= counters.base.WorkingSetSize)
        return counters.private_working_set;
    return private_bytes_from_pages();
}

constexpr int memory_tenths(std::uint64_t bytes) {
    constexpr std::uint64_t mib = 1024 * 1024;
    return static_cast<int>((bytes * 10 + mib / 2) / mib);
}

} // namespace sl
