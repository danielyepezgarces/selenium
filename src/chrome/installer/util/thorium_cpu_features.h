// Copyright 2026 The Chromium Authors and Alex313031
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_INSTALLER_UTIL_THORIUM_CPU_FEATURES_H_
#define CHROME_INSTALLER_UTIL_THORIUM_CPU_FEATURES_H_

#include <stdint.h>

namespace installer {

enum ThoriumCpuFeature : uint32_t {
  kSse2 = 1U << 0,
  kSse3 = 1U << 1,
  kSsse3 = 1U << 2,
  kSse41 = 1U << 3,
  kSse42 = 1U << 4,
  kAvx = 1U << 5,
  kFma3 = 1U << 6,
  kAvx2 = 1U << 7,
  kF16c = 1U << 8,
  kAvx512F = 1U << 9,
  kAvx512Dq = 1U << 10,
  kAvx512Cd = 1U << 11,
  kAvx512Bw = 1U << 12,
  kAvx512Vl = 1U << 13,
};

}  // namespace installer

#endif  // CHROME_INSTALLER_UTIL_THORIUM_CPU_FEATURES_H_
