
#!/bin/bash

gcc -DDICE_HOST_TEST -I.. -I../external/tinyexpr \
    -I../external/tiny-regex-c test.c \
    ../dice_expr.c ../detail.c \
    ../external/tiny-regex-c/re.c \
    ../external/tinyexpr/tinyexpr.c \
    -lm -o dtest
./dtest
