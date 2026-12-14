// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Regression tests for the 'loca' offsets that 'glyf' turns into pointers.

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
                   uint32_t* table_length = nullptr) {
  if (font.size() < 12)
    return nullptr;
  const uint16_t num_tables = U16(font.data() + 4);
  if (12 + num_tables * 16u > font.size())
    return nullptr;
  for (unsigned i = 0; i < num_tables; ++i) {
    const uint8_t* record = font.data() + 12 + i * 16;
    if (U32(record) == tag) {
      const uint32_t offset = U32(record + 8);
      const uint32_t length = U32(record + 12);
      if (offset > font.size() || length > font.size() - offset)
        return nullptr;
      if (table_length)
        *table_length = length;
      return font.data() + offset;
    }
  }
  return nullptr;
}

class SilentContext : public ots::OTSContext {
 public:
  void Message(int, const char*, ...) override {}
};

class GlyfLocaTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const char* path = std::getenv("OTS_TEST_FONT");
    ASSERT_NE(path, nullptr) << "OTS_TEST_FONT is not set";
    std::ifstream file(path, std::ios::binary);
    ASSERT_TRUE(file.good()) << "Can't read " << path;
    input.assign(std::istreambuf_iterator<char>(file),
                 std::istreambuf_iterator<char>());

    uint8_t* head = FindTable(input, OTS_TAG('h', 'e', 'a', 'd'));
    ASSERT_TRUE(head);
    // Short offsets, so each 'loca' entry is half the offset into 'glyf'.
    ASSERT_EQ(U16(head + 50), 0);

    uint8_t* maxp = FindTable(input, OTS_TAG('m', 'a', 'x', 'p'));
    ASSERT_TRUE(maxp);
    num_glyphs = U16(maxp + 4);
    ASSERT_GT(num_glyphs, 0u);

    loca = FindTable(input, OTS_TAG('l', 'o', 'c', 'a'), &loca_length);
    ASSERT_TRUE(loca);
    ASSERT_EQ(loca_length, (num_glyphs + 1u) * 2u);

    ASSERT_TRUE(FindTable(input, OTS_TAG('g', 'l', 'y', 'f'), &glyf_length));
    ASSERT_EQ(glyf_length % 2, 0u);
  }

  // Point every glyph at |offset| bytes into 'glyf', making them all empty.
  void SetAllOffsets(uint32_t offset) {
    for (unsigned i = 0; i <= num_glyphs; ++i)
      WriteU16(loca + i * 2, static_cast<uint16_t>(offset / 2));
  }

  bool Sanitize() {
    SilentContext context;
    ots::ExpandingMemoryStream stream(input.size(), input.size() * 8);
    return context.Process(&stream, input.data(), input.size());
  }

  std::vector<uint8_t> input;
  uint8_t* loca;
  uint32_t loca_length;
  uint32_t glyf_length;
  uint16_t num_glyphs;
};

TEST_F(GlyfLocaTest, AcceptsTheUnmodifiedFont) {
  EXPECT_TRUE(Sanitize());
}

TEST_F(GlyfLocaTest, AcceptsEmptyGlyphsAtTheEndOfTheTable) {
  // An empty glyph may sit one past the last byte of 'glyf'.
  SetAllOffsets(glyf_length);
  EXPECT_TRUE(Sanitize());
}

TEST_F(GlyfLocaTest, RejectsEmptyGlyphPastTheEndOfTheTable) {
  ASSERT_LT(glyf_length, 0xffffu * 2u);
  SetAllOffsets(0xffffu * 2u);
  EXPECT_FALSE(Sanitize());
}

}  // namespace
