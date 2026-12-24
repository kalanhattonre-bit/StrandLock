#include "engine/Drive.h"

#include "engine/EngineMath.h"

#include <algorithm>

// SSE2 (every x64 machine has it; never AVX or FMA, PLUGIN-PLAN 1.6) holds one double of each channel. Elsewhere, and when a
// test asks for it, the same steps run on each channel by itself, in the same order, so the bits are the same.
#if defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64)
 #define SL_DRIVE_SSE2 1
 #include <emmintrin.h>
#else
 #define SL_DRIVE_SSE2 0
#endif

#if defined(_MSC_VER)
 #define SL_DRIVE_INLINE __forceinline
#else
 #define SL_DRIVE_INLINE inline __attribute__ ((always_inline))
#endif

namespace sl::engine
{
    namespace
    {
        // ---- constants (tools/shaping/drive-ref.js, all digits) ----
        constexpr double kGauss = 1.2533141373155003;     // sqrt (pi / 2)
        constexpr double kFadeInDb = 12;
        constexpr double kSlewDbPerS = 3000;
        constexpr double kDriveSlewSeconds = 0.010;
        constexpr double kFadeSeconds = 0.004;
        constexpr double kIdleSeconds = 0.020;
        constexpr double kDcHz = 20;
        constexpr double kSlowHz = 10;
        constexpr double kTapeF1 = 3000, kTapeF2 = 6000;
        constexpr double kTapeEven = 0.25;
        constexpr double kLevelSilent = 1e-4;             // a sum of |x| under this is no sound
        //                              Soft  Tape  Harm  Hard  Fold
        constexpr double kK[5] =      { 0.31, 0.31, 0,    0.38, 0.62 };
        constexpr double kSlope[5] =  { 0.80, 0.80, 0,    0.80, 0.35 };
        constexpr double kHarmRef = 1.5957691216057308;   // sqrt (8 / pi)
        constexpr double kHarmRef2 = 2.5464790894703255;  // 8 / pi
        constexpr double kFoldKneeDb = 24, kFoldSlope2 = 0.07;
        constexpr double kHVe = 0.64830, kHVo = 0.84775, kHCo = 0.20086;

        // half-band filters: elliptic, two all-pass branches (0, 2, 4.. in branch A, 1, 3, 5.. in branch B)
        constexpr double kHbOuter[DriveStage::kOuter] = { 0.057517185398527154, 0.2059330315051795, 0.3922044347000687, 0.5693387832524198,
                                                          0.713911428354714, 0.8229583565036125, 0.9042701536745227, 0.9694581539359977 };
        constexpr double kHbInner[DriveStage::kInner] = { 0.07022405925320405, 0.2850862804444172, 0.6845413589235864 };

        // Auto Gain, one entry per 3 dB of total drive: the curve's RMS and its correlation with the dry signal
        constexpr int kAgStep = 3, kAgLast = 20;
        constexpr double kAgQ[5][kAgLast + 1] = {
            { 0.2867, 0.3556, 0.4314, 0.5106, 0.5892, 0.6635, 0.7310, 0.7900, 0.8400, 0.8815, 0.9151, 0.9420, 0.9633, 0.9799, 0.9928, 1.0028, 1.0105, 1.0163, 1.0208, 1.0242, 1.0269 },
            { 0.2826, 0.3447, 0.4096, 0.4736, 0.5334, 0.5866, 0.6318, 0.6690, 0.6986, 0.7217, 0.7395, 0.7533, 0.7638, 0.7692, 0.7728, 0.7753, 0.7770, 0.7781, 0.7788, 0.7793, 0.7796 },
            {},
            { 0.3903, 0.4973, 0.6053, 0.7017, 0.7808, 0.8429, 0.8903, 0.9262, 0.9531, 0.9733, 0.9885, 0.9999, 1.0085, 1.0150, 1.0199, 1.0236, 1.0264, 1.0285, 1.0301, 1.0313, 1.0323 },
            { 0.5411, 0.5837, 0.6235, 0.6586, 0.6873, 0.7086, 0.7222, 0.7289, 0.7303, 0.7301, 0.7298, 0.7293, 0.7288, 0.7282, 0.7274, 0.7266, 0.7257, 0.7248, 0.7237, 0.7226, 0.7214 } };
        constexpr double kAgRho[5][kAgLast + 1] = {
            { 0.9968, 0.9934, 0.9874, 0.9783, 0.9661, 0.9510, 0.9340, 0.9163, 0.8988, 0.8823, 0.8674, 0.8544, 0.8432, 0.8339, 0.8263, 0.8202, 0.8152, 0.8113, 0.8083, 0.8059, 0.8040 },
            { 0.9911, 0.9870, 0.9814, 0.9743, 0.9659, 0.9568, 0.9477, 0.9389, 0.9311, 0.9244, 0.9188, 0.9144, 0.9109, 0.9084, 0.9065, 0.9051, 0.9042, 0.9035, 0.9030, 0.9027, 0.9025 },
            {},
            { 0.9993, 0.9948, 0.9825, 0.9624, 0.9378, 0.9129, 0.8902, 0.8707, 0.8547, 0.8418, 0.8317, 0.8238, 0.8177, 0.8130, 0.8094, 0.8066, 0.8045, 0.8029, 0.8017, 0.8008, 0.8001 },
            { 0.9869, 0.9796, 0.9679, 0.9495, 0.9211, 0.8781, 0.8155, 0.7290, 0.6176, 0.5926, 0.5670, 0.5406, 0.5138, 0.4865, 0.4589, 0.4311, 0.4033, 0.3756, 0.3482, 0.3212, 0.2948 } };

