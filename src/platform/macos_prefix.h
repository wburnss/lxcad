// Included first in every macOS translation unit. Recent Apple clang no longer
// declares __yield implicitly, which Qt's qyieldcpu.h calls on arm64.
#if defined(__aarch64__) || defined(__arm64__)
#include <arm_acle.h>
#endif
