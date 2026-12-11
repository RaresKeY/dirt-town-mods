#pragma once

#include <stdint.h>

namespace dt_control_settings {

class FileState {
public:
    bool ready() const { return ready_; }
    bool needs_service() const { return !ready_ || reset_pending_ || write_pending_; }

    void changed() {
        if (ready_) {
            write_pending_ = true;
            retry_at_ = 0u;
        }
    }

    void request_reset() {
        reset_pending_ = true;
        retry_at_ = 0u;
    }

    template<class Read, class Reset, class Write>
    void service(uint64_t now_ms, Read read, Reset reset, Write write) {
        if (!needs_service() || now_ms < retry_at_) return;
        retry_at_ = now_ms + 1000u;
        if (!ready_) {
            if (!read()) return;
            ready_ = true;
        }
        // A confirmed reset must follow the read so it keeps unrelated settings.
        if (reset_pending_) {
            reset();
            reset_pending_ = false;
            write_pending_ = true;
        }
        if (write_pending_ && write()) write_pending_ = false;
    }

private:
    bool ready_ = false;
    bool reset_pending_ = false;
    bool write_pending_ = false;
    uint64_t retry_at_ = 0u;
};

#ifdef _WIN32
extern "C" {
__declspec(dllimport) uint32_t __stdcall GetFileAttributesW(const char16_t* path);
__declspec(dllimport) uint32_t __stdcall GetLastError();
__declspec(dllimport) uint64_t __stdcall GetTickCount64();
__declspec(dllimport) int __stdcall MultiByteToWideChar(uint32_t code_page, uint32_t flags, const char* source,
                                                        int source_size, char16_t* output, int output_size);
}

inline bool file_missing(const char* path) {
    constexpr uint32_t kUtf8 = 65001u;
    constexpr uint32_t kRejectInvalidChars = 8u;
    constexpr uint32_t kInvalidFileAttributes = 0xffffffffu;
    constexpr uint32_t kFileNotFound = 2u;
    char16_t wide_path[1024];
    if (!path || !*path || !MultiByteToWideChar(kUtf8, kRejectInvalidChars, path, -1, wide_path, 1024)) return false;
    return GetFileAttributesW(wide_path) == kInvalidFileAttributes && GetLastError() == kFileNotFound;
}

inline uint64_t clock_ms() { return GetTickCount64(); }
#endif

} // namespace dt_control_settings