        constexpr double kP2[12] = { 1, 0.6931471805599453, 0.24022650695910072, 0.05550410866482158, 0.009618129107628477, 0.0013333558146428443,
                                     0.00015403530393381608, 0.000015252733804059841, 0.0000013215486790144307, 1.0178086009239699e-7,
                                     7.054911620801122e-9, 4.445538271870811e-10 };

        // ---- one double per channel, plain ----
        struct Pair
        {
            double l, r;

            static SL_DRIVE_INLINE Pair all (double x) noexcept { return { x, x }; }
            static SL_DRIVE_INLINE Pair make (double left, double right) noexcept { return { left, right }; }
            static SL_DRIVE_INLINE Pair load (const double* p) noexcept { return { p[0], p[1] }; }
            SL_DRIVE_INLINE void store (double* p) const noexcept { p[0] = l; p[1] = r; }
            SL_DRIVE_INLINE void split (double& left, double& right) const noexcept { left = l; right = r; }
        };
        SL_DRIVE_INLINE Pair operator+ (Pair a, Pair b) noexcept { return { a.l + b.l, a.r + b.r }; }
        SL_DRIVE_INLINE Pair operator- (Pair a, Pair b) noexcept { return { a.l - b.l, a.r - b.r }; }
        SL_DRIVE_INLINE Pair operator* (Pair a, Pair b) noexcept { return { a.l * b.l, a.r * b.r }; }
        SL_DRIVE_INLINE Pair operator/ (Pair a, Pair b) noexcept { return { a.l / b.l, a.r / b.r }; }
        SL_DRIVE_INLINE Pair root (Pair a) noexcept { return { std::sqrt (a.l), std::sqrt (a.r) }; }
        SL_DRIVE_INLINE Pair floorOf (Pair a) noexcept { return { std::floor (a.l), std::floor (a.r) }; }
        /** a < b ? a : b and a > b ? a : b: the second one when they are equal or one is NaN, as minpd and maxpd. */
        SL_DRIVE_INLINE Pair least (Pair a, Pair b) noexcept { return { a.l < b.l ? a.l : b.l, a.r < b.r ? a.r : b.r }; }
        SL_DRIVE_INLINE Pair most (Pair a, Pair b) noexcept { return { a.l > b.l ? a.l : b.l, a.r > b.r ? a.r : b.r }; }
        /** a > b ? x : y */
        SL_DRIVE_INLINE Pair whenAbove (Pair a, Pair b, Pair x, Pair y) noexcept { return { a.l > b.l ? x.l : y.l, a.r > b.r ? x.r : y.r }; }
        /** a is 0 ? x : y */
        SL_DRIVE_INLINE Pair whenZero (Pair a, Pair x, Pair y) noexcept { return { a.l == 0 ? x.l : y.l, a.r == 0 ? x.r : y.r }; }

       #if SL_DRIVE_SSE2
        // ---- the same in one register: left low, right high ----
        struct Quad
        {
            __m128d v;

            static SL_DRIVE_INLINE Quad all (double x) noexcept { return { _mm_set1_pd (x) }; }
            static SL_DRIVE_INLINE Quad make (double left, double right) noexcept { return { _mm_set_pd (right, left) }; }
            static SL_DRIVE_INLINE Quad load (const double* p) noexcept { return { _mm_loadu_pd (p) }; }
            SL_DRIVE_INLINE void store (double* p) const noexcept { _mm_storeu_pd (p, v); }
            SL_DRIVE_INLINE void split (double& left, double& right) const noexcept { _mm_storel_pd (&left, v); _mm_storeh_pd (&right, v); }
        };
        SL_DRIVE_INLINE Quad operator+ (Quad a, Quad b) noexcept { return { _mm_add_pd (a.v, b.v) }; }
        SL_DRIVE_INLINE Quad operator- (Quad a, Quad b) noexcept { return { _mm_sub_pd (a.v, b.v) }; }
        SL_DRIVE_INLINE Quad operator* (Quad a, Quad b) noexcept { return { _mm_mul_pd (a.v, b.v) }; }
        SL_DRIVE_INLINE Quad operator/ (Quad a, Quad b) noexcept { return { _mm_div_pd (a.v, b.v) }; }
        SL_DRIVE_INLINE Quad root (Quad a) noexcept { return { _mm_sqrt_pd (a.v) }; }
        /** floor for values that fit an int32 (Fold holds its turns well inside). */
        SL_DRIVE_INLINE Quad floorOf (Quad a) noexcept
        {
            const __m128d whole = _mm_cvtepi32_pd (_mm_cvttpd_epi32 (a.v));
            return { _mm_sub_pd (whole, _mm_and_pd (_mm_cmpgt_pd (whole, a.v), _mm_set1_pd (1.0))) };
        }
        SL_DRIVE_INLINE Quad least (Quad a, Quad b) noexcept { return { _mm_min_pd (a.v, b.v) }; }
        SL_DRIVE_INLINE Quad most (Quad a, Quad b) noexcept { return { _mm_max_pd (a.v, b.v) }; }
        SL_DRIVE_INLINE Quad pick (__m128d mask, Quad x, Quad y) noexcept { return { _mm_or_pd (_mm_and_pd (mask, x.v), _mm_andnot_pd (mask, y.v)) }; }
        SL_DRIVE_INLINE Quad whenAbove (Quad a, Quad b, Quad x, Quad y) noexcept { return pick (_mm_cmpgt_pd (a.v, b.v), x, y); }
        SL_DRIVE_INLINE Quad whenZero (Quad a, Quad x, Quad y) noexcept { return pick (_mm_cmpeq_pd (a.v, _mm_setzero_pd()), x, y); }
       #endif

