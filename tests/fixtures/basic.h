#pragma once

struct so2a_pair {
    double x;
    long y;
};

int add(int a, int b);
long many(long a, long b, long c, long d, long e, long f, long g, long h);
double weighted(double a, double b, double c);
struct so2a_pair transform_pair(struct so2a_pair value, double scale);
int sum_variadic(int count, ...);
int call_callback(int value, int (*callback)(int));
int constructor_value(void);
