// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

#include "opentype-sanitiser.h"
#include "ots-memory-stream.h"

namespace {

uint16_t U16(const uint8_t* p) {
  return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

uint32_t U32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) |
         (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

void WriteU16(uint8_t* p, uint16_t value) {
  p[0] = static_cast<uint8_t>(value >> 8);
  p[1] = static_cast<uint8_t>(value & 0xff);
}

void WriteU32(uint8_t* p, uint32_t value) {
  p[0] = static_cast<uint8_t>(value >> 24);
  p[1] = static_cast<uint8_t>((value >> 16) & 0xff);
  p[2] = static_cast<uint8_t>((value >> 8) & 0xff);
  p[3] = static_cast<uint8_t>(value & 0xff);
}

uint8_t* FindTable(std::vector<uint8_t>& font, uint32_t tag,
                   uint32_t* length = nullptr) {
  if (font.size() < 12) return nullptr;
  const uint16_t num_tables = U16(font.data() + 4);
  if (12 + num_tables * 16u > font.size()) return nullptr;
  for (unsigned i = 0; i < num_tables; ++i) {
    const uint8_t* record = font.data() + 12 + i * 16;
    if (U32(record) == tag) {
      const uint32_t offset = U32(record + 8);
      const uint32_t table_length = U32(record + 12);
      if (offset > font.size() || table_length > font.size() - offset)
        return nullptr;
      if (length) *length = table_length;
      return font.data() + offset;
    }
  }
  return nullptr;
}

bool ReplaceTable(std::vector<uint8_t>& font, uint32_t tag,
                  const std::vector<uint8_t>& new_table) {
  if (font.size() < 12) return false;
  const uint16_t num_tables = U16(font.data() + 4);
  if (12 + num_tables * 16u > font.size()) return false;
  for (unsigned i = 0; i < num_tables; ++i) {
    const size_t record_offset = 12 + i * 16u;
    if (U32(font.data() + record_offset) == tag) {
      while (font.size() & 3) font.push_back(0);
      const uint32_t new_offset = static_cast<uint32_t>(font.size());
      font.insert(font.end(), new_table.begin(), new_table.end());
      while (font.size() & 3) font.push_back(0);
      WriteU32(font.data() + record_offset + 8, new_offset);
      WriteU32(font.data() + record_offset + 12,
               static_cast<uint32_t>(new_table.size()));
      return true;
    }
  }
  return false;
}

class SilentContext : public ots::OTSContext {
 public:
  void Message(int, const char*, ...) override {}
};

const uint32_t kFeatTag = OTS_TAG('F', 'e', 'a', 't');
const uint32_t kSillTag = OTS_TAG('S', 'i', 'l', 'l');
const uint32_t kSilfTag = OTS_TAG('S', 'i', 'l', 'f');

// The test font has Graphite tables including a v2.0 Feat table (13 features,
// settings starting at offset 220, length 324) and a v1.0 Sill table (7
// languages + 1 sentinel, settings starting at offset 76, length 204).
class GraphiteTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const char* path = std::getenv("OTS_TEST_FONT");
    ASSERT_NE(path, nullptr) << "OTS_TEST_FONT is not set";
    std::ifstream file(path, std::ios::binary);
    ASSERT_TRUE(file.good()) << "Can't read " << path;
    input.assign(std::istreambuf_iterator<char>(file),
                 std::istreambuf_iterator<char>());

    feat = FindTable(input, kFeatTag, &feat_length);
    sill = FindTable(input, kSillTag, &sill_length);
    ASSERT_NE(feat, nullptr);
    ASSERT_NE(sill, nullptr);
    ASSERT_EQ(feat_length, 324u);
    ASSERT_EQ(sill_length, 204u);
    ASSERT_EQ(U32(feat) >> 16, 2u);
    ASSERT_EQ(U16(feat + 4), 13u);
    ASSERT_EQ(U32(sill) >> 16, 1u);
    ASSERT_EQ(U16(sill + 4), 7u);
  }

  bool Sanitize() {
    SilentContext context;
    ots::ExpandingMemoryStream stream(input.size(), input.size() * 8);
    if (!context.Process(&stream, input.data(), input.size())) return false;
    const uint8_t* data = static_cast<const uint8_t*>(stream.get());
    output.assign(data, data + stream.Tell());
    return true;
  }

  std::vector<uint8_t> input;
  std::vector<uint8_t> output;
  uint8_t* feat = nullptr;
  uint8_t* sill = nullptr;
  uint32_t feat_length = 0;
  uint32_t sill_length = 0;
};

TEST_F(GraphiteTest, KeepsValidTables) {
  ASSERT_TRUE(Sanitize());
  EXPECT_NE(FindTable(output, kFeatTag), nullptr);
  EXPECT_NE(FindTable(output, kSillTag), nullptr);
  EXPECT_NE(FindTable(output, kSilfTag), nullptr);
}