        // ---- the curves; V is Pair or Quad ----

        /** x held to -edge .. edge: x < -edge ? -edge : x > edge ? edge : x (NaN stays NaN) */
        template <class V>
        SL_DRIVE_INLINE V hold (V x, double edge) noexcept { return least (V::all (edge), most (V::all (-edge), x)); }

        /** JS sinT */
        template <class V>
        SL_DRIVE_INLINE V sinT (V u) noexcept
        {
            u = hold (u, 1e6);
            const V q = u * V::all (0.15915494309189535);
            const V r0 = q - floorOf (q + V::all (0.5));   // turns, -0.5..0.5
            const V r = whenAbove (r0, V::all (0.25), V::all (0.5) - r0, whenAbove (V::all (-0.25), r0, V::all (-0.5) - r0, r0));
            const V v = r * V::all (6.283185307179586), v2 = v * v;
            return v * (V::all (1.0) + v2 * (V::all (-0.16666666666666666) + v2 * (V::all (0.008333333333333333) + v2 * (V::all (-0.0001984126984126984)
                + v2 * (V::all (0.0000027557319223985893) + v2 * V::all (-2.505210838544172e-8))))));
        }

        /** JS hardMean: the mean of the hard clip over the straight line from a to b, right for any a and b. */
        template <class V>
        SL_DRIVE_INLINE V hardMean (V a, V b) noexcept
        {
            const V one = V::all (1.0), minusOne = V::all (-1.0), d = a - b;
            const V ma = hold (a, 1.0), mb = hold (b, 1.0);
            const V up = most (a, one) - most (b, one), dn = least (a, minusOne) - least (b, minusOne);
            const V mean = ((up - dn) + (ma - mb) * (ma + mb) * V::all (0.5)) / whenZero (d, one, d);
            return whenZero (d, ma, mean);
        }

        /** JS curveDb */
        double curveDb (int ch, double d) noexcept
        {
            return ch == kDriveFold ? (d <= kFoldKneeDb ? d * kSlope[kDriveFold] : kFoldKneeDb * kSlope[kDriveFold] + (d - kFoldKneeDb) * kFoldSlope2)
                                    : d * kSlope[ch];
        }

        /** One all-pass section: y = c (x - y1) + x1; s = x1 (l, r), y1 (l, r). */
        template <class V>
        SL_DRIVE_INLINE V section (double c, double* s, V x) noexcept
        {
            const V y = V::all (c) * (x - V::load (s + 2)) + V::load (s);
            x.store (s);
            y.store (s + 2);
            return y;
        }

        /** JS up2 with the outer filter: one in, two out. The branches do not touch each other, so each runs by itself. */
        template <class V>
        SL_DRIVE_INLINE void upOuter (double (*st)[4], V x, V& e0, V& e1) noexcept
        {
            e0 = section (kHbOuter[6], st[6], section (kHbOuter[4], st[4], section (kHbOuter[2], st[2], section (kHbOuter[0], st[0], x))));
            e1 = section (kHbOuter[7], st[7], section (kHbOuter[5], st[5], section (kHbOuter[3], st[3], section (kHbOuter[1], st[1], x))));
        }
        /** JS down2 with the outer filter: two in, one out. */
        template <class V>
        SL_DRIVE_INLINE V downOuter (double (*st)[4], V x0, V x1) noexcept
        {
            const V a = section (kHbOuter[6], st[6], section (kHbOuter[4], st[4], section (kHbOuter[2], st[2], section (kHbOuter[0], st[0], x1))));
            const V b = section (kHbOuter[7], st[7], section (kHbOuter[5], st[5], section (kHbOuter[3], st[3], section (kHbOuter[1], st[1], x0))));
            return V::all (0.5) * (a + b);
        }
        template <class V>
        SL_DRIVE_INLINE void upInner (double (*st)[4], V x, V& e0, V& e1) noexcept
        {
            e0 = section (kHbInner[2], st[2], section (kHbInner[0], st[0], x));
            e1 = section (kHbInner[1], st[1], x);
        }
        template <class V>
        SL_DRIVE_INLINE V downInner (double (*st)[4], V x0, V x1) noexcept
        {
            const V a = section (kHbInner[2], st[2], section (kHbInner[0], st[0], x1));
            const V b = section (kHbInner[1], st[1], x0);
            return V::all (0.5) * (a + b);
        }

