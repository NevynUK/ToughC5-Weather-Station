//
//  Counting checks for the host tests.
//
#pragma once

#include <cmath>
#include <cstdio>

inline int Failures = 0;
inline int Checks = 0;

inline void Check(bool passed, const char *what, double got = 0.0, double wanted = 0.0)
{
    Checks++;
    if (!passed)
    {
        Failures++;
        std::printf("FAIL: %s (got %g, wanted %g)\n", what, got, wanted);
    }
}

inline void Near(double got, double wanted, double tolerance, const char *what)
{
    Check(std::fabs(got - wanted) <= tolerance, what, got, wanted);
}

//
//  Report the totals and return the exit code.
//
inline int TestResult()
{
    std::printf("%d checks, %d failed\n", Checks, Failures);
    return (Failures == 0) ? 0 : 1;
}
