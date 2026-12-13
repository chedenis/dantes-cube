# cmake -DINPUT=<file.spv> -DOUTPUT=<file.h> -DNAME=<identifier> -P DcEmbedSpirv.cmake
# Writes a header with the SPIR-V words as `inline constexpr std::uint32_t NAME[]`.
file(READ ${INPUT} hex HEX)
string(LENGTH "${hex}" len)
math(EXPR rem "${len} % 8")
if(NOT rem EQUAL 0)
    message(FATAL_ERROR "${INPUT} is not a whole number of 32-bit words")
endif()
# Bytes are little-endian: "aabbccdd" -> 0xddccbbaa.
string(REGEX REPLACE "([0-9a-f][0-9a-f])([0-9a-f][0-9a-f])([0-9a-f][0-9a-f])([0-9a-f][0-9a-f])"
       "0x\\4\\3\\2\\1u," words "${hex}")
string(REGEX REPLACE "((0x[0-9a-f]+u,){8})" "\\1\n    " words "${words}")
file(WRITE ${OUTPUT}
"// Generated from ${INPUT}. Do not edit.\n#pragma once\n#include <cstdint>\ninline constexpr std::uint32_t ${NAME}[] = {\n    ${words}\n};\n")