        /** JS shape: one sample of Character Ch at the oversampled rate, with the curve's state in locals while a run lasts. */
        template <class V, int Ch, int Os>
        struct Shaper
        {
            V gi0, cx0, cw0, ce0, co0, dGi, dCx, dCw, dCe, dCo;                  // the tick's numbers on a straight line
            V dcMin, slowC, eb0, eb1, ea1, eb0i;
            V x1, x2, x3, v1, s1, px, py, qx, qy, mean, c, slow;

            explicit SL_DRIVE_INLINE Shaper (const DriveStage::Core& core) noexcept
            {
                const DriveCoefs &a = core.c0, &b = core.c1;
                const double k = 1.0 / (kCtrl * Os);
                gi0 = V::all (a.gi);
                cx0 = V::all (a.cx);
                cw0 = V::all (a.cw);
                ce0 = V::all (a.ce);
                co0 = V::all (a.co);
                dGi = V::all ((b.gi - a.gi) * k);
                dCx = V::all ((b.cx - a.cx) * k);
                dCw = V::all ((b.cw - a.cw) * k);
                dCe = V::all ((b.ce - a.ce) * k);
                dCo = V::all ((b.co - a.co) * k);
                dcMin = V::all (core.dcMin);
                slowC = V::all (core.slowC);
                eb0 = V::all (core.eb0);
                eb1 = V::all (core.eb1);
                ea1 = V::all (core.ea1);
                eb0i = V::all (core.eb0i);
                const DriveStage::Path& p = core.path;
                x1 = V::load (p.x1);
                x2 = V::load (p.x2);
                x3 = V::load (p.x3);
                v1 = V::load (p.v1);
                s1 = V::load (p.s1);
                px = V::load (p.px);
                py = V::load (p.py);
                qx = V::load (p.qx);
                qy = V::load (p.qy);
                mean = V::load (p.mean);
                c = V::load (p.c);
                slow = V::load (p.slow);
            }

            SL_DRIVE_INLINE void save (DriveStage::Path& p) const noexcept
            {
                x1.store (p.x1);
                x2.store (p.x2);
                x3.store (p.x3);
                v1.store (p.v1);
                s1.store (p.s1);
                px.store (p.px);
                py.store (p.py);
                qx.store (p.qx);
                qy.store (p.qy);
                mean.store (p.mean);
                c.store (p.c);
                slow.store (p.slow);
            }

            /** The even part's mean follows e: quickly at first, then at 20 Hz. */
            SL_DRIVE_INLINE void follow (V e) noexcept
            {
                mean = mean + c * (e - mean);
                c = c * (V::all (1.0) - c);
                c = most (dcMin, c);
            }

            /** x at place i (1 .. 32 Os) of the tick */
            SL_DRIVE_INLINE V next (V x, V i) noexcept
            {
                const V gi = gi0 + dGi * i, cx = cx0 + dCx * i;
                if constexpr (Ch == kDriveHarmonic)
                {
                    const V ce = ce0 + dCe * i, co = co0 + dCo * i;
                    const V m = hold (x * gi, 1.5);
                    const V b = m - V::all (0.14814814814814814) * m * m * m, b2 = b * b;     // bends smoothly to +-1 at +-1.5
                    const V e = b2 * (V::all (6.0) - V::all (4.0) * b2);                      // T2 - T4/2 plus their constants
                    const V o = b * (V::all (5.5) + b2 * (V::all (-14.0) + V::all (8.0) * b2));   // T5/2 - T3
                    follow (e);
                    slow = slow + slowC * (o - slow);
                    return x * cx + (e - mean) * ce + (o - slow) * co;
                }
                else if constexpr (Ch == kDriveFold)
                {
                    const V cw = cw0 + dCw * i, w = sinT (x * gi);
                    slow = slow + slowC * (w - slow);
                    return x * cx + (w - slow) * cw;
                }
                else
                {
                    const V cw = cw0 + dCw * i;
                    V xd = x, vin = x;
                    if constexpr (Os > 1)   // the dry signal half a sample between x1 and x2
                    {
                        xd = V::all (0.5625) * (x1 + x2) - V::all (0.0625) * (x + x3);
                        vin = x1;
                        x3 = x2;
                        x2 = x1;
                        x1 = x;
                    }
                    if constexpr (Ch == kDriveTape)
                    {
                        const V y = eb0 * vin + eb1 * px - ea1 * py;
                        px = vin;
                        py = y;
                        vin = y;
                    }
                    const V v = vin * gi;
                    V w;
                    if constexpr (Ch == kDriveHard)
                    {
                        if constexpr (Os > 1)
                            w = hardMean (v, v1);
                        else
                            w = hold (v, 1.0);
                        v1 = v;
                    }
                    else
                    {
                        const V s = root (V::all (1.0) + v * v);
                        if constexpr (Os > 1)
                            w = (v + v1) / (s + s1);   // the exact mean of v / sqrt (1 + v^2) from v1 to v
                        else
                            w = v / s;
                        v1 = v;
                        s1 = s;
                    }
                    if constexpr (Ch == kDriveTape)
                    {
                        const V e = w * w;
                        follow (e);
                        w = w + V::all (kTapeEven) * (e - mean);
                        const V y = (w + ea1 * qx - eb1 * qy) * eb0i;   // the emphasis undone
                        qx = w;
                        qy = y;
                        w = y;
                    }
                    slow = slow + slowC * (w - slow);
                    return xd * cx + (w - slow) * cw;
                }
            }
        };

