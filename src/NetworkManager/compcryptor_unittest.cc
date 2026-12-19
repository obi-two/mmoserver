// Tests for CompCryptor's zlib streams (KNOWN_ISSUES #74): they are set up
// once and reset per packet, so a failed decompress must not break the next.

#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "NetworkManager/CompCryptor.h"

namespace {

std::vector<int8> Payload(int seed)
{
    std::string text;
    for (int i = 0; i < 40; ++i)
        text += "move " + std::to_string(seed * 100 + i) + " mos_eisley; ";
    return std::vector<int8>(text.begin(), text.end());
}

TEST(CompCryptorTest, RoundTripsManyPackets)
{
    CompCryptor cryptor;
    for (int n = 0; n < 50; ++n) {
        std::vector<int8> in = Payload(n);
        std::vector<int8> packed(2048), out(2048);

        int packedLen = cryptor.Compress(in.data(), in.size(), packed.data(), packed.size());
        ASSERT_GT(packedLen, 0);
        ASSERT_LT(packedLen, static_cast<int>(in.size()));
        EXPECT_EQ('x', packed[0]);

        int outLen = cryptor.Decompress(packed.data(), packedLen, out.data(), out.size());
        ASSERT_EQ(static_cast<int>(in.size()), outLen);
        EXPECT_EQ(0, std::memcmp(in.data(), out.data(), in.size()));
    }
}

TEST(CompCryptorTest, BadDataDoesNotBreakTheNextPacket)
{
    CompCryptor cryptor;
    std::vector<int8> out(2048);

    // Uncompressed data that happens to start with 'x', like a packet whose
    // sequence number is 0x78xx.
    int8 junk[] = {'x', 0x12, 0x00, 0x05, 0x01, 0x02};
    for (int i = 0; i < 1000; ++i)
        EXPECT_EQ(0, cryptor.Decompress(junk, sizeof(junk), out.data(), out.size()));

    std::vector<int8> in = Payload(7);
    std::vector<int8> packed(2048);
    int packedLen = cryptor.Compress(in.data(), in.size(), packed.data(), packed.size());
    ASSERT_GT(packedLen, 0);
    int outLen = cryptor.Decompress(packed.data(), packedLen, out.data(), out.size());
    ASSERT_EQ(static_cast<int>(in.size()), outLen);
    EXPECT_EQ(0, std::memcmp(in.data(), out.data(), in.size()));
}

TEST(CompCryptorTest, NotCompressedWhenItWouldGrow)
{
    CompCryptor cryptor;
    int8 tiny[] = {0x01, 0x02, 0x03};
    std::vector<int8> packed(64);
    EXPECT_EQ(0, cryptor.Compress(tiny, sizeof(tiny), packed.data(), packed.size()));
}

}  // namespace
