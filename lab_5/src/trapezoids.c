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
    double left = sin(A);
    for (double x = A; x < B;) {
        const double next = fmin(x + e, B);
        if (next == x) {
            return NAN;
        }
        const double right = sin(next);
        sum += (left + right) * (next - x) / 2.0;
        left = right;
        x = next;
    }
    return fabs(sum) <= FLT_MAX ? (float)sum : NAN;
}

float E(int x)
{
    if (x <= 0) {
        return NAN;
    }

    double sum = 1.0;
    double term = 1.0;
    for (int n = 1; n <= x; ++n) {
        term /= n;
        const double next = sum + term;
        if (next == sum) {
            break;
        }
        sum = next;
    }
    return (float)sum;
}