        /** JS Core.run for both channels: samples ph .. ph + n of the tick, in -> out (which may be the same). */
        template <class V, int Ch, int Os>
        void runPath (DriveStage::Core& core, const double* inL, const double* inR, double* outL, double* outR, int n, int ph) noexcept
        {
            DriveStage::Path& p = core.path;
            Shaper<V, Ch, Os> f (core);
            const V one = V::all (1.0);
            for (int j = 0; j < n; ++j)
            {
                const V x = V::make (inL[j], inR[j]);
                const V i = V::all (static_cast<double> ((ph + j) * Os + 1));
                V y;
                if constexpr (Os == 1)
                    y = f.next (x, i);
                else if constexpr (Os == 2)
                {
                    V e0, e1;
                    upOuter (p.u1, x, e0, e1);
                    const V y0 = f.next (e0, i);
                    const V y1 = f.next (e1, i + one);
                    y = downOuter (p.d1, y0, y1);
                }
                else
                {
                    const V i1 = i + one, i2 = i1 + one, i3 = i2 + one;
                    V e0, e1, g0, g1;
                    upOuter (p.u1, x, e0, e1);
                    upInner (p.u2, e0, g0, g1);
                    const V y0 = f.next (g0, i);
                    const V y1 = f.next (g1, i1);
                    const V z0 = downInner (p.d2, y0, y1);
                    upInner (p.u2, e1, g0, g1);
                    const V y2 = f.next (g0, i2);
                    const V y3 = f.next (g1, i3);
                    const V z1 = downInner (p.d2, y2, y3);
                    y = downOuter (p.d1, z0, z1);
                }
                y.split (outL[j], outR[j]);
            }
            f.save (p);
        }

        template <class V, int Ch>
        void runQuality (DriveStage::Core& core, const double* inL, const double* inR, double* outL, double* outR, int n, int ph) noexcept
        {
            if (core.quality == kDrive4x)
                runPath<V, Ch, 4> (core, inL, inR, outL, outR, n, ph);
            else if (core.quality == kDrive2x)
                runPath<V, Ch, 2> (core, inL, inR, outL, outR, n, ph);
            else
                runPath<V, Ch, 1> (core, inL, inR, outL, outR, n, ph);
        }

        template <class V>
        void runCharacter (DriveStage::Core& core, const double* inL, const double* inR, double* outL, double* outR, int n, int ph) noexcept
        {
            switch (core.character)
            {
                case kDriveTape:     runQuality<V, kDriveTape> (core, inL, inR, outL, outR, n, ph); break;
                case kDriveHarmonic: runQuality<V, kDriveHarmonic> (core, inL, inR, outL, outR, n, ph); break;
                case kDriveHard:     runQuality<V, kDriveHard> (core, inL, inR, outL, outR, n, ph); break;
                case kDriveFold:     runQuality<V, kDriveFold> (core, inL, inR, outL, outR, n, ph); break;
                default:             runQuality<V, kDriveSoft> (core, inL, inR, outL, outR, n, ph); break;
            }
        }

        /** JS num (v, a, b, d): v held to a .. b, d for NaN */
        double held (double v, double a, double b, double d) noexcept { return v >= a && v <= b ? v : v < a ? a : v > b ? b : d; }

        /** JS towards */
        double towards (double v, double to, double step) noexcept { return to > v + step ? v + step : to < v - step ? v - step : to; }

        bool moved (const DriveTracked& a, const DriveTracked& b) noexcept
        {
            return a.d != b.d || a.ref != b.ref || a.mix != b.mix || a.harm != b.harm || a.autoGain != b.autoGain;
        }
    }

    double drivePow2 (double x) noexcept
    {
        const double i = std::floor (x + 0.5), f = x - i;
        double s = kP2[11];
        for (int k = 10; k >= 0; --k)
            s = s * f + kP2[k];
        return std::ldexp (s, static_cast<int> (i));
    }

    double driveDbGain (double db) noexcept { return drivePow2 (db * 0.16609640474436813); }

    double driveSin (double u) noexcept { return sinT (Pair::all (u)).l; }

    double driveHardMean (double a, double b) noexcept { return hardMean (Pair::all (a), Pair::all (b)).l; }

