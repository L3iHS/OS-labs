#include "contracts.h"

#include <float.h>
#include <math.h>

float SinIntegral(float A, float B, float e)
{
    if (!isfinite(A) || !isfinite(B) || !isfinite(e) || A > B || e <= 0.0f) {
        return NAN;
    }
    if (A < B && (double)B - e == B) {
        return NAN;
    }

    double sum = 0.0;
    for (double x = A; x < B;) {
        const double next = fmin(x + e, B);
        if (next == x) {
            return NAN;
        }
        sum += sin(x) * (next - x);
        x = next;
    }
    return fabs(sum) <= FLT_MAX ? (float)sum : NAN;
}

float E(int x)
{
    if (x <= 0) {
        return NAN;
    }
    return (float)pow(1.0 + 1.0 / x, x);
}
