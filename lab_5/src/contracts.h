#ifndef CONTRACTS_H
#define CONTRACTS_H

float SinIntegral(float A, float B, float e);
float E(int x);

typedef float (*SinIntegralFunc)(float, float, float);
typedef float (*EFunc)(int);

#endif
