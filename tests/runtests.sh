#!/bin/bash
#
# This script is used to run the dice expression tests.
#
#   1. Compile the test program with the necessary source files and libraries.
#   2. Execute the compiled test program.
#   3. Clean up by removing the compiled test program.
#
# The last line should be "all good". 
#
# -DDICE_HOST_TEST swaps the Pico RNG for a deterministic
# xorshift generator, so never define it in a firmware build.
#

gcc -DDICE_HOST_TEST -I.. -I../external/tinyexpr \
    -I../external/tiny-regex-c test.c \
    ../dice_expr.c \
    ../external/tiny-regex-c/re.c \
    ../external/tinyexpr/tinyexpr.c \
    -lm -o dtest
./dtest
rm dtest
