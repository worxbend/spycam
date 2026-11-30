#pragma once

#include <algorithm>
#include <stdint.h>

namespace reconnect_backoff {

// The delay to sleep is the current value. The stored value is that value
// doubled, capped at max. Callers sleep `delayMs` and then store `nextMs`.
struct Step {
  uint32_t delayMs;
  uint32_t nextMs;
};

inline Step step(uint32_t currentMs, uint32_t maxMs)
{
  return Step{currentMs, std::min(currentMs * 2, maxMs)};
}

inline uint32_t reset(uint32_t minMs)
{
  return minMs;
}

} // namespace reconnect_backoff
