// newlib donne à clang un isnan qui appelle une fonction.
#include <math.h>
#undef isnan
#define isnan(x) __builtin_isnan(x)