    DriveCoefs driveCoefs (int ch, const DriveTracked& t) noexcept
    {
        DriveCoefs out;
        const double s = t.d >= kFadeInDb ? 1 : t.d / kFadeInDb;
        const double p = s * s * (3 - 2 * s) * t.mix;   // how much of the sound goes through the curve
        const double ref = t.ref;
        if (ch == kDriveHarmonic)
        {
            const double a = 0.125 * drivePow2 (t.d * 0.1);   // the amount: doubles every 10 dB
            const double we = std::sqrt (1 - t.harm), wo = std::sqrt (t.harm);
            const double q2 = 1 + kHarmRef2 * (2 * a * wo * kHCo + a * a * (we * we * kHVe + wo * wo * kHVo));   // (wet RMS / dry RMS) squared
            const double q = std::sqrt (q2), rho = (1 + kHarmRef2 * a * wo * kHCo) / q;
            const double gOff = 1 / (1 + 0.25 * a), g = gOff + t.autoGain * (1 / q - gOff);
            const double nOn = 1 / std::sqrt ((1 - p) * (1 - p) + p * p + 2 * p * (1 - p) * rho);
            const double N = 1 + t.autoGain * (nOn - 1);
            const double r = ref * kHarmRef;   // a sine at the level reference has peak 1
            out.gi = 1 / r;
            out.cx = N * ((1 - p) + p * g);
            out.cw = 0;
            out.ce = N * p * g * a * we * r;
            out.co = N * p * g * a * wo * r;
            return out;
        }
        const double x = t.d * (1.0 / kAgStep);
        const int i = x >= kAgLast ? kAgLast - 1 : static_cast<int> (std::floor (x));
        const double f = x - i;
        const double *tq = kAgQ[ch], *tr = kAgRho[ch];
        const double q = tq[i] + (tq[i + 1] - tq[i]) * f, rho = tr[i] + (tr[i + 1] - tr[i]) * f;
        const double gOff = 1 / kK[ch], g = gOff + t.autoGain * (1 / q - gOff);
        const double nOn = 1 / std::sqrt ((1 - p) * (1 - p) + p * p + 2 * p * (1 - p) * rho);
        const double N = 1 + t.autoGain * (nOn - 1);
        out.gi = kK[ch] * driveDbGain (curveDb (ch, t.d)) / ref;
        out.cx = N * (1 - p);
        out.cw = N * p * g * ref;
        out.ce = 0;
        out.co = 0;
        return out;
    }

    // ---- the level reference ----

    double DriveLevels::at (const std::vector<double>& sum, double x) const noexcept
    {
        const auto frameCount = static_cast<double> (n);
        x = x < 0 ? 0 : x > frameCount ? frameCount : x;
        const auto last = static_cast<std::int64_t> (sum.size()) - 1;
        const std::int64_t i = std::min (static_cast<std::int64_t> (x / static_cast<double> (kStep)), last - 1);
        const std::int64_t a = i * kStep, b = std::min (a + kStep, n);
        const double lo = sum[static_cast<std::size_t> (i)], hi = sum[static_cast<std::size_t> (i + 1)];
        return lo + (hi - lo) * ((x - static_cast<double> (a)) / static_cast<double> (b - a));
    }

    double DriveLevels::ref (double rs, double len) const noexcept
    {
        const double end = rs + len;
        if (sq.size() < 2 || std::isnan (rs) || std::isnan (end))
            return 0;
        const double e = at (sq, end) - at (sq, rs), a = at (ab, end) - at (ab, rs);
        return a > kLevelSilent ? e / (kGauss * a) : 0;   // 0: the stage puts its floor in
    }

    // ---- one path ----

    void DriveStage::Path::reset (int ch) noexcept
    {
        const auto clear = [ch] (double (*s)[4], int count) noexcept
        {
            for (int i = 0; i < count; ++i)
                s[i][ch] = s[i][ch + 2] = 0;
        };
        clear (u1, kOuter);
        clear (u2, kInner);
        clear (d1, kOuter);
        clear (d2, kInner);
        x1[ch] = x2[ch] = x3[ch] = 0;
        v1[ch] = 0;
        s1[ch] = 1;
        px[ch] = py[ch] = qx[ch] = qy[ch] = 0;
        mean[ch] = 0;
        c[ch] = 0.5;   // the mean follows fast at first
        slow[ch] = 0;
        fresh[ch] = true;
    }

    bool DriveStage::Path::ok (int ch) const noexcept
    {
        double s = x1[ch] + v1[ch] + py[ch] + qy[ch] + mean[ch] + slow[ch];
        const auto add = [&s, ch] (const double (*a)[4], int count) noexcept
        {
            for (int i = 0; i < count; ++i)
            {
                s += a[i][ch];
                s += a[i][ch + 2];
            }
        };
        add (u1, kOuter);
        add (u2, kInner);
        add (d1, kOuter);
        add (d2, kInner);
        return s > -1e12 && s < 1e12;   // false for NaN too
    }

    // ---- one Character at one Quality ----

