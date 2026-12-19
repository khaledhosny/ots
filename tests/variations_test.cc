// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "variations.h"

#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "ots.h"

namespace {

class SilentContext : public ots::OTSContext {
 public:
  void Message(int, const char*, ...) override {}
};

// entryFormat bits 4-5 hold the entry size minus one.
const uint8_t kOneByteEntries = 0x00;
const uint8_t kFourByteEntries = 0x30;

// A format 0 map: uint8 format, uint8 entryFormat, uint16 mapCount, then
// |data_size| bytes of map data.
std::vector<uint8_t> Format0Map(uint8_t entry_format, uint16_t map_count,
                                size_t data_size) {
  std::vector<uint8_t> map = {0, entry_format,
                              static_cast<uint8_t>(map_count >> 8),
                              static_cast<uint8_t>(map_count & 0xff)};
  map.resize(map.size() + data_size);
  return map;
}

// A format 1 map, which differs in having a uint32 mapCount.
std::vector<uint8_t> Format1Map(uint8_t entry_format, uint32_t map_count,
                                size_t data_size) {
  std::vector<uint8_t> map = {1, entry_format,
                              static_cast<uint8_t>(map_count >> 24),
                              static_cast<uint8_t>((map_count >> 16) & 0xff),
                              static_cast<uint8_t>((map_count >> 8) & 0xff),
                              static_cast<uint8_t>(map_count & 0xff)};
  map.resize(map.size() + data_size);
  return map;
}

// ParseDeltaSetIndexMap only uses the font to report failures.
class DeltaSetIndexMapTest : public ::testing::Test {
 protected:
  DeltaSetIndexMapTest() : font(&file) {
    file.context = &context;
  }

  bool Parse(const std::vector<uint8_t>& map) {
    return ots::ParseDeltaSetIndexMap(&font, map.data(), map.size());
  }

  SilentContext context;
  ots::FontFile file;
  ots::Font font;
};

TEST_F(DeltaSetIndexMapTest, KeepsFormat0Map) {
  EXPECT_TRUE(Parse(Format0Map(kOneByteEntries, 4, 4)));
}

TEST_F(DeltaSetIndexMapTest, KeepsFormat1Map) {
  EXPECT_TRUE(Parse(Format1Map(kOneByteEntries, 4, 4)));
}

TEST_F(DeltaSetIndexMapTest, KeepsFourByteEntries) {
  EXPECT_TRUE(Parse(Format1Map(kFourByteEntries, 4, 16)));
}

TEST_F(DeltaSetIndexMapTest, KeepsEmptyMap) {
  EXPECT_TRUE(Parse(Format1Map(kOneByteEntries, 0, 0)));
}

TEST_F(DeltaSetIndexMapTest, DropsTruncatedFormat0Map) {
  EXPECT_FALSE(Parse(Format0Map(kOneByteEntries, 5, 4)));
}

TEST_F(DeltaSetIndexMapTest, DropsTruncatedFormat1Map) {
  EXPECT_FALSE(Parse(Format1Map(kOneByteEntries, 5, 4)));
}

TEST_F(DeltaSetIndexMapTest, DropsTruncatedFourByteEntries) {
  EXPECT_FALSE(Parse(Format1Map(kFourByteEntries, 4, 15)));
}

// A count that doesn't fit in 16 bits, so this also fails if mapCount is
// narrowed anywhere after it is read.
TEST_F(DeltaSetIndexMapTest, DropsLargeFormat1MapCount) {
  EXPECT_FALSE(Parse(Format1Map(kOneByteEntries, 0x10000, 4)));
}

// 0x1000000 one-byte entries would also overflow a 32-bit multiplication for
// four-byte ones.
TEST_F(DeltaSetIndexMapTest, DropsOverflowingFormat1MapCount) {
  EXPECT_FALSE(Parse(Format1Map(kFourByteEntries, 0x40000000, 4)));
}

TEST_F(DeltaSetIndexMapTest, DropsUnknownFormat) {
  std::vector<uint8_t> map = Format1Map(kOneByteEntries, 4, 4);
  map[0] = 2;
  EXPECT_FALSE(Parse(map));
}

TEST_F(DeltaSetIndexMapTest, DropsTruncatedHeader) {
  std::vector<uint8_t> map = Format1Map(kOneByteEntries, 4, 0);
  map.resize(5);  // One byte short of a 32-bit mapCount.
  EXPECT_FALSE(Parse(map));
}

}  // namespace
