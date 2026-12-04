// The numeric comparison is the original SoC render-state value.
#if NATIVE_ALPHA_FUNCTION == 1
#define NATIVE_ALPHA_COMPARE(a,r) false
#elif NATIVE_ALPHA_FUNCTION == 2
#define NATIVE_ALPHA_COMPARE(a,r) a<r
#elif NATIVE_ALPHA_FUNCTION == 3
#define NATIVE_ALPHA_COMPARE(a,r) a==r
#elif NATIVE_ALPHA_FUNCTION == 4
#define NATIVE_ALPHA_COMPARE(a,r) a<=r
#elif NATIVE_ALPHA_FUNCTION == 5
#define NATIVE_ALPHA_COMPARE(a,r) a>r
#elif NATIVE_ALPHA_FUNCTION == 6
#define NATIVE_ALPHA_COMPARE(a,r) a!=r
#elif NATIVE_ALPHA_FUNCTION == 7
#define NATIVE_ALPHA_COMPARE(a,r) a>=r
#elif NATIVE_ALPHA_FUNCTION == 8
#define NATIVE_ALPHA_COMPARE(a,r) true
#endif