    void DriveStage::Core::begin (double sampleRate, int ch, int q) noexcept
    {
        character = ch;
        quality = q;
        path.reset (0);
        path.reset (1);
        const double fs = sampleRate * (q == kDrive4x ? 4 : q == kDrive2x ? 2 : 1);
        dcMin = 2 * kPi * kDcHz / fs;
        slowC = 2 * kPi * kSlowHz / fs;
        const double w1 = kPi * kTapeF1 / fs, w2 = kPi * kTapeF2 / fs;   // bilinear, no pre-warp: tan is not needed
        const double g = w2 / (w1 * (1 + w2));
        eb0 = g * (1 + w1);
        eb1 = g * (w1 - 1);
        ea1 = (w2 - 1) / (1 + w2);
        eb0i = 1 / eb0;
    }

    /** JS prime: a new path starts as if its first input had been held for ever, so a note that starts at a peak of its wave
        does not ring or fold on the way up. */
    void DriveStage::Core::prime (int ch, double x) noexcept
    {
        Path& p = path;
        p.fresh[ch] = false;
        p.x1[ch] = p.x2[ch] = p.x3[ch] = p.px[ch] = p.py[ch] = x;
        const double v = x * c0.gi;
        double y = x * c0.cx;
        if (character == kDriveHarmonic)
        {
            const double m = v < -1.5 ? -1.5 : v > 1.5 ? 1.5 : v;
            const double b = m - 0.14814814814814814 * m * m * m, b2 = b * b;
            p.mean[ch] = b2 * (6 - 4 * b2);
            y += b * (5.5 + b2 * (-14 + 8 * b2)) * c0.co;
        }
        else if (character == kDriveFold)
            y += driveSin (v) * c0.cw;
        else
        {
            p.v1[ch] = v;
            p.s1[ch] = std::sqrt (1 + v * v);
            const double w = character == kDriveHard ? (v < -1 ? -1 : v > 1 ? 1 : v) : v / p.s1[ch];
            p.mean[ch] = w * w;   // Tape's even part starts at 0
            p.qx[ch] = p.qy[ch] = w;
            y += w * c0.cw;
        }
        const auto fill = [ch] (double (*s)[4], int count, double value) noexcept
        {
            for (int i = 0; i < count; ++i)
                s[i][ch] = s[i][ch + 2] = value;
        };
        fill (p.u1, kOuter, x);
        fill (p.u2, kInner, x);
        fill (p.d1, kOuter, y);
        fill (p.d2, kInner, y);
    }

    void DriveStage::Core::run (const double* inL, const double* inR, double* outL, double* outR, int n, int ph, bool scalar) noexcept
    {
        if (n <= 0)
            return;
        if (path.fresh[0])
            prime (0, inL[0]);
        if (path.fresh[1])
            prime (1, inR[0]);
       #if SL_DRIVE_SSE2
        if (! scalar)
        {
            runCharacter<Quad> (*this, inL, inR, outL, outR, n, ph);
            return;
        }
       #else
        (void) scalar;
       #endif
        runCharacter<Pair> (*this, inL, inR, outL, outR, n, ph);
    }

    // ---- the stage ----

    void DriveStage::prepare (double sampleRate) noexcept
    {
        sr = sampleRate;
        stepDb = kSlewDbPerS * kCtrl / sr;
        stepRef = driveDbGain (stepDb);
        stepUnit = kCtrl / (sr * kDriveSlewSeconds);
        fadeLen = static_cast<int> (std::max (1.0, std::floor (kFadeSeconds * sr / kCtrl + 0.5))) * kCtrl;
        idleTicks = static_cast<int> (std::max (1.0, std::floor (kIdleSeconds * sr / kCtrl + 0.5)));
        reset();
    }

    void DriveStage::reset() noexcept
    {
        first = true;
        running = false;
        stale = false;
        cur = 0;
        fadeLeft = 0;
        kind = Fade::none;
        idle = 0;
        t = DriveTracked();
        t0 = DriveTracked();
    }

    void DriveStage::startOn (int ch, int q, const DriveTracked& at) noexcept
    {
        t = at;
        running = true;
        cur = 0;
        idle = 0;
        cores[0].begin (sr, ch, q);
    }

