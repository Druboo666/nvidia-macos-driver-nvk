#ifndef NVRMFB_VBL_PHASE_H
#define NVRMFB_VBL_PHASE_H

struct NvrmVblPhase {
    enum Mode : unsigned { Off, Observe, Guard };
    enum Verdict : unsigned { Pass, Timely, WouldDefer, Defer };
    enum Reference : unsigned { None, Compared, Extra };
    Reference reference = None;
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
        interval = lastForwarded = lastPeriod = 0;
        reference = None;
        count = next = quiet = 0;
        selected = Off;
        pending = false;
    }
    void edge(Mode mode, uint64_t period, uint64_t tick, bool traced, uint64_t reported = 0) {
        if (mode == Off || !tick || period < 64 || period > (~uint64_t(0) / 16)) {
            reset();
            return;
        }
        if (selected != mode || interval != period || traced) reset();
        if (lastPeriod != reported) lastForwarded = lastPeriod = 0;
        if (count) {
            const uint64_t prev = history[(next + 7) & 7];
            if (tick <= prev || tick - prev >= 2 * period) reset();
            else if (tick - prev < period / 2 || tick - prev > period + period / 2) count = next = 0;
        }
        selected = mode;
        interval = period;
        history[next] = tick;
        next = (next + 1) & 7;
        if (count < 8) ++count;
        if (quiet) --quiet;
        pending = !traced;
    }
    Verdict delivery(Mode mode, uint64_t period, uint64_t now, bool armed, uint64_t reported = 0) {
        reference = None;
        const bool valid = mode != Off && mode == selected && period == interval && pending && armed;
        const bool eligible = valid && count == 8 && !quiet;
        const uint64_t previous = lastPeriod == reported ? lastForwarded : 0;
        lastForwarded = lastPeriod = 0;
        pending = false;
        quiet = 8;
        if (!valid) return Pass;
        const uint64_t latest = history[(next + 7) & 7];
        if (now < latest || now - latest >= interval / 2) return Pass;
        if (reported >= 64 && reported >= period - period / 32 && reported <= period + period / 32) {
            lastForwarded = now;
            lastPeriod = reported;
        }
        if (!eligible) return Pass;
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
        const bool local = late >= 6 && high - low <= tolerance;
        if (lastPeriod && previous && now > previous) {
            const uint64_t elapsed = now - previous;
            const uint64_t periods = elapsed / lastPeriod;
            if (periods >= 8 && periods < 16384) {
                reference = Compared;
                const uint64_t residual = elapsed % lastPeriod;
                if (!local && residual > lastPeriod / 32 && residual < lastPeriod / 2)
                    reference = Extra;
            }
        }
        if (!local && reference != Extra) return Timely;
        if (mode == Observe) return WouldDefer;
        lastForwarded = lastPeriod = 0;
        return Defer;
    }

private:
    uint64_t history[8] = {};
    uint64_t interval = 0;
    uint64_t lastForwarded = 0, lastPeriod = 0;
    unsigned count = 0, next = 0, quiet = 0;
    Mode selected = Off;
    bool pending = false;
};

#endif