TEST_F(GraphiteTest, FeatDropsMisalignedAndOutOfRangeOffsets) {
  // Misaligned setting offset (222 is 2 bytes into the settings array at 220).
  WriteU32(feat + 12 + 8, 222);
  ASSERT_TRUE(Sanitize());
  EXPECT_EQ(FindTable(output, kFeatTag), nullptr);
  EXPECT_EQ(FindTable(output, kSillTag), nullptr);

  // Offset before settings_offset (pointing into FeatureDefn header array).
  WriteU32(feat + 12 + 8, 20);
  ASSERT_TRUE(Sanitize());
  EXPECT_EQ(FindTable(output, kFeatTag), nullptr);
  EXPECT_EQ(FindTable(output, kSillTag), nullptr);

  // Range extending past the end of the Feat table (26 settings total; ask for
  // 27 starting at 220).
  WriteU32(feat + 12 + 8, 220);
  WriteU16(feat + 12 + 4, 27);
  ASSERT_TRUE(Sanitize());
  EXPECT_EQ(FindTable(output, kFeatTag), nullptr);
  EXPECT_EQ(FindTable(output, kSillTag), nullptr);
  // Trailing partial FeatureSettingDefn (< 4 bytes) is also rejected.
  std::vector<uint8_t> trailing_feat(feat, feat + feat_length);
  trailing_feat.push_back(0);
  trailing_feat.push_back(0);
  ASSERT_TRUE(ReplaceTable(input, kFeatTag, trailing_feat));
  ASSERT_TRUE(Sanitize());
  EXPECT_EQ(FindTable(output, kFeatTag), nullptr);
}

TEST_F(GraphiteTest, FeatValidatesLabelsOnlyForReferencedSettings) {
  // Feature[0] originally claims 2 settings at offset 220 (220 and 224).
  // Shrink Feature[0] to 1 setting so the setting at offset 224 is
  // unreferenced, and give that unreferenced setting an invalid nameID
  // (0xfffe).
  WriteU16(feat + 12 + 4, 1);
  WriteU16(feat + 224 + 2, 0xfffe);
  ASSERT_TRUE(Sanitize());
  EXPECT_NE(FindTable(output, kFeatTag), nullptr);

  // Referencing that same setting again makes its invalid nameID drop Graphite.
  WriteU16(feat + 12 + 4, 2);
  ASSERT_TRUE(Sanitize());
  EXPECT_EQ(FindTable(output, kFeatTag), nullptr);
}

TEST_F(GraphiteTest, FeatHandlesSharedRangesInLinearTime) {
  // 65,535 features sharing the same 65,535 settings (~1 MiB Feat v2 table).
  const uint16_t kCount = 65535;
  const uint32_t kSettingsOffset = 12 + kCount * 16u;
  std::vector<uint8_t> big_feat(kSettingsOffset + kCount * 4u, 0);
  std::memcpy(big_feat.data(), feat, 12);
  WriteU16(big_feat.data() + 4, kCount);

  // Copy Feature[0] template across all entries (keeping original IDs valid for
  // Sill by preserving the first 13 feature records and setting shared ranges).
  for (unsigned i = 0; i < kCount; ++i) {
    const uint8_t* src = feat + 12 + (i < 13 ? i : 0) * 16;
    uint8_t* dst = big_feat.data() + 12 + i * 16;
    std::memcpy(dst, src, 16);
    WriteU16(dst + 4, kCount);
    WriteU32(dst + 8, kSettingsOffset);
    WriteU16(dst + 12, 0);  // clear HAS_DEFAULT_SETTING for synthetic entries
  }
  for (unsigned j = 0; j < kCount; ++j) {
    std::memcpy(big_feat.data() + kSettingsOffset + j * 4, feat + 220, 4);
  }

  ASSERT_TRUE(ReplaceTable(input, kFeatTag, big_feat));
  ASSERT_TRUE(Sanitize());
  EXPECT_NE(FindTable(output, kFeatTag), nullptr);
}

TEST_F(GraphiteTest, SillDropsMisalignedAndOutOfRangeOffsets) {
  // Misaligned setting offset (80 is +4 from settings_offset 76, stride is 8).
  WriteU16(sill + 12 + 6, 80);
  ASSERT_TRUE(Sanitize());
  EXPECT_EQ(FindTable(output, kSillTag), nullptr);
  // Offset <= length drops only Sill, preserving Silf/Feat.
  EXPECT_NE(FindTable(output, kSilfTag), nullptr);

  // Range exceeding table length drops all Graphite tables.
  WriteU16(sill + 12 + 6, 76);
  WriteU16(sill + 12 + 4, 20);  // 76 + 19 * 8 = 228 > 204
  ASSERT_TRUE(Sanitize());
  EXPECT_EQ(FindTable(output, kSillTag), nullptr);
  EXPECT_EQ(FindTable(output, kSilfTag), nullptr);
}

TEST_F(GraphiteTest, SillHandlesSharedRangesInLinearTime) {
  const uint16_t kLangs = 4096;
  const uint16_t kSettings = 4096;
  const uint16_t kSettingsOffset = 12 + (kLangs + 1) * 8;
  std::vector<uint8_t> big_sill(kSettingsOffset + kSettings * 8u, 0);
  std::memcpy(big_sill.data(), sill, 12);
  WriteU16(big_sill.data() + 4, kLangs);

  for (unsigned i = 0; i < kLangs; ++i) {
    uint8_t* dst = big_sill.data() + 12 + i * 8;
    std::memcpy(dst, sill + 12, 4);
    WriteU16(dst + 4, kSettings);
    WriteU16(dst + 6, kSettingsOffset);
  }
  // Sentinel entry at index kLangs with 0 settings.
  std::memcpy(big_sill.data() + 12 + kLangs * 8, sill + 12 + 7 * 8, 8);

  for (unsigned j = 0; j < kSettings; ++j) {
    std::memcpy(big_sill.data() + kSettingsOffset + j * 8, sill + 76, 8);
  }

  ASSERT_TRUE(ReplaceTable(input, kSillTag, big_sill));
  ASSERT_TRUE(Sanitize());
  EXPECT_NE(FindTable(output, kSillTag), nullptr);
}

}  // namespace
