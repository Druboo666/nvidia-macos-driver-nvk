#pragma once

static inline bool nvrmPqBlocksComplete(const unsigned char *bytes, unsigned length)
{
    if (!bytes || length < 256 || length != 128u * (1u + bytes[126])) return false;
    for (unsigned i = 0; i != 8; ++i)
        if (bytes[i] != (i && i < 7 ? 255 : 0)) return false;
    for (unsigned end = length; end; end -= 128) {
        unsigned sum = 0;
        for (unsigned i = end - 128; i < end; ++i) sum += bytes[i];
        if (sum & 255u) return false;
    }
    return true;
}

static inline bool nvrmUhdFrequency(unsigned long long clock, unsigned blankX, unsigned blankY)
{
    if (!clock || clock > 1600000000 || !blankX || blankX > 4096 || !blankY || blankY > 2160) return false;
    const unsigned total = (3840 + blankX) * (2160 + blankY);
    const unsigned rate = (unsigned)((1000 * clock + total / 2) / total);
    const struct { unsigned hz, tolerance; } allowed[] = {
        {30, 50}, {50, 100}, {60, 100}, {100, 200}, {120, 300}, {144, 200}, {160, 300}
    };
    for (const auto &band : allowed)
        if (rate + band.tolerance - band.hz * 1000 <= 2 * band.tolerance) return true;
    return false;
}

static inline bool nvrmDesktopRaster(const IODetailedTimingInformationV2 &t)
{
    if (t.horizontalActive != 3840 || t.verticalActive != 2160 || t.horizontalScaled ||
        t.verticalScaled || t.scalerFlags || (t.signalConfig & kIOInterlacedCEATiming)) return false;
    if (t.pixelEncoding && t.pixelEncoding != kIOPixelEncodingRGB444) return false;
    if (t.dynamicRange && t.dynamicRange != kIODynamicRangeSDR && t.dynamicRange != kIODynamicRangeHDR10)
        return false;
    if (t.bitsPerColorComponent && t.bitsPerColorComponent != kIOBitsPerColorComponent10) return false;
    return nvrmUhdFrequency(t.pixelClock, t.horizontalBlanking, t.verticalBlanking);
}

static inline bool nvrmTwinSurface(const IODetailedTimingInformationV2 &t)
{
    return t.detailedTimingModeID / 65536u == 5 && t.dynamicRange == kIODynamicRangeHDR10 &&
        t.bitsPerColorComponent == kIOBitsPerColorComponent10 && t.colorimetry == kIOColorimetryBT2100 &&
        t.pixelEncoding == kIOPixelEncodingRGB444 && nvrmDesktopRaster(t);
}

static inline unsigned nvrmDesktopTwinId(const IODetailedTimingInformationV2 &t)
{
    const unsigned offset = t.detailedTimingModeID - 0x10000u;
    if (offset > 0xff00u || offset % 256 || t.dynamicRange == kIODynamicRangeHDR10 || !nvrmDesktopRaster(t))
        return 0;
    return 0x50000u + offset;
}

template <typename Matrix> static inline void nvrmL10rInput(Matrix &transform)
{
    for (auto &coefficients : transform.m) {
        const auto blue = coefficients[2];
        coefficients[2] = coefficients[0];
        coefficients[0] = blue;
    }
}
