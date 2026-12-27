// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "layout.h"

#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "ots.h"

namespace {

class SilentContext : public ots::OTSContext {
 public:
  void Message(int, const char*, ...) override {}
};

void PushU16(std::vector<uint8_t>& out, uint16_t value) {
  out.push_back(value >> 8);
  out.push_back(value & 0xff);
}

// A format 1 class definition: uint16 classFormat, uint16 startGlyphID,
// uint16 glyphCount, then one class value per covered glyph.
std::vector<uint8_t> ClassDefFormat1(uint16_t start_glyph,
                                     uint16_t glyph_count) {
  std::vector<uint8_t> table;
  PushU16(table, 1);
  PushU16(table, start_glyph);
  PushU16(table, glyph_count);
  for (unsigned i = 0; i < glyph_count; ++i)
    PushU16(table, 1);
  return table;
}

const uint16_t kNumGlyphs = 10;
const uint16_t kNumClasses = 4;

// ParseClassDefTable only uses the font to report failures.
class ClassDefTest : public ::testing::Test {
 protected:
  ClassDefTest() : font(&file) {
    file.context = &context;
  }

  bool Parse(const std::vector<uint8_t>& table) {
    return ots::ParseClassDefTable(&font, table.data(), table.size(),
                                   kNumGlyphs, kNumClasses);
  }

  SilentContext context;
  ots::FontFile file;
  ots::Font font;
};

TEST_F(ClassDefTest, KeepsFormat1) {
  EXPECT_TRUE(Parse(ClassDefFormat1(2, 4)));
}

TEST_F(ClassDefTest, KeepsFormat1CoveringEveryGlyph) {
  EXPECT_TRUE(Parse(ClassDefFormat1(0, kNumGlyphs)));
}

TEST_F(ClassDefTest, KeepsFormat1CoveringTheLastGlyph) {
  EXPECT_TRUE(Parse(ClassDefFormat1(kNumGlyphs - 1, 1)));
}

TEST_F(ClassDefTest, DropsFormat1StartPastLastGlyph) {
  EXPECT_FALSE(Parse(ClassDefFormat1(kNumGlyphs, 1)));
}

TEST_F(ClassDefTest, DropsFormat1EndPastLastGlyph) {
  // startGlyphID and glyphCount are each in range on their own, but together
  // they cover glyphs 9 to 14 of a 10 glyph font.
  EXPECT_FALSE(Parse(ClassDefFormat1(kNumGlyphs - 1, 6)));
}

}  // namespace
