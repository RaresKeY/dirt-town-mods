#pragma once

#include <stdint.h>

#ifdef __cplusplus

#if defined(_WIN32)
#define DT_PAPER_BUTTON_ABI
#else
#define DT_PAPER_BUTTON_ABI __attribute__((ms_abi))
#endif

struct DtPaperButton {
    using LegacyFn = bool (DT_PAPER_BUTTON_ABI *)(const char*, uint32_t, uint8_t, float, const char*);
    using StagingFn = bool (DT_PAPER_BUTTON_ABI *)(const char*, uint32_t, uint8_t, float, const char*, float);

    constexpr DtPaperButton(LegacyFn fn = nullptr) : legacy_(fn) {}

    static DtPaperButton resolve(void* address, bool takes_extra_width) {
        if (!takes_extra_width)
            return DtPaperButton(reinterpret_cast<LegacyFn>(address));
        DtPaperButton button;
        button.staging_ = reinterpret_cast<StagingFn>(address);
        return button;
    }

    explicit operator bool() const { return legacy_ || staging_; }

    bool operator()(const char* label, uint32_t style, uint8_t active, float padding, const char* help) const {
        // Staging adds a separate width adjustment. Stock buttons ordinarily pass zero.
        if (staging_)
            return staging_(label, style, active, padding, help, 0.0f);
        return legacy_(label, style, active, padding, help);
    }

private:
    LegacyFn legacy_ = nullptr;
    StagingFn staging_ = nullptr;
};

#undef DT_PAPER_BUTTON_ABI

#endif
