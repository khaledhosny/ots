// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

#include <gtest/gtest.h>

#include "opentype-sanitiser.h"
#include "ots-memory-stream.h"

namespace {

uint16_t U16(const uint8_t* p) {
  return (p[0] << 8) | p[1];
}

uint32_t U32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) |
         p[3];
}

void WriteU16(uint8_t* p, uint16_t value) {
  p[0] = value >> 8;
  p[1] = value & 0xff;
}

uint8_t* FindTable(std::vector<uint8_t>& font, uint32_t tag,
                   uint32_t* length = nullptr) {
  if (font.size() < 12)
    return nullptr;
  const uint16_t num_tables = U16(font.data() + 4);
  if (12 + num_tables * 16u > font.size())
    return nullptr;
  for (unsigned i = 0; i < num_tables; ++i) {
    const uint8_t* record = font.data() + 12 + i * 16;
    if (U32(record) == tag) {
      const uint32_t offset = U32(record + 8);
      const uint32_t table_length = U32(record + 12);
      if (offset > font.size() || table_length > font.size() - offset)
        return nullptr;
      if (length)
        *length = table_length;
      return font.data() + offset;
    }
  }
  return nullptr;
}

class SilentContext : public ots::OTSContext {
 public:
  void Message(int, const char*, ...) override {}
};

const uint32_t kGposTag = OTS_TAG('G', 'P', 'O', 'S');
const uint16_t kMarkToBase = 4;

// The test font has a mark-to-base lookup with two mark classes and a mark
// array of 25 records, so every base record of the lookup holds exactly two
// anchor offsets.
class GposMarkTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const char* path = std::getenv("OTS_TEST_FONT");
    ASSERT_NE(path, nullptr) << "OTS_TEST_FONT is not set";
    std::ifstream file(path, std::ios::binary);
    ASSERT_TRUE(file.good()) << "Can't read " << path;
    input.assign(std::istreambuf_iterator<char>(file),
                 std::istreambuf_iterator<char>());

    uint8_t* gpos = FindTable(input, kGposTag);
    ASSERT_TRUE(gpos);
    uint8_t* lookup_list = gpos + U16(gpos + 8);
    const uint16_t lookup_count = U16(lookup_list);
    uint8_t* lookup = nullptr;
    for (unsigned i = 0; i < lookup_count; ++i) {
      uint8_t* candidate = lookup_list + U16(lookup_list + 2 + i * 2);
      if (U16(candidate) == kMarkToBase) {
        lookup = candidate;
        break;
      }
    }
    ASSERT_TRUE(lookup) << "no mark-to-base lookup in the test font";
    ASSERT_GT(U16(lookup + 4), 0);  // subTableCount

    uint8_t* subtable = lookup + U16(lookup + 6);
    ASSERT_EQ(U16(subtable), 1);  // posFormat
    mark_class_count = subtable + 6;
    mark_array = subtable + U16(subtable + 8);
    ASSERT_EQ(U16(mark_class_count), 2);
    ASSERT_EQ(U16(mark_array), 25);  // markCount
  }

  bool Sanitize() {
    SilentContext context;
    ots::ExpandingMemoryStream stream(input.size(), input.size() * 8);
    return context.Process(&stream, input.data(), input.size());
  }

  std::vector<uint8_t> input;
  uint8_t* mark_class_count = nullptr;
  uint8_t* mark_array = nullptr;
};

TEST_F(GposMarkTest, KeepsValidMarkClasses) {
  EXPECT_TRUE(Sanitize());
}

TEST_F(GposMarkTest, RejectsMarkClassEqualToClassCount) {
  // Mark classes run from 0 to markClassCount - 1, so markClassCount itself
  // points one anchor past the end of every base record.
  WriteU16(mark_array + 2, U16(mark_class_count));
  EXPECT_FALSE(Sanitize());
}

TEST_F(GposMarkTest, RejectsMarkClassFarPastClassCount) {
  WriteU16(mark_array + 2, 0xffff);
  EXPECT_FALSE(Sanitize());
}

TEST_F(GposMarkTest, RejectsZeroMarkClassCount) {
  // With no mark classes at all there is no anchor for any of the 25 marks.
  WriteU16(mark_class_count, 0);
  EXPECT_FALSE(Sanitize());
}

}  // namespace
