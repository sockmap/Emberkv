#ifndef EKV_TEST_HARNESS_H
#define EKV_TEST_HARNESS_H

#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition)                                                          \
    do {                                                                          \
        if (!(condition)) {                                                       \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            fflush(stderr);                                                       \
            exit(1);                                                              \
        }                                                                         \
    } while (0)

#define CHECK_STATUS(expression, expected)                                        \
    do {                                                                          \
        int actual_status = (int)(expression);                                    \
        if (actual_status != (int)(expected)) {                                   \
            fprintf(stderr, "%s:%d: %s returned %d, expected %d\n", __FILE__, __LINE__, \
                    #expression, actual_status, (int)(expected));                 \
            fflush(stderr);                                                       \
            exit(1);                                                              \
        }                                                                         \
    } while (0)

#define RUN(test)                                                                 \
    do {                                                                          \
        test();                                                                   \
        printf("ok %s\n", #test);                                                 \
        fflush(stdout);                                                           \
    } while (0)

#endif
