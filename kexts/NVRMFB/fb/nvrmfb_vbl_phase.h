#ifndef NVRMFB_VBL_PHASE_H
#define NVRMFB_VBL_PHASE_H

struct NvrmVblPhase {
    enum Mode : unsigned { Off, Observe, Guard };
    enum Verdict : unsigned { Pass, Timely, WouldDefer, Defer };
    static constexpr int startupMask(int requests) {
#if defined(NVRMFB_VBL_PRIMARY_GUARD)
        static_assert(NVRMFB_VBL_PRIMARY_GUARD == 0 || NVRMFB_VBL_PRIMARY_GUARD == 1,
                      "NVRMFB_VBL_PRIMARY_GUARD must be 0 or 1");
        return NVRMFB_VBL_PRIMARY_GUARD && (requests == 1 || requests == 3) ? 1 : 0;
#else
        (void)requests;
        return 0;
#endif
    }

    static Mode mode(int mask, unsigned head) {
        if (mask < 0 || mask > 15 || head > 1) return Off;
        const unsigned flags = (static_cast<unsigned>(mask) >> head) & 5u;
        return flags == 1 ? Guard : flags == 4 ? Observe : Off;
    }

    void reset() {
        interval = 0;
        count = next = quiet = 0;
        selected = Off;
        pending = false;
    }
    void edge(Mode mode, uint64_t period, uint64_t tick, bool traced) {
        if (mode == Off || !tick || period < 64 || period > (~uint64_t(0) / 16)) {
            reset();
            return;
        }
        if (selected != mode || interval != period || traced) reset();
        if (count) {
            const uint64_t prev = history[(next + 7) & 7];
            if (tick <= prev || tick - prev < period / 2 || tick - prev > period + period / 2) reset();
        }
        selected = mode;
        interval = period;
        history[next] = tick;
        next = (next + 1) & 7;
        if (count < 8) ++count;
        if (quiet) --quiet;
        pending = !traced;
    }
    Verdict delivery(Mode mode, uint64_t period, uint64_t now, bool armed) {
        const bool eligible = mode != Off && mode == selected && period == interval && pending && armed && count == 8 && !quiet;
        pending = false;
        quiet = 8;
        if (!eligible) return Pass;
        const uint64_t latest = history[(next + 7) & 7];
        if (now < latest || now - latest >= interval / 2) return Pass;
        const uint64_t tolerance = interval / 32;
        unsigned late = 0;
        uint64_t low = interval, high = 0;
        for (unsigned age = 1; age < 8; ++age) {
            const uint64_t since = now - history[(next + 7 - age) & 7];
            const uint64_t expected = interval * age;
            if (since <= expected + tolerance || since >= expected + interval / 2) continue;
            const uint64_t drift = since - expected;
            if (drift < low) low = drift;
            if (drift > high) high = drift;
            ++late;
        }
        if (late < 6 || high - low > tolerance) return Timely;
        return mode == Guard ? Defer : WouldDefer;
    }

private:
    uint64_t history[8] = {};
    uint64_t interval = 0;
    unsigned count = 0, next = 0, quiet = 0;
    Mode selected = Off;
    bool pending = false;
};

#endif
