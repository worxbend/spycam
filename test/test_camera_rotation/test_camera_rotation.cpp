#include <unity.h>

#include "CameraRotation.h"

namespace {

void test_none_leaves_the_sensor_unflipped()
{
  const camera::Orientation orientation = camera::orientationFlags(camera::Rotation::None);

  TEST_ASSERT_EQUAL_INT(0, orientation.verticalFlip);
  TEST_ASSERT_EQUAL_INT(0, orientation.horizontalMirror);
}

void test_flip_v_flips_vertically_only()
{
  const camera::Orientation orientation = camera::orientationFlags(camera::Rotation::FlipV);

  TEST_ASSERT_EQUAL_INT(1, orientation.verticalFlip);
  TEST_ASSERT_EQUAL_INT(0, orientation.horizontalMirror);
}

void test_flip_h_mirrors_horizontally_only()
{
  const camera::Orientation orientation = camera::orientationFlags(camera::Rotation::FlipH);

  TEST_ASSERT_EQUAL_INT(0, orientation.verticalFlip);
  TEST_ASSERT_EQUAL_INT(1, orientation.horizontalMirror);
}

void test_rotate_180_flips_both_axes()
{
  const camera::Orientation orientation = camera::orientationFlags(camera::Rotation::Rotate180);

  TEST_ASSERT_EQUAL_INT(1, orientation.verticalFlip);
  TEST_ASSERT_EQUAL_INT(1, orientation.horizontalMirror);
}

} // namespace

int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_none_leaves_the_sensor_unflipped);
  RUN_TEST(test_flip_v_flips_vertically_only);
  RUN_TEST(test_flip_h_mirrors_horizontally_only);
  RUN_TEST(test_rotate_180_flips_both_axes);
  return UNITY_END();
}
