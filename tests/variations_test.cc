// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "variations.h"

#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "fvar.h"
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

// An item variation store whose entries all share one variation data
// subtable, as fonts may do to save space. Re-parsing the shared
// subtable for every entry would make sanitising quadratic in the
// store size; each distinct offset must be parsed only once, while
// still reporting a region index count for every entry.
class ItemVariationStoreTest : public ::testing::Test {
 protected:
  ItemVariationStoreTest() : font(&file) {
    file.context = &context;
    // A one-axis fvar table, which the region list is checked against.
    const std::vector<uint8_t> fvar = {
        0, 1, 0, 0,              // version 1.0
        0, 16,                   // axesArrayOffset
        0, 2,                    // reserved
        0, 1,                    // axisCount
        0, 20,                   // axisSize
        0, 0,                    // instanceCount
        0, 10,                   // instanceSize
        'w', 'g', 'h', 't',      // axisTag
        0, 0, 0, 0,              // minValue
        0, 0, 0, 0,              // defaultValue
        0, 1, 0, 0,              // maxValue
        0, 0,                    // flags
        1, 0,                    // axisNameID
    };
    ots::OpenTypeFVAR* table =
        new ots::OpenTypeFVAR(&font, OTS_TAG_FVAR);
    EXPECT_TRUE(table->Parse(fvar.data(), fvar.size()));
    ots::TableEntry entry{OTS_TAG_FVAR, 0, 0, 0, 0};
    font.AddTable(entry, table);
  }

  // |entries| offsets, all pointing at one subtable with
  // |region_indices| indices, each set to |region_index|. The region
  // list holds a single region, so only index 0 is valid.
  std::vector<uint8_t> SharedStore(uint16_t entries,
                                   uint16_t region_indices,
                                   uint16_t region_index) {
    const uint32_t region_list_offset = 8 + 4 * entries;
    const uint32_t subtable_offset = region_list_offset + 10;
    std::vector<uint8_t> store = {
        0, 1,  // format
        static_cast<uint8_t>(region_list_offset >> 24),
        static_cast<uint8_t>(region_list_offset >> 16),
        static_cast<uint8_t>(region_list_offset >> 8),
        static_cast<uint8_t>(region_list_offset),
        static_cast<uint8_t>(entries >> 8),
        static_cast<uint8_t>(entries),
    };
    for (uint16_t i = 0; i < entries; i++) {
      store.push_back(static_cast<uint8_t>(subtable_offset >> 24));
      store.push_back(static_cast<uint8_t>(subtable_offset >> 16));
      store.push_back(static_cast<uint8_t>(subtable_offset >> 8));
      store.push_back(static_cast<uint8_t>(subtable_offset));
    }
    // Variation region list: one axis, one region spanning [-1, 1].
    const std::vector<uint8_t> region_list = {
        0, 1, 0, 1,              // axisCount, regionCount
        0xC0, 0, 0, 0, 0x40, 0,  // start, peak, end coordinates
    };
    store.insert(store.end(), region_list.begin(), region_list.end());
    // Variation data subtable: no items, only the region indices.
    store.push_back(0);
    store.push_back(0);  // itemCount
    store.push_back(0);
    store.push_back(0);  // wordDeltaCount
    store.push_back(static_cast<uint8_t>(region_indices >> 8));
    store.push_back(static_cast<uint8_t>(region_indices));
    for (uint16_t i = 0; i < region_indices; i++) {
      store.push_back(static_cast<uint8_t>(region_index >> 8));
      store.push_back(static_cast<uint8_t>(region_index));
    }
    return store;
  }

  SilentContext context;
  ots::FontFile file;
  ots::Font font;
};

TEST_F(ItemVariationStoreTest, KeepsSharedSubtable) {
  const std::vector<uint8_t> store = SharedStore(100, 50, 0);
  std::vector<uint16_t> counts;
  EXPECT_TRUE(ots::ParseItemVariationStore(&font, store.data(),
                                           store.size(), &counts));
  EXPECT_EQ(counts.size(), 100u);
  for (uint16_t count : counts) {
    EXPECT_EQ(count, 50);
  }
}

TEST_F(ItemVariationStoreTest, DropsSharedSubtableWithBadRegionIndex) {
  const std::vector<uint8_t> store = SharedStore(100, 50, 1);
  EXPECT_FALSE(ots::ParseItemVariationStore(&font, store.data(),
                                            store.size()));
}

}  // namespace
