/*
 * minitest — минимальный набор проверок для модульных тестов на ПК (вместо Unity,
 * чтобы не зависеть от загрузки сторонних файлов). Один заголовок, без зависимостей.
 *
 *   MT_TEST(name) { MT_ASSERT(cond); MT_ASSERT_EQ_INT(a, b); MT_ASSERT_NEAR(a, b, eps); }
 *   int main(void) { MT_RUN(name); return MT_REPORT(); }
 *
 * Код возврата MT_REPORT(): 0 — все проверки прошли, 1 — есть ошибки (для ctest).
 */
#ifndef MINITEST_H
#define MINITEST_H

#include <math.h>
#include <stdio.h>

static int mt_failures;
static int mt_checks;
static int mt_tests;
static int mt_cur_failed;

#define MT_TEST(name) static void name(void)

#define MT_FAIL_AT(msg_fmt, ...)                                                   \
  do {                                                                             \
    mt_failures++;                                                                 \
    mt_cur_failed = 1;                                                             \
    printf("  FAIL %s:%d: " msg_fmt "\n", __FILE__, __LINE__, __VA_ARGS__);        \
  } while (0)

#define MT_ASSERT(cond)                                                            \
  do {                                                                             \
    mt_checks++;                                                                   \
    if (!(cond)) MT_FAIL_AT("%s", #cond);                                          \
  } while (0)

#define MT_ASSERT_EQ_INT(exp, act)                                                 \
  do {                                                                             \
    long long mt_e = (long long)(exp), mt_a = (long long)(act);                    \
    mt_checks++;                                                                   \
    if (mt_e != mt_a) MT_FAIL_AT("%s == %s: expected %lld, got %lld",              \
                                 #exp, #act, mt_e, mt_a);                          \
  } while (0)

#define MT_ASSERT_NEAR(exp, act, eps)                                              \
  do {                                                                             \
    double mt_e = (double)(exp), mt_a = (double)(act);                             \
    mt_checks++;                                                                   \
    if (!(fabs(mt_e - mt_a) <= (double)(eps)))                                     \
      MT_FAIL_AT("%s ~ %s: expected %.10g, got %.10g (eps %g)",                    \
                 #exp, #act, mt_e, mt_a, (double)(eps));                           \
  } while (0)

#define MT_RUN(name)                                                               \
  do {                                                                             \
    mt_tests++;                                                                    \
    mt_cur_failed = 0;                                                             \
    name();                                                                        \
    printf("%s %s\n", mt_cur_failed ? "FAIL" : "ok  ", #name);                    \
  } while (0)

#define MT_REPORT()                                                                \
  (printf("%d tests, %d checks, %d failures\n", mt_tests, mt_checks, mt_failures), \
   mt_failures ? 1 : 0)

#endif /* MINITEST_H */
