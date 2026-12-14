// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "layout.h"

#include <gtest/gtest.h>

#include <vector>

#include "ots.h"

namespace {

struct Range {
  uint16_t start;
  uint16_t end;
  uint16_t start_coverage_index;
};

void AppendU16(std::vector<uint8_t>* out, uint16_t value) {
  out->push_back(value >> 8);
  out->push_back(value & 0xff);
}

std::vector<uint8_t> CoverageFormat2(const std::vector<Range>& ranges) {
  std::vector<uint8_t> table;
  AppendU16(&table, 2);
  AppendU16(&table, static_cast<uint16_t>(ranges.size()));
  for (const auto& range : ranges) {
    AppendU16(&table, range.start);
    AppendU16(&table, range.end);
    AppendU16(&table, range.start_coverage_index);
  }
  return table;
}

class CoverageTest : public ::testing::Test {
 protected:
  void SetUp() override {
    file.context = &context;
    font = new ots::Font(&file);
  }

  void TearDown() override {
    delete font;
  }

  bool Parse(const std::vector<uint8_t>& table, uint16_t num_glyphs,
             uint16_t expected_num_glyphs) {
    return ots::ParseCoverageTable(font, table.data(), table.size(),
                                   num_glyphs, expected_num_glyphs);
  }

  ots::OTSContext context;
  ots::FontFile file;
  ots::Font* font = nullptr;
};

TEST_F(CoverageTest, KeepsValidRanges) {
  const std::vector<uint8_t> table = CoverageFormat2({{0, 2, 0}, {5, 6, 3}});
  EXPECT_TRUE(Parse(table, 10, 5));
}

TEST_F(CoverageTest, RejectsTooManyCoveredGlyphs) {
  // 65536 glyphs, one more than the largest coverage index the format can
  // express.
  const std::vector<uint8_t> table = CoverageFormat2({{0, 0xFFFF, 0}});
  EXPECT_FALSE(Parse(table, 10, 0));
}

TEST_F(CoverageTest, RejectsWrappedCoverageIndexTotal) {
  // The first range covers 65536 glyphs and the second one more, so the
  // running coverage index total is 65537 and must not be mistaken for the
  // single glyph the caller expects.
  const std::vector<uint8_t> table =
      CoverageFormat2({{0, 0xFFFF, 0}, {0xFFFF, 0xFFFF, 0}});
  EXPECT_FALSE(Parse(table, 10, 1));
}

}  // namespace
