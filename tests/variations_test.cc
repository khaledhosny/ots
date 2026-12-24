// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "variations.h"

#include <cstdint>
#include <utility>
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


// Variation data: uint16 tupleVariationCount, uint16 dataOffset, then a
// header per tuple (uint16 variationDataSize, uint16 tupleIndex, plus a
// peak coordinate for an embedded-peak tuple), then |data_size| bytes of
// serialized data. Tuple indices here refer to shared tuple 0, except for
// the embedded-peak flag (0x8000).
std::vector<uint8_t> VariationData(
    uint16_t data_offset,
    const std::vector<std::pair<uint16_t, uint16_t>>& tuples,
    size_t data_size) {
  std::vector<uint8_t> data = {
      static_cast<uint8_t>(tuples.size() >> 8),
      static_cast<uint8_t>(tuples.size() & 0xff),
      static_cast<uint8_t>(data_offset >> 8),
      static_cast<uint8_t>(data_offset & 0xff)};
  for (const auto& tuple : tuples) {
    data.push_back(static_cast<uint8_t>(tuple.first >> 8));
    data.push_back(static_cast<uint8_t>(tuple.first & 0xff));
    data.push_back(static_cast<uint8_t>(tuple.second >> 8));
    data.push_back(static_cast<uint8_t>(tuple.second & 0xff));
    if (tuple.second & 0x8000) {
      data.push_back(0x40);  // peak coordinate 1.0 for the single axis
      data.push_back(0x00);
    }
  }
  data.resize(data.size() + data_size);
  return data;
}

// ParseVariationData only uses the font to report failures.
class VariationDataTest : public ::testing::Test {
 protected:
  VariationDataTest() : font(&file) {
    file.context = &context;
  }

  bool Parse(const std::vector<uint8_t>& data) {
    // One axis, one shared tuple.
    return ots::ParseVariationData(&font, data.data(), data.size(), 1, 1);
  }

  SilentContext context;
  ots::FontFile file;
  ots::Font font;
};

TEST_F(VariationDataTest, KeepsValidData) {
  EXPECT_TRUE(Parse(VariationData(8, {{4, 0}}, 4)));
}

TEST_F(VariationDataTest, KeepsEmptyTupleList) {
  EXPECT_TRUE(Parse(VariationData(0, {}, 0)));
}

TEST_F(VariationDataTest, KeepsSizesThatExactlyFillData) {
  EXPECT_TRUE(Parse(VariationData(12, {{2, 0}, {2, 0}}, 4)));
}

TEST_F(VariationDataTest, KeepsEmbeddedPeakTuple) {
  EXPECT_TRUE(Parse(VariationData(10, {{2, 0x8000}}, 2)));
}

// The serialized data must not overlap the tuple variation headers.
TEST_F(VariationDataTest, DropsDataOffsetIntoHeaders) {
  EXPECT_FALSE(Parse(VariationData(4, {{4, 0}}, 4)));
}

TEST_F(VariationDataTest, DropsEmbeddedPeakDataOffsetIntoHeaders) {
  EXPECT_FALSE(Parse(VariationData(8, {{2, 0x8000}}, 2)));
}

// The declared variationDataSize must fit in the bytes after dataOffset.
TEST_F(VariationDataTest, DropsOversizedVariationData) {
  EXPECT_FALSE(Parse(VariationData(8, {{0xffff, 0}}, 4)));
}

TEST_F(VariationDataTest, DropsVariationDataSizesSummingPastEnd) {
  EXPECT_FALSE(Parse(VariationData(12, {{3, 0}, {3, 0}}, 4)));
}

TEST_F(VariationDataTest, DropsDataAtEndWithNonZeroSize) {
  EXPECT_FALSE(Parse(VariationData(8, {{1, 0}}, 0)));
}

}  // namespace
