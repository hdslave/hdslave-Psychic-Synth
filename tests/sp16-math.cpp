// The SP-16 build's inline fmax, fmin, rint and floor (src/engine.h) against libm, bit for bit. Built with the
// unit's flags and run under qemu-arm as a Cortex-A9.
//   sp16-math
// Round to nearest, flush-to-zero off: each must equal libm exactly (sign of zero and NaN included). The sysroot's
// libm is soft-float, so it rounds to nearest whatever the FPSCR says, while the unit's, compiled for the VFP,
// follows the FPSCR; in the other three modes rint below 2^21 is therefore checked against ceil, floor and trunc
// (integer code, the same in every mode), floor against floor, and fmax and fmin against libm. With flush-to-zero on
// (as the plug-in runs), the same checks hold for every input that is not a denormal: under it no arithmetic result
// is a denormal, so none reaches these functions in the plug-in.
#define PSYCHIC_SP16 1
#include "../src/engine.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#if ! defined(__arm__)
#error "sp16-math checks the ARM build"
#endif

namespace
{
uint32_t bitsOf (float x)
{
    uint32_t b;
    std::memcpy (&b, &x, sizeof b);
    return b;
}
float fromBits (uint32_t b)
{
    float x;
    std::memcpy (&x, &b, sizeof x);
    return x;
}
bool same (float a, float b) { return (a != a && b != b) || bitsOf (a) == bitsOf (b); }
// By its bits: under flush-to-zero a comparison would see a denormal as zero.
bool denormal (float x) { return (bitsOf (x) & 0x7f800000u) == 0 && (bitsOf (x) & 0x007fffffu) != 0; }

// FPSCR: rounding mode in bits 23:22 (0 nearest, 1 toward +inf, 2 toward -inf, 3 toward zero), FZ in bit 24.
void setFpscr (uint32_t mode, bool flush)
{
    uint32_t v;
    asm volatile ("vmrs %0, fpscr" : "=r"(v));
    v = (v & ~(7u << 22)) | (mode << 22) | (flush ? 1u << 24 : 0u);
    asm volatile ("vmsr fpscr, %0" ::"r"(v) : "memory");
}

// libm through volatile pointers, so the compiler neither folds nor inlines them.
float (*volatile libFmax) (float, float) = fmaxf;
float (*volatile libFmin) (float, float) = fminf;
float (*volatile libRint) (float) = rintf;
float (*volatile libFloor) (float) = floorf;
float (*volatile libCeil) (float) = ceilf;
float (*volatile libTrunc) (float) = truncf;
// The functions under test, also through pointers, so each call is a real call made under the FPSCR just set.
__attribute__ ((noinline)) float ourFmax (float a, float b) { return psychic::fmaxArm (a, b); }
__attribute__ ((noinline)) float ourFmin (float a, float b) { return psychic::fminArm (a, b); }
__attribute__ ((noinline)) float ourRint (float x) { return psychic::rintArm (x); }
__attribute__ ((noinline)) float ourFloor (float x) { return psychic::floorArm (x); }
__attribute__ ((noinline)) float ourClamp (float x, float lo, float hi) { return psychic::clampf (x, lo, hi); }

namespace reference {
using namespace psychic;
__attribute__ ((noinline)) float originalExp2 (float x)
{
    x = clampf (x, -40.0f, 40.0f); // the documented span, enforced (out-of-span bits would not be a float at all)
    const float xi = rintSmall (x), f = x - xi;
    const float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * (0.00961813f + f * 0.00133336f))));
    const int32_t bits = ((int32_t) xi + 127) << 23;
    float scale;
    std::memcpy (&scale, &bits, sizeof (scale));
    return p * scale;
}

}
__attribute__ ((noinline)) float ourExp2 (float x) { return psychic::exp2Fast (x); }

std::vector<float> inputs()
{
    std::vector<float> v;
    for (uint64_t b = 0; b < (1ull << 32); b += 2731) // every 2,731st bit pattern: both signs, every exponent
        v.push_back (fromBits ((uint32_t) b));
    const float specials[] = { 0.0f, -0.0f, 0.5f, -0.5f, 1.5f, -1.5f, 2.5f, -2.5f, 0.49999997f, -0.49999997f, 8388607.5f,
                               -8388607.5f, 8388608.0f, -8388608.0f, 8388609.0f, 4194303.75f, 16777216.0f, 1e-45f, -1e-45f,
                               1.17549435e-38f, 3.4028235e38f, -3.4028235e38f, INFINITY, -INFINITY, NAN, -NAN };
    for (float s : specials)
        v.push_back (s);
    for (int i = -4096; i <= 4096; ++i) // every quarter step around zero, where pitch and phase live
        v.push_back ((float) i * 0.25f), v.push_back (std::nextafter ((float) i * 0.25f, 1e9f)), v.push_back (std::nextafter ((float) i * 0.25f, -1e9f));
    return v;
}
} // namespace

