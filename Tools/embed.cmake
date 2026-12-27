# Turns a text file into a C++ header. Raw string literals have a length limit
# on some compilers, so it is written as several that the compiler joins.
file(READ "${IN}" text)
string(LENGTH "${text}" length)
set(out "#pragma once\n\nstatic const char webPage[] =\n")
set(at 0)
while(at LESS length)
    string(SUBSTRING "${text}" ${at} 8000 part)
    string(APPEND out "R\"~~~(${part})~~~\"\n")
    math(EXPR at "${at} + 8000")
endwhile()
file(WRITE "${OUT}" "${out};\n")
