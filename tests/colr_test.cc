// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "colr.h"

#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "cpal.h"
#include "maxp.h"
#include "ots.h"

namespace {

class SilentContext : public ots::OTSContext {
 public:
  void Message(int, const char*, ...) override {}
};

void AppendU16(std::vector<uint8_t>* v, uint16_t x) {
  v->push_back(static_cast<uint8_t>(x >> 8));
  v->push_back(static_cast<uint8_t>(x));
}

void AppendU24(std::vector<uint8_t>* v, uint32_t x) {
  v->push_back(static_cast<uint8_t>(x >> 16));
  v->push_back(static_cast<uint8_t>(x >> 8));
  v->push_back(static_cast<uint8_t>(x));
}

void AppendU32(std::vector<uint8_t>* v, uint32_t x) {
  v->push_back(static_cast<uint8_t>(x >> 24));
  v->push_back(static_cast<uint8_t>(x >> 16));
  v->push_back(static_cast<uint8_t>(x >> 8));
  v->push_back(static_cast<uint8_t>(x));
}

// Builds a COLRv1 table with |num_glyphs| base glyphs, each painted with a
// PaintLinearGradient. If |shared_color_line| is false, each gradient points
// at a distinct color line shifted by one byte into a shared run of 0xff
// bytes, so every color line declares 65535 stops over the same tail. If it
// is true, all gradients share the first color line. If |small_color_line|
// is true, the shared color line has only two stops.
std::vector<uint8_t> MakeColr(int num_glyphs, bool shared_color_line,
                              bool small_color_line) {
  std::vector<uint8_t> v;
  // COLRv1 header.
  AppendU16(&v, 1);  // version
  AppendU16(&v, 0);  // numBaseGlyphRecords
  AppendU32(&v, 0);  // baseGlyphRecordsOffset
  AppendU32(&v, 0);  // layerRecordsOffset
  AppendU16(&v, 0);  // numLayerRecords
  const size_t base_glyph_list_offset = v.size() + 20;
  AppendU32(&v, static_cast<uint32_t>(base_glyph_list_offset));
  AppendU32(&v, 0);  // layerListOffset
  AppendU32(&v, 0);  // clipListOffset
  AppendU32(&v, 0);  // varIdxMapOffset
  AppendU32(&v, 0);  // varStoreOffset

  const size_t paints_offset =
      base_glyph_list_offset + 4 + static_cast<size_t>(num_glyphs) * 6;
  const size_t color_lines_offset =
      paints_offset + static_cast<size_t>(num_glyphs) * 16;

  // BaseGlyphList.
  AppendU32(&v, static_cast<uint32_t>(num_glyphs));
  for (int i = 0; i < num_glyphs; ++i) {
    AppendU16(&v, static_cast<uint16_t>(i));
    AppendU32(&v, static_cast<uint32_t>((paints_offset -
                                         base_glyph_list_offset) +
                                        static_cast<size_t>(i) * 16));
  }

  // PaintLinearGradient records.
  for (int i = 0; i < num_glyphs; ++i) {
    const size_t paint_offset = v.size();
    const size_t color_line_offset =
        color_lines_offset + (shared_color_line ? 0 : static_cast<size_t>(i));
    v.push_back(4);  // PaintLinearGradient
    AppendU24(&v, static_cast<uint32_t>(color_line_offset - paint_offset));
    for (int k = 0; k < 6; ++k) {
      AppendU16(&v, 0);  // x0, y0, x1, y1, x2, y2
    }
  }

  if (small_color_line) {
    v.push_back(0);   // extend = PAD
    AppendU16(&v, 2); // numColorStops
    for (int k = 0; k < 2; ++k) {
      AppendU16(&v, 0);       // stopOffset
      AppendU16(&v, 0xffff);  // paletteIndex
      AppendU16(&v, 0x4000);  // alpha
    }
    return v;
  }

  // 0xff fill: at any offset, extend is unknown (warning only), numColorStops
  // is 65535, and every stop has paletteIndex 0xffff (allowed) and alpha -1
  // (warning only).
  v.resize(color_lines_offset + num_glyphs + 3 + 65535 * 6, 0xff);
  return v;
}

class ColrTest : public ::testing::Test {
 protected:
  ColrTest() : font(&file) {
    file.context = &context;
    auto* maxp = new ots::OpenTypeMAXP(&font, OTS_TAG_MAXP);
    maxp->num_glyphs = 65535;
    auto* cpal = new ots::OpenTypeCPAL(&font, OTS_TAG_CPAL);
    cpal->num_palette_entries = 1;
    ots::TableEntry entry = {};
    entry.tag = OTS_TAG_MAXP;
    font.AddTable(entry, maxp);
    entry.tag = OTS_TAG_CPAL;
    font.AddTable(entry, cpal);
  }

  bool Parse(const std::vector<uint8_t>& table) {
    ots::OpenTypeCOLR colr(&font, OTS_TAG_COLR);
    return colr.Parse(table.data(), table.size());
  }

  SilentContext context;
  ots::FontFile file;
  ots::Font font;
};

TEST_F(ColrTest, KeepsSmallColorLine) {
  EXPECT_TRUE(Parse(MakeColr(100, true, true)));
}

TEST_F(ColrTest, KeepsSharedColorLine) {
  // One shared 65535-stop color line, parsed once however many gradients
  // reference it.
  EXPECT_TRUE(Parse(MakeColr(100, true, false)));
}

TEST_F(ColrTest, KeepsColorStopsUpToLimit) {
  // 16 distinct overlapping color lines of 65535 stops each stay under the
  // total limit.
  EXPECT_TRUE(Parse(MakeColr(16, false, false)));
}

TEST_F(ColrTest, DropsOverlappingColorLinesOverLimit) {
  // The 17th distinct overlapping color line pushes the total number of
  // parsed color stops over the limit, even though the table is only
  // ~400 KB.
  EXPECT_FALSE(Parse(MakeColr(17, false, false)));
  EXPECT_FALSE(Parse(MakeColr(8000, false, false)));
}

}  // namespace
