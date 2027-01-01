// Copyright (c) 2027 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdarg>
#include <cstdint>
#include <cstdio>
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

void WriteU32(uint8_t* p, uint32_t value) {
  p[0] = value >> 24;
  p[1] = (value >> 16) & 0xff;
  p[2] = (value >> 8) & 0xff;
  p[3] = value & 0xff;
}

// Collects the formatted messages, one per line. MSGFUNC_FMT_ATTR is not needed
// here, but embedders use it like this and it has to keep compiling.
class MessageContext : public ots::OTSContext {
 public:
  void Message(int, const char* format, ...) MSGFUNC_FMT_ATTR override {
    char buffer[256];
    va_list va;
    va_start(va, format);
    std::vsnprintf(buffer, sizeof(buffer), format, va);
    va_end(va);
    messages += buffer;
    messages += '\n';
  }

  std::string messages;
};

class MessageTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const char* path = std::getenv("OTS_TEST_FONT");
    ASSERT_NE(path, nullptr) << "OTS_TEST_FONT is not set";
    std::ifstream file(path, std::ios::binary);
    ASSERT_TRUE(file.good()) << "Can't read " << path;
    input.assign(std::istreambuf_iterator<char>(file),
                 std::istreambuf_iterator<char>());
    ASSERT_GE(input.size(), 12u);
  }

  // Points the cvt table at |length| zero bytes appended to the font.
  bool ReplaceCvt(uint32_t length) {
    input.resize((input.size() + 3) & ~static_cast<size_t>(3));
    const uint32_t offset = input.size();
    input.resize(offset + ((length + 3) & ~3u));
    const uint16_t num_tables = U16(input.data() + 4);
    for (unsigned i = 0; i < num_tables; ++i) {
      uint8_t* record = input.data() + 12 + i * 16;
      if (U32(record) == OTS_TAG('c', 'v', 't', ' ')) {
        WriteU32(record + 8, offset);
        WriteU32(record + 12, length);
        return true;
      }
    }
    return false;
  }

  std::string Sanitize() {
    MessageContext context;
    ots::ExpandingMemoryStream stream(input.size(), input.size() * 8);
    EXPECT_FALSE(context.Process(&stream, input.data(), input.size()));
    return context.messages;
  }

  std::vector<uint8_t> input;
};

TEST_F(MessageTest, ReportsLengthOfOversizedCvt) {
  ASSERT_TRUE(ReplaceCvt(128 * 1024));
  const std::string messages = Sanitize();
  EXPECT_NE(messages.find("cvt : Length (131072) > 120K\n"), std::string::npos)
      << messages;
}

TEST_F(MessageTest, ReportsLengthOfUnevenCvt) {
  ASSERT_TRUE(ReplaceCvt(101));
  const std::string messages = Sanitize();
  EXPECT_NE(messages.find("cvt : Uneven table length (101)\n"),
            std::string::npos)
      << messages;
}

}  // namespace
