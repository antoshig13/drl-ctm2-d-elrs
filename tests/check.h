/* The smallest possible test framework: a failed CHECK ends the program. */
#ifndef TESTS_CHECK_H
#define TESTS_CHECK_H

#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition)                                                        \
    do                                                                          \
    {                                                                           \
        if (!(condition))                                                       \
        {                                                                       \
            fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);       \
            exit(1);                                                            \
        }                                                                       \
    } while (0)

#define CHECK_EQUAL(expected, actual)                                                              \
    do                                                                                             \
    {                                                                                              \
        const long long expected_value = (long long)(expected);                                    \
        const long long actual_value = (long long)(actual);                                        \
        if (expected_value != actual_value)                                                        \
        {                                                                                          \
            fprintf(stderr, "FAILED %s:%d: %s is %lld, expected %lld\n", __FILE__, __LINE__, #actual,       \
                   actual_value, expected_value);                                                  \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

#define RUN(test)              \
    do                         \
    {                          \
        test();                \
        printf("ok " #test "\n"); \
        fflush(stdout);        \
    } while (0)

#endif
