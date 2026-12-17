// DirectSound uses the i386 compiler's x87 helper ABI. Keep nxdk's C runtime
// and startup, adapting the operands to its cdecl math functions here.
#include <cstdint>
#include <cstring>

asm(".text\n"
    ".globl __CIpow\n"
    "__CIpow:\n"
    "subl $16, %esp\n"
    "fstpl 8(%esp)\n"
    "fstpl (%esp)\n"
    "call _pow\n"
    "addl $16, %esp\n"
    "ret\n"
    ".globl __CIsinh\n"
    "__CIsinh:\n"
    "subl $8, %esp\n"
    "fstpl (%esp)\n"
    "call _sinh\n"
    "addl $8, %esp\n"
    "ret\n"
    ".globl __ftol2\n"
    "__ftol2:\n"
    "subl $12, %esp\n"
    "fnstcw 8(%esp)\n"
    "movzwl 8(%esp), %eax\n"
    "orl $0xc00, %eax\n"
    "movw %ax, 10(%esp)\n"
    "fldcw 10(%esp)\n"
    "fistpll (%esp)\n"
    "fldcw 8(%esp)\n"
    "popl %eax\n"
    "popl %edx\n"
    "addl $4, %esp\n"
    "ret\n");

extern "C" int _fpclass(double value)
{
    uint64_t bits;
    std::memcpy(&bits,&value,sizeof bits);
    const bool negative=bits>>63;
    const unsigned exponent=(bits>>52)&2047;
    const auto fraction=bits&((1ull<<52)-1);
    if (exponent==2047) {
        if (fraction) return fraction>>51 ? 2 : 1;
        return negative ? 4 : 512;
    }
    if (exponent) return negative ? 8 : 256;
    if (fraction) return negative ? 16 : 128;
    return negative ? 32 : 64;
}