int main()
{
    const std::vector<float> in = inputs();
    const char* modes[] = { "nearest", "toward +inf", "toward -inf", "toward zero" };
    long checks = 0, failed = 0;
    std::map<std::string, long> byKind;
    auto fail = [&] (const char* what, const char* mode, bool flush, float a, float b, float ours, float theirs) {
        if (byKind[std::string (what) + ", " + mode + (flush ? ", flush" : "")]++ == 0)
            std::printf ("FAIL %s, %s%s: (%08x, %08x) gave %08x, expected %08x\n", what, mode, flush ? ", flush" : "", (unsigned) bitsOf (a),
                         (unsigned) bitsOf (b), (unsigned) bitsOf (ours), (unsigned) bitsOf (theirs));
        ++failed;
    };
    for (int flush = 0; flush < 2; ++flush)
        for (uint32_t mode = 0; mode < 4; ++mode)
        {
            setFpscr (mode, flush);
            for (size_t i = 0; i < in.size(); ++i)
            {
                const float x = in[i];
                if (flush && denormal (x))
                    continue;
                // From 2^21 (and for a NaN or an infinity) rintArm is libm's rintf itself.
                const bool inline_ = std::fabs (x) < 2097152.0f;
                float theirs = mode == 0 || ! inline_ ? libRint (x) : mode == 1 ? libCeil (x) : mode == 2 ? libFloor (x) : libTrunc (x);
                float ours = ourRint (x);
                ++checks;
                if (! same (ours, theirs))
                    fail ("rint", modes[mode], flush, x, 0.0f, ours, theirs);
                if (std::fabs (x) <= 40.0f)
                {
                    ours = ourExp2 (x), theirs = reference::originalExp2 (x), ++checks;
                    if (! same (ours, theirs))
                        fail ("exp2", modes[mode], flush, x, 0.0f, ours, theirs);
                }
                ours = ourFloor (x), theirs = libFloor (x), ++checks;
                if (! same (ours, theirs))
                    fail ("floor", modes[mode], flush, x, 0.0f, ours, theirs);
                // fmax and fmin: x against its neighbour in the list, a signed zero, a NaN and itself.
                const float others[] = { in[(i + 1) % in.size()], 0.0f, -0.0f, NAN, x };
                for (float y : others)
                {
                    if (flush && denormal (y))
                        continue;
                    for (int swap = 0; swap < 2; ++swap)
                    {
                        const float a = swap ? y : x, b = swap ? x : y;
                        ours = ourFmax (a, b), theirs = libFmax (a, b), ++checks;
                        if (! same (ours, theirs))
                            fail ("fmax", modes[mode], flush, a, b, ours, theirs);
                        ours = ourFmin (a, b), theirs = libFmin (a, b), ++checks;
                        if (! same (ours, theirs))
                            fail ("fmin", modes[mode], flush, a, b, ours, theirs);
                    }
                }
                ours = ourClamp (x, -40.0f, 40.0f), theirs = libFmin (libFmax (x, -40.0f), 40.0f), ++checks;
                if (! same (ours, theirs))
                    fail ("clampf", modes[mode], flush, x, 40.0f, ours, theirs);
                ours = ourClamp (x, 0.0f, 1.0f), theirs = libFmin (libFmax (x, 0.0f), 1.0f), ++checks;
                if (! same (ours, theirs))
                    fail ("clampf_0_1", modes[mode], flush, x, 1.0f, ours, theirs);
                ours = ourClamp (x, -0.0f, 1.0f), theirs = libFmin (libFmax (x, -0.0f), 1.0f), ++checks;
                if (! same (ours, theirs))
                    fail ("clampf_-0_1", modes[mode], flush, x, 1.0f, ours, theirs);
                ours = ourClamp (x, -1.0f, -0.0f), theirs = libFmin (libFmax (x, -1.0f), -0.0f), ++checks;
                if (! same (ours, theirs))
                    fail ("clampf_-1_-0", modes[mode], flush, x, -0.0f, ours, theirs);
            }
        }
    setFpscr (0, false);
    for (const auto& [kind, n] : byKind)
        std::printf ("  %s: %ld failed\n", kind.c_str(), n);
    std::printf ("SP-16 inline math: %ld checks, %ld failed (%zu inputs, 4 rounding modes, flush-to-zero off and on)\n", checks, failed,
                 in.size());
    return failed ? 1 : 0;
}
