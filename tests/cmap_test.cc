// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cmap.h"

#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "maxp.h"
#include "os2.h"
#include "ots.h"

namespace {

class SilentContext : public ots::OTSContext {
 public:
  void Message(int, const char*, ...) override {}
};

void AppendU16(std::vector<uint8_t>* out, uint16_t value) {
  out->push_back(value >> 8);
  out->push_back(value & 0xff);
}

void AppendU32(std::vector<uint8_t>* out, uint32_t value) {
  AppendU16(out, value >> 16);
  AppendU16(out, value & 0xffff);
}

const uint16_t kNumGlyphs = 10;
const uint16_t kSubtableLength = 34;

// A cmap with one 3-1-4 encoding record. Its format 4 subtable has two
// segments: U+0041, mapped through glyphIdArray, and the 0xFFFF terminator the
// format requires, which idDelta alone maps to glyph 0.
std::vector<uint8_t> Format4Cmap(uint16_t glyph_id_entry, int16_t id_delta) {
  std::vector<uint8_t> cmap;
  AppendU16(&cmap, 0);   // version
  AppendU16(&cmap, 1);   // numTables
  AppendU16(&cmap, 3);   // platformID
  AppendU16(&cmap, 1);   // encodingID
  AppendU32(&cmap, 12);  // subtableOffset

  AppendU16(&cmap, 4);                                // format
  AppendU16(&cmap, kSubtableLength);                  // length
  AppendU16(&cmap, 0);                                // language
  AppendU16(&cmap, 4);                                // segCountX2
  AppendU16(&cmap, 4);                                // searchRange
  AppendU16(&cmap, 1);                                // entrySelector
  AppendU16(&cmap, 0);                                // rangeShift
  AppendU16(&cmap, 0x0041);                           // endCode[0]
  AppendU16(&cmap, 0xffff);                           // endCode[1]
  AppendU16(&cmap, 0);                                // reservedPad
  AppendU16(&cmap, 0x0041);                           // startCode[0]
  AppendU16(&cmap, 0xffff);                           // startCode[1]
  AppendU16(&cmap, static_cast<uint16_t>(id_delta));  // idDelta[0]
  AppendU16(&cmap, 1);                                // idDelta[1]
  AppendU16(&cmap, 4);                                // idRangeOffset[0]
  AppendU16(&cmap, 0);                                // idRangeOffset[1]
  AppendU16(&cmap, glyph_id_entry);                   // glyphIdArray[0]
  return cmap;
}

class CmapFormat4Test : public ::testing::Test {
 protected:
  CmapFormat4Test() : font(&file) {
    file.context = &context;
  }

  void SetUp() override {
    // A version 0.5 maxp, which carries nothing but the glyph count.
    const uint8_t maxp_data[] = {0x00, 0x00, 0x50, 0x00, 0x00, kNumGlyphs};
    auto* maxp = new ots::OpenTypeMAXP(&font, OTS_TAG_MAXP);
    ASSERT_TRUE(maxp->Parse(maxp_data, sizeof(maxp_data)));
    const ots::TableEntry maxp_entry = {OTS_TAG_MAXP, 0, 0, 0, 0};
    font.AddTable(maxp_entry, maxp);

    // ParseFormat4 widens the OS/2 character range as it walks the segments,
    // so the table has to be present; a zeroed version 0 one will do.
    const std::vector<uint8_t> os2_data(78, 0);
    auto* os2 = new ots::OpenTypeOS2(&font, OTS_TAG_OS2);
    ASSERT_TRUE(os2->Parse(os2_data.data(), os2_data.size()));
    const ots::TableEntry os2_entry = {OTS_TAG_OS2, 0, 0, 0, 0};
    font.AddTable(os2_entry, os2);
  }

  bool Parse(const std::vector<uint8_t>& cmap) {
    ots::OpenTypeCMAP table(&font, OTS_TAG_CMAP);
    return table.Parse(cmap.data(), cmap.size());
  }

  SilentContext context;
  ots::FontFile file;
  ots::Font font;
};

TEST_F(CmapFormat4Test, KeepsGlyphIdInRange) {
  EXPECT_TRUE(Parse(Format4Cmap(kNumGlyphs - 1, 0)));
}

TEST_F(CmapFormat4Test, DropsGlyphIdPastNumGlyphs) {
  EXPECT_FALSE(Parse(Format4Cmap(kNumGlyphs, 0)));
}

TEST_F(CmapFormat4Test, KeepsDeltaThatStaysInRange) {
  EXPECT_TRUE(Parse(Format4Cmap(5, kNumGlyphs - 1 - 5)));
}

// The entry is in range on its own, so this only fails if idDelta is added
// before the glyph id is bounded.
TEST_F(CmapFormat4Test, DropsDeltaPastNumGlyphs) {
  EXPECT_FALSE(Parse(Format4Cmap(5, kNumGlyphs - 5)));
}

// A zero entry leaves the code point unmapped, whatever idDelta says.
TEST_F(CmapFormat4Test, KeepsDeltaOnUnmappedCodePoint) {
  EXPECT_TRUE(Parse(Format4Cmap(0, 0x7000)));
}

// The addition is modulo 65536, so an entry past numGlyphs can still land on a
// glyph the font has.
TEST_F(CmapFormat4Test, KeepsDeltaThatWrapsIntoRange) {
  EXPECT_TRUE(Parse(Format4Cmap(0xfff0, 0x11)));
}

}  // namespace
