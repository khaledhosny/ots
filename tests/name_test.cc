// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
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

// Returns the string bytes of the first name record with the given platform
// and name ID, and its length in |length|.
uint8_t* FindNameString(std::vector<uint8_t>& font, uint16_t platform_id,
                        uint16_t name_id, uint16_t* length) {
  uint32_t table_length = 0;
  uint8_t* name = FindTable(font, OTS_TAG('n', 'a', 'm', 'e'), &table_length);
  if (!name || table_length < 6)
    return nullptr;
  const uint16_t count = U16(name + 2);
  const uint16_t storage = U16(name + 4);
  if (6 + count * 12u > table_length)
    return nullptr;
  for (unsigned i = 0; i < count; ++i) {
    const uint8_t* record = name + 6 + i * 12;
    if (U16(record) != platform_id || U16(record + 6) != name_id)
      continue;
    const uint16_t string_length = U16(record + 8);
    const uint16_t offset = U16(record + 10);
    if (storage + offset + string_length > table_length)
      return nullptr;
    *length = string_length;
    return name + storage + offset;
  }
  return nullptr;
}

std::string Utf16Be(const std::string& ascii) {
  std::string utf16;
  for (char c : ascii) {
    utf16.push_back('\0');
    utf16.push_back(c);
  }
  return utf16;
}

class SilentContext : public ots::OTSContext {
 public:
  void Message(int, const char*, ...) override {}
};

// The test font carries the PostScript name "EvenOddTTa" twice, as Macintosh
// (1, 0, 0) and as Windows (3, 1, 1033) UTF-16BE.
class NameTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const char* path = std::getenv("OTS_TEST_FONT");
    ASSERT_NE(path, nullptr) << "OTS_TEST_FONT is not set";
    std::ifstream file(path, std::ios::binary);
    ASSERT_TRUE(file.good()) << "Can't read " << path;
    input.assign(std::istreambuf_iterator<char>(file),
                 std::istreambuf_iterator<char>());

    uint16_t length = 0;
    mac = FindNameString(input, 1, 6, &length);
    ASSERT_TRUE(mac);
    ASSERT_EQ(length, 10);
    win = FindNameString(input, 3, 6, &length);
    ASSERT_TRUE(win);
    ASSERT_EQ(length, 20);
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

  std::string OutputName(uint16_t platform_id) {
    uint16_t length = 0;
    const uint8_t* text = FindNameString(output, platform_id, 6, &length);
    if (!text)
      return std::string();
    return std::string(reinterpret_cast<const char*>(text), length);
  }

  std::vector<uint8_t> input;
  std::vector<uint8_t> output;
  uint8_t* mac = nullptr;
  uint8_t* win = nullptr;
};

TEST_F(NameTest, KeepsValidPostScriptName) {
  ASSERT_TRUE(Sanitize());
  EXPECT_EQ(OutputName(1), std::string("EvenOddTTa"));
  EXPECT_EQ(OutputName(3), Utf16Be("EvenOddTTa"));
}

TEST_F(NameTest, ReplacesDisallowedByteInUtf16Name) {
  win[9] = ' ';  // the fifth code unit becomes U+0020
  ASSERT_TRUE(Sanitize());
  EXPECT_EQ(OutputName(3), Utf16Be("Even_ddTTa"));
}

TEST_F(NameTest, ReplacesNulInUtf16Name) {
  win[9] = '\0';  // the fifth code unit becomes U+0000
  ASSERT_TRUE(Sanitize());
  EXPECT_EQ(OutputName(3), Utf16Be("Even_ddTTa"));
}

TEST_F(NameTest, ReplacesNulInMacName) {
  mac[4] = '\0';
  ASSERT_TRUE(Sanitize());
  EXPECT_EQ(OutputName(1), std::string("Even_ddTTa"));
}

TEST_F(NameTest, ReplacesNonAsciiByteInMacName) {
  mac[4] = 0xe9;
  ASSERT_TRUE(Sanitize());
  EXPECT_EQ(OutputName(1), std::string("Even_ddTTa"));
}

}  // namespace