    void DriveStage::beginTick (const DriveTick& tick) noexcept
    {
        double d1 = held (tick.db, 0, kDriveMaxDb, 0);
        DriveTracked to;
        to.ref = held (tick.ref, kDriveRefFloor, 1e6, kDriveRefFloor);
        to.mix = held (tick.mix, 0, 1, 1);
        to.harm = held (tick.harmonics, 0, 1, 0.5);
        to.autoGain = tick.autoGain ? 1 : 0;
        const int ch = std::clamp (tick.character, 0, kNumDriveCharacters - 1), q = std::clamp (tick.quality, 0, kNumDriveQualities - 1);
        if (fadeLeft == 0 && kind != Fade::none)   // a crossfade has ended since the last tick
        {
            if (kind == Fade::toDry)
                running = false;   // from here on the plain sound again
            kind = Fade::none;
        }
        bool start = false;
        if (first)
        {
            first = false;
            if (d1 > 0 || tick.armed)   // no crossfade: at once
            {
                to.d = d1;
                startOn (ch, q, to);
                start = true;
            }
        }
        else if (! running)
        {
            if (d1 > 0 || tick.armed)   // drive starts inside the note: fade over from the plain sound
            {
                to.d = 0;
                startOn (ch, q, to);
                start = true;
                fadeLeft = fadeLen;
                kind = Fade::fromDry;
            }
        }
        else
        {
            idle = t.d == 0 && d1 == 0 && ! tick.armed ? idle + 1 : 0;
            if (kind == Fade::none)   // one crossfade at a time: anything newer waits for its end
            {
                const Core& c = cores[static_cast<std::size_t> (cur)];
                if (idle > idleTicks)
                {
                    fadeLeft = fadeLen;
                    kind = Fade::toDry;
                }
                else if (c.character != ch || c.quality != q)   // the other core starts empty and fades in
                {
                    cur ^= 1;
                    cores[static_cast<std::size_t> (cur)].begin (sr, ch, q);
                    start = true;
                    fadeLeft = fadeLen;
                    kind = Fade::core;
                }
            }
        }
        if (! running)
            return;
        if (kind == Fade::toDry)
            d1 = 0;   // on its way out: a drive that comes back starts anew after it
        Core& c = cores[static_cast<std::size_t> (cur)];
        Core* const old = kind == Fade::core ? &cores[static_cast<std::size_t> (cur ^ 1)] : nullptr;
        if (start)
            c.c1 = driveCoefs (c.character, t);
        c.c0 = c.c1;
        if (old != nullptr)
            old->c0 = old->c1;
        t0 = t;
        t.d = towards (t.d, d1, stepDb);
        t.ref = to.ref > t.ref * stepRef ? t.ref * stepRef : to.ref < t.ref / stepRef ? t.ref / stepRef : to.ref;
        t.mix = towards (t.mix, to.mix, stepUnit);
        t.harm = towards (t.harm, to.harm, stepUnit);
        t.autoGain = towards (t.autoGain, to.autoGain, stepUnit);
        if (stale || moved (t, t0))   // else c1 already holds these very numbers
        {
            c.c1 = driveCoefs (c.character, t);
            if (old != nullptr)
                old->c1 = driveCoefs (old->character, t);
            stale = false;
        }
    }

    void DriveStage::retake (int ph) noexcept
    {
        if (! running || ! (ph > 0 && ph < kCtrl))
            return;
        const double w = static_cast<double> (ph) / kCtrl;
        const auto to = [w] (double a, double& b) noexcept { b = a + (b - a) * w; };
        to (t0.d, t.d);
        to (t0.ref, t.ref);
        to (t0.mix, t.mix);
        to (t0.harm, t.harm);
        to (t0.autoGain, t.autoGain);
        for (int k = 0; k < 2; ++k)
        {
            if (k != cur && kind != Fade::core)
                continue;
            Core& c = cores[static_cast<std::size_t> (k)];
            to (c.c0.gi, c.c1.gi);
            to (c.c0.cx, c.c1.cx);
            to (c.c0.cw, c.c1.cw);
            to (c.c0.ce, c.c1.ce);
            to (c.c0.co, c.c1.co);
        }
        stale = true;
    }

    int DriveStage::process (double* bufL, double* bufR, int n, int ph) noexcept
    {
        n = std::min (n, kCtrl - ph);
        if (! on() || n <= 0)
            return 0;   // the plain sound: nothing is touched
        Core& c = cores[static_cast<std::size_t> (cur)];
        double* const buf[2] = { bufL, bufR };
        if (fadeLeft > 0)
        {
            double newL[kCtrl], newR[kCtrl], oldL[kCtrl], oldR[kCtrl];
            const double* was[2] = { bufL, bufR };   // the plain sound, or the other core's
            const double* const is[2] = { newL, newR };
            if (kind == Fade::core)
            {
                cores[static_cast<std::size_t> (cur ^ 1)].run (bufL, bufR, oldL, oldR, n, ph, scalarOnly);
                was[0] = oldL;
                was[1] = oldR;
            }
            c.run (bufL, bufR, newL, newR, n, ph, scalarOnly);
            const int at = fadeLen - fadeLeft;
            for (int side = 0; side < 2; ++side)
            {
                const double* const from = kind == Fade::toDry ? is[side] : was[side];
                const double* const to = kind == Fade::toDry ? was[side] : is[side];
                for (int j = 0; j < n; ++j)
                {
                    const int w = at + j + 1;
                    const double a = from[j], b = to[j];
                    buf[side][j] = w >= fadeLen ? b : a + (b - a) * (static_cast<double> (w) / fadeLen);
                }
            }
            fadeLeft = fadeLeft > n ? fadeLeft - n : 0;
        }
        else
            c.run (bufL, bufR, bufL, bufR, n, ph, scalarOnly);

        int broken = 0;
        for (int side = 0; side < 2; ++side)   // as Biquad::run: a broken sample or state never spreads
        {
            bool bad = ! c.path.ok (side);
            for (int j = 0; j < n; ++j)
                if (! (buf[side][j] > -1e9 && buf[side][j] < 1e9))
                {
                    buf[side][j] = 0;
                    bad = true;
                }
            if (bad)
            {
                c.path.reset (side);
                ++broken;
            }
        }
        return broken;
    }
}
