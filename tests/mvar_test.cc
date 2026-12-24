// Copyright (c) 2026 The OTS Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "mvar.h"

#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "ots.h"

namespace {

class SilentContext : public ots::OTSContext {
 public:
  void Message(int, const char*, ...) override {}
};

void PutU16(std::vector<uint8_t>* data, size_t offset, uint16_t value) {
  (*data)[offset] = static_cast<uint8_t>(value >> 8);
  (*data)[offset + 1] = static_cast<uint8_t>(value & 0xff);
}

void PutU32(std::vector<uint8_t>* data, size_t offset, uint32_t value) {
  PutU16(data, offset, static_cast<uint16_t>(value >> 16));
  PutU16(data, offset + 2, static_cast<uint16_t>(value & 0xffff));
}

// An MVAR table with |record_count| value records of |record_size| bytes
// each, in a table of |length| bytes, with a minimal (empty) item
// variation store at |store_offset|.
std::vector<uint8_t> MakeMvar(uint16_t record_size, uint16_t record_count,
                              size_t length, size_t store_offset) {
  std::vector<uint8_t> data(length, 0);
  PutU16(&data, 0, 1);  // majorVersion
  PutU16(&data, 6, record_size);
  PutU16(&data, 8, record_count);
  PutU16(&data, 10, static_cast<uint16_t>(store_offset));
  for (unsigned i = 0; i < record_count; i++) {
    size_t offset = 12 + size_t(i) * record_size;
    if (offset + 8 <= length) {
      // Increasing tags, as required for value records.
      PutU32(&data, offset, 0x61000000u + i);
    }
  }
  if (store_offset + 12 <= length) {
    PutU16(&data, store_offset, 1);       // format
    PutU32(&data, store_offset + 2, 8);   // variationRegionListOffset
    // itemVariationDataCount, axisCount and regionCount are all zero.
  }
  return data;
}

class MvarTest : public ::testing::Test {
 protected:
  MvarTest() : font(&file) {
    file.context = &context;
  }

  // Parse returns true even for a dropped table; whether the table is
  // kept is reported by ShouldSerialize.
  bool Keeps(const std::vector<uint8_t>& data) {
    ots::OpenTypeMVAR mvar(&font, OTS_TAG_MVAR);
    EXPECT_TRUE(mvar.Parse(data.data(), data.size()));
    return mvar.ShouldSerialize();
  }

  SilentContext context;
  ots::FontFile file;
  ots::Font font;
};

TEST_F(MvarTest, KeepsValidTable) {
  EXPECT_TRUE(Keeps(MakeMvar(8, 1, 32, 20)));
}

TEST_F(MvarTest, KeepsRecordWithExtraFields) {
  // A 16-byte record: the eight defined bytes plus eight extra.
  EXPECT_TRUE(Keeps(MakeMvar(16, 1, 40, 28)));
}

TEST_F(MvarTest, KeepsTwoRecords) {
  EXPECT_TRUE(Keeps(MakeMvar(8, 2, 40, 28)));
}

TEST_F(MvarTest, KeepsEmptyTable) {
  EXPECT_TRUE(Keeps(MakeMvar(0, 0, 12, 0)));
}

TEST_F(MvarTest, DropsTruncatedRecord) {
  // The record declares a 100-byte stride, but the table ends at 32
  // bytes; only the first eight bytes of the record are present.
  EXPECT_FALSE(Keeps(MakeMvar(100, 1, 32, 20)));
}

TEST_F(MvarTest, DropsTruncatedSecondRecord) {
  // Both records' defined fields are present, but the second record's
  // 32-byte stride runs past the end of the 64-byte table.
  EXPECT_FALSE(Keeps(MakeMvar(32, 2, 64, 52)));
}

TEST_F(MvarTest, DropsRecordTruncatedByOneByte) {
  // 12 + 21 = 33, one byte beyond the 32-byte table.
  EXPECT_FALSE(Keeps(MakeMvar(21, 1, 32, 20)));
}

}  // namespace
