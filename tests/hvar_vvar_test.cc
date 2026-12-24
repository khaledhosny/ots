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

void WriteU32(uint8_t* p, uint32_t value) {
  p[0] = value >> 24;
  p[1] = (value >> 16) & 0xff;
  p[2] = (value >> 8) & 0xff;
  p[3] = value & 0xff;
}

uint8_t* FindTable(std::vector<uint8_t>& font, uint32_t tag) {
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
      return font.data() + offset;
    }
  }
  return nullptr;
}

class SilentContext : public ots::OTSContext {
 public:
  void Message(int, const char*, ...) override {}
};

const uint32_t kHvarTag = OTS_TAG('H', 'V', 'A', 'R');
const uint32_t kVvarTag = OTS_TAG('V', 'V', 'A', 'R');

// The test font has HVAR and VVAR tables whose advance mapping offsets
// point past their headers (20 and 24 bytes respectively).
class HvarVvarTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const char* path = std::getenv("OTS_TEST_FONT");
    ASSERT_NE(path, nullptr) << "OTS_TEST_FONT is not set";
    std::ifstream file(path, std::ios::binary);
    ASSERT_TRUE(file.good()) << "Can't read " << path;
    input.assign(std::istreambuf_iterator<char>(file),
                 std::istreambuf_iterator<char>());

    hvar = FindTable(input, kHvarTag);
    vvar = FindTable(input, kVvarTag);
    ASSERT_TRUE(hvar);
    ASSERT_TRUE(vvar);
    ASSERT_GE(U32(hvar + 8), 20u);  // advanceWidthMappingOffset
    ASSERT_GE(U32(vvar + 8), 24u);  // advanceHeightMappingOffset
  }

  bool Sanitize() {
    SilentContext context;
    ots::ExpandingMemoryStream stream(input.size(), input.size() * 8);
    if (!context.Process(&stream, input.data(), input.size()))
      return false;
    const uint8_t* data = static_cast<const uint8_t*>(stream.get());
    output.assign(data, data + stream.Tell());
    return true;
  }

  std::vector<uint8_t> input;
  std::vector<uint8_t> output;
  uint8_t* hvar = nullptr;
  uint8_t* vvar = nullptr;
};

TEST_F(HvarVvarTest, KeepsValidTables) {
  ASSERT_TRUE(Sanitize());
  EXPECT_TRUE(FindTable(output, kHvarTag));
  EXPECT_TRUE(FindTable(output, kVvarTag));
}

TEST_F(HvarVvarTest, DropsMappingOffsetIntoHeader) {
  // Point both advance mappings at offset 4, inside the table header.
  // The header bytes there happen to parse as a DeltaSetIndexMap, and the
  // tables are serialized verbatim, so this used to be passed through.
  WriteU32(hvar + 8, 4);
  WriteU32(vvar + 8, 4);
  // Rejecting the tables drops the variation tables (which may in turn
  // make the font as a whole fail to sanitize); either way the aliased
  // offsets must not appear in the output.
  if (Sanitize()) {
    EXPECT_FALSE(FindTable(output, kHvarTag));
    EXPECT_FALSE(FindTable(output, kVvarTag));
  }
}

TEST_F(HvarVvarTest, DropsZeroItemVariationStoreOffset) {
  WriteU32(hvar + 4, 0);
  WriteU32(vvar + 4, 0);
  if (Sanitize()) {
    EXPECT_FALSE(FindTable(output, kHvarTag));
    EXPECT_FALSE(FindTable(output, kVvarTag));
  }
}

}  // namespace
