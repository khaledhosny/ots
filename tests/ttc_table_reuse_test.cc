// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Regression test: in a TrueType Collection, a table of the second font
// that shares the input offset of a different table of the first font must
// not reuse the first font's serialized output record. Here the second
// font's 'gasp' record points at the first font's 'head' table (and is
// dropped, since the head bytes are not a valid gasp table); the sanitized
// second font used to gain a second 'head' record pointing into the first
// font, because serialized tables were cached by input offset alone.

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "opentype-sanitiser.h"
#include "ots-memory-stream.h"

namespace {

uint16_t U16(const uint8_t* p) { return (p[0] << 8) | p[1]; }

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

struct Record {
  std::string tag;
  uint32_t checksum;
  uint32_t offset;
  uint32_t length;
};

size_t Align4(size_t value) { return (value + 3) & ~size_t(3); }

std::vector<Record> ReadDirectory(const uint8_t* data, size_t dir_offset) {
  std::vector<Record> records;
  uint16_t num_tables = U16(data + dir_offset + 4);
  for (uint16_t i = 0; i < num_tables; ++i) {
    const uint8_t* p = data + dir_offset + 12 + 16 * i;
    records.push_back({std::string(reinterpret_cast<const char*>(p), 4),
                       U32(p + 4), U32(p + 8), U32(p + 12)});
  }
  return records;
}

}  // namespace

TEST(TtcTableReuseTest, DroppedTableAliasingEarlierHeadIsNotEmitted) {
  const char* path = std::getenv("OTS_TEST_FONT");
  ASSERT_NE(path, nullptr) << "OTS_TEST_FONT environment variable not set";
  std::ifstream f(path, std::ios::binary);
  ASSERT_TRUE(f.good());
  std::vector<uint8_t> font((std::istreambuf_iterator<char>(f)),
                            std::istreambuf_iterator<char>());
  ASSERT_GE(font.size(), 12u);

  std::vector<Record> tables = ReadDirectory(font.data(), 0);
  const Record* head = nullptr;
  for (const auto& table : tables) {
    if (table.tag == "head")
      head = &table;
  }
  ASSERT_NE(head, nullptr);

  // Build a two-font collection sharing all table data. The second font
  // gets its own copy of 'head', and its 'gasp' record is repointed at the
  // shared (first font's) 'head' table.
  const size_t num = tables.size();
  const size_t dir_a = 20;
  const size_t dir_b = dir_a + 12 + 16 * num;
  size_t offset = Align4(dir_b + 12 + 16 * num);
  std::map<std::string, size_t> shared;
  for (const auto& table : tables) {
    shared[table.tag] = offset;
    offset = Align4(offset + table.length);
  }
  const size_t head_copy = offset;
  offset = Align4(offset + head->length);

  std::vector<uint8_t> ttc(offset, 0);
  std::memcpy(ttc.data(), "ttcf", 4);
  WriteU32(ttc.data() + 4, 0x00010000);
  WriteU32(ttc.data() + 8, 2);
  WriteU32(ttc.data() + 12, dir_a);
  WriteU32(ttc.data() + 16, dir_b);

  auto write_directory = [&](size_t dir, bool second) {
    std::memcpy(ttc.data() + dir, font.data(), 12);
    for (size_t i = 0; i < num; ++i) {
      const Record& table = tables[i];
      size_t table_offset = shared[table.tag];
      uint32_t length = table.length;
      if (second && table.tag == "head") {
        table_offset = head_copy;
      } else if (second && table.tag == "gasp") {
        table_offset = shared["head"];
        length = head->length;
      }
      uint8_t* p = ttc.data() + dir + 12 + 16 * i;
      std::memcpy(p, table.tag.data(), 4);
      WriteU32(p + 4, table.checksum);
      WriteU32(p + 8, table_offset);
      WriteU32(p + 12, length);
    }
  };
  write_directory(dir_a, false);
  write_directory(dir_b, true);
  for (const auto& table : tables) {
    std::memcpy(ttc.data() + shared[table.tag], font.data() + table.offset,
                table.length);
  }
  std::memcpy(ttc.data() + head_copy, font.data() + head->offset,
              head->length);

  ots::OTSContext context;
  ots::ExpandingMemoryStream stream(ttc.size() + 1, ttc.size() * 8 + 1);
  ASSERT_TRUE(context.Process(&stream, ttc.data(), ttc.size()));
  const uint8_t* out = static_cast<const uint8_t*>(stream.get());

  ASSERT_EQ(std::string(reinterpret_cast<const char*>(out), 4), "ttcf");
  ASSERT_EQ(U32(out + 8), 2u);
  for (int font_index = 0; font_index < 2; ++font_index) {
    std::vector<Record> records =
        ReadDirectory(out, U32(out + 12 + 4 * font_index));
    std::set<std::string> tags;
    int head_count = 0;
    for (const auto& record : records) {
      EXPECT_TRUE(tags.insert(record.tag).second)
          << "duplicate '" << record.tag << "' record in output font "
          << font_index;
      if (record.tag == "head")
        ++head_count;
    }
    EXPECT_EQ(head_count, 1) << "output font " << font_index;
    if (font_index == 1) {
      // The invalid gasp table was dropped, not replaced by another table.
      EXPECT_EQ(tags.count("gasp"), 0u);
    }
  }
}
