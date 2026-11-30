#include <unity.h>

#include "ReconnectBackoff.h"

namespace {

void test_step_sleeps_the_current_delay_then_doubles()
{
  const reconnect_backoff::Step step = reconnect_backoff::step(500, 30000);

  TEST_ASSERT_EQUAL_UINT32(500, step.delayMs);
  TEST_ASSERT_EQUAL_UINT32(1000, step.nextMs);
}

void test_step_caps_the_stored_delay_at_max()
{
  const reconnect_backoff::Step step = reconnect_backoff::step(20000, 30000);

  TEST_ASSERT_EQUAL_UINT32(20000, step.delayMs);
  TEST_ASSERT_EQUAL_UINT32(30000, step.nextMs);
}

void test_step_stays_at_max_when_already_there()
{
  const reconnect_backoff::Step step = reconnect_backoff::step(30000, 30000);

  TEST_ASSERT_EQUAL_UINT32(30000, step.delayMs);
  TEST_ASSERT_EQUAL_UINT32(30000, step.nextMs);
}

void test_reset_stores_the_minimum()
{
  TEST_ASSERT_EQUAL_UINT32(500, reconnect_backoff::reset(500));
}

} // namespace

int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_step_sleeps_the_current_delay_then_doubles);
  RUN_TEST(test_step_caps_the_stored_delay_at_max);
  RUN_TEST(test_step_stays_at_max_when_already_there);
  RUN_TEST(test_reset_stores_the_minimum);
  return UNITY_END();
}
