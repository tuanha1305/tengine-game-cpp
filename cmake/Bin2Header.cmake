# cmake -DIN=<bin> -DOUT=<header> -DNAME=<symbol> -P Bin2Header.cmake
file(READ "${IN}" hex HEX)
string(LENGTH "${hex}" hexlen)
math(EXPR size "${hexlen} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," body "${hex}")
# xuong dong moi 16 byte cho de doc/diff
string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],){16})" "\\1\n    " body "${body}")
file(WRITE "${OUT}" "// Sinh tu dong boi cmake/Bin2Header.cmake - KHONG SUA TAY.\n#pragma once\n// NOLINTBEGIN\nstatic const unsigned char ${NAME}[${size}] = {\n    ${body}\n};\nstatic const unsigned int ${NAME}_size = ${size};\n// NOLINTEND\n")
