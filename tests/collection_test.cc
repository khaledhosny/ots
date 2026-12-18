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

void WriteU32(uint8_t* p, uint32_t value) {
  p[0] = value >> 24;
  p[1] = (value >> 16) & 0xff;
  p[2] = (value >> 8) & 0xff;
  p[3] = value & 0xff;
}

uint32_t Round4(uint32_t value) {
  return (value + 3) & ~3u;
}

// Returns the record of |tag| in the sfnt that starts at |base|.
uint8_t* FindRecord(std::vector<uint8_t>& font, size_t base, uint32_t tag) {
  if (font.size() < base + 12)
    return nullptr;
  const uint16_t num_tables = U16(font.data() + base + 4);
  if (base + 12 + num_tables * 16u > font.size())
    return nullptr;
  for (unsigned i = 0; i < num_tables; ++i) {
    uint8_t* record = font.data() + base + 12 + i * 16;
    if (U32(record) == tag)
      return record;
  }
  return nullptr;
}

uint8_t* FindTable(std::vector<uint8_t>& font, size_t base, uint32_t tag,
                   uint32_t* length = nullptr) {
  const uint8_t* record = FindRecord(font, base, tag);
  if (!record)
    return nullptr;
  const uint32_t offset = U32(record + 8);
  const uint32_t table_length = U32(record + 12);
  if (offset > font.size() || table_length > font.size() - offset)
    return nullptr;
  if (length)
    *length = table_length;
  return font.data() + offset;
}

class SilentContext : public ots::OTSContext {
 public:
  void Message(int, const char*, ...) override {}
};

const uint32_t kTtcTag = OTS_TAG('t', 't', 'c', 'f');
const uint32_t kGaspTag = OTS_TAG('g', 'a', 's', 'p');

// The test font has a 16-byte gasp table whose last range sets behaviour
// 0x000f. The collections built below give the second font its own copy of
// that table, at its own offset, with a different behaviour.
const uint16_t kFontOneBehaviour = 0x0003;

class CollectionTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const char* path = std::getenv("OTS_TEST_FONT");
    ASSERT_NE(path, nullptr) << "OTS_TEST_FONT is not set";
    std::ifstream file(path, std::ios::binary);
    ASSERT_TRUE(file.good()) << "Can't read " << path;
    input.assign(std::istreambuf_iterator<char>(file),
                 std::istreambuf_iterator<char>());

    uint32_t length = 0;
    const uint8_t* gasp = FindTable(input, 0, kGaspTag, &length);
    ASSERT_TRUE(gasp);
    ASSERT_EQ(length, 16u);
    ASSERT_EQ(U16(gasp + 2), 3);           // numRanges
    ASSERT_EQ(U16(gasp + 14), 0x000f);     // behaviour of the last range
  }

  // Builds a two-font collection from |input|. Both fonts list the same
  // tables, except that the second font's gasp record points at its own copy
  // of the table, with kFontOneBehaviour in place of the last behaviour.
  void BuildCollection() {
    const uint16_t num_tables = U16(input.data() + 4);
    const uint32_t dir_size = 12 + 16 * num_tables;
    const uint32_t font0 = Round4(12 + 4 * 2);
    const uint32_t font1 = Round4(font0 + input.size());
    const uint32_t gasp1 = Round4(font1 + dir_size);

    collection.assign(Round4(gasp1 + 16), 0);
    WriteU32(collection.data(), kTtcTag);
    WriteU32(collection.data() + 4, 0x00010000);
    WriteU32(collection.data() + 8, 2);
    WriteU32(collection.data() + 12, font0);
    WriteU32(collection.data() + 16, font1);

    // The first font is the whole input font, with every table record moved
    // on by the size of the collection header.
    std::copy(input.begin(), input.end(), collection.begin() + font0);
    for (unsigned i = 0; i < num_tables; ++i) {
      uint8_t* record = collection.data() + font0 + 12 + i * 16;
      WriteU32(record + 8, U32(record + 8) + font0);
    }

    const uint8_t* gasp0_record = FindRecord(collection, font0, kGaspTag);
    ASSERT_TRUE(gasp0_record);
    const uint32_t gasp0 = U32(gasp0_record + 8);

    std::copy(collection.begin() + font0,
              collection.begin() + font0 + dir_size,
              collection.begin() + font1);
    uint8_t* gasp1_record = FindRecord(collection, font1, kGaspTag);
    ASSERT_TRUE(gasp1_record);
    WriteU32(gasp1_record + 8, gasp1);
    WriteU32(gasp1_record + 12, 16);
    std::copy(collection.begin() + gasp0, collection.begin() + gasp0 + 16,
              collection.begin() + gasp1);
    WriteU16(collection.data() + gasp1 + 14, kFontOneBehaviour);
  }

  bool Sanitize(const std::vector<uint8_t>& font) {
    SilentContext context;
    ots::ExpandingMemoryStream stream(font.size(), font.size() * 8);
    if (!context.Process(&stream, font.data(), font.size()))
      return false;
    const uint8_t* data = static_cast<const uint8_t*>(stream.get());
    output.assign(data, data + stream.Tell());
    return true;
  }

  // Behaviour of the last gasp range of font |index| of the sanitized
  // collection, or -1 if it cannot be read.
  int OutputBehaviour(unsigned index) {
    if (output.size() < 12 || U32(output.data()) != kTtcTag)
      return -1;
    if (index >= U32(output.data() + 8))
      return -1;
    const size_t base = U32(output.data() + 12 + index * 4);
    uint32_t length = 0;
    const uint8_t* gasp = FindTable(output, base, kGaspTag, &length);
    if (!gasp || length != 16)
      return -1;
    return U16(gasp + 14);
  }

  std::vector<uint8_t> input;
  std::vector<uint8_t> collection;
  std::vector<uint8_t> output;
};

// A table is shared between fonts of a collection only when the fonts point
// at the same table, not whenever they happen to use the same tag.
TEST_F(CollectionTest, KeepsEachFontsOwnTable) {
  ASSERT_NO_FATAL_FAILURE(BuildCollection());
  ASSERT_TRUE(Sanitize(collection));
  EXPECT_EQ(OutputBehaviour(0), 0x000f);
  EXPECT_EQ(OutputBehaviour(1), kFontOneBehaviour);
}

// Within one font a tag names one table, so a second record for a tag the
// directory already has is rejected.
TEST_F(CollectionTest, RejectsDuplicateTableTag) {
  uint8_t* record = FindRecord(input, 0, OTS_TAG('c', 'v', 't', ' '));
  ASSERT_TRUE(record);
  WriteU32(record, kGaspTag);
  EXPECT_FALSE(Sanitize(input));
}

}  // namespace
