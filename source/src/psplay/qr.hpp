// PS Play 3.0 - Minimal QR encoder (byte mode, ECC level M, versions 1-10).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace psplay
{

// Encodes `text` as a QR symbol. Returns the module matrix size (21 + 4*(v-1))
// or 0 on failure. modules[y*size+x] is 1 for dark.
inline int qr_encode(const char *text, std::vector<std::uint8_t> &modules)
{
    modules.clear();
    if (!text)
        return 0;
    const int len = static_cast<int>(std::strlen(text));
    if (len > 200)
        return 0;

    // ECC level M tables, versions 1..10.
    static const int kEccPerBlock[10] = {10, 16, 26, 18, 24, 16, 18, 22, 22, 26};
    static const int kNumBlocks[10] = {1, 1, 1, 2, 2, 4, 4, 4, 5, 5};
    static const int kRawCodewords[10] = {26, 44, 70, 100, 134, 172, 196, 242, 292, 346};

    // pick version
    int version = 0;
    int data_codewords = 0;
    for (int v = 1; v <= 10; ++v)
    {
        const int raw = kRawCodewords[v - 1];
        const int dc = raw - kEccPerBlock[v - 1] * kNumBlocks[v - 1];
        const int header_bits = v <= 9 ? 16 : 20; // mode(4) + count(8/16)
        if (dc * 8 - header_bits - 4 >= len * 8)
        {
            version = v;
            data_codewords = dc;
            break;
        }
    }
    if (!version)
        return 0;

    const int num_blocks = kNumBlocks[version - 1];
    const int ecc_len = kEccPerBlock[version - 1];
    const int raw = kRawCodewords[version - 1];

    // ---- bit stream: mode 0100, count, data, terminator, pad ----
    std::vector<std::uint8_t> data(static_cast<std::size_t>(data_codewords), 0);
    int bitpos = 0;
    auto put_bits = [&](std::uint32_t value, int count) {
        for (int i = count - 1; i >= 0; --i)
        {
            if (bitpos / 8 < data_codewords)
            {
                data[static_cast<std::size_t>(bitpos / 8)] |=
                    static_cast<std::uint8_t>(((value >> i) & 1u) << (7 - bitpos % 8));
            }
            ++bitpos;
        }
    };
    put_bits(0x4, 4);
    put_bits(static_cast<std::uint32_t>(len), version <= 9 ? 8 : 16);
    for (int i = 0; i < len; ++i)
        put_bits(static_cast<std::uint8_t>(text[i]), 8);
    put_bits(0, 4);
    while (bitpos % 8)
        put_bits(0, 1);
    bool pad = false;
    while (bitpos / 8 < data_codewords)
    {
        put_bits(pad ? 0x11 : 0xEC, 8);
        pad = !pad;
    }

    // ---- Reed-Solomon over GF(256), poly 0x11D ----
    std::uint8_t gf_exp[512], gf_log[256];
    int x = 1;
    for (int i = 0; i < 255; ++i)
    {
        gf_exp[i] = static_cast<std::uint8_t>(x);
        gf_log[x] = static_cast<std::uint8_t>(i);
        x <<= 1;
        if (x & 0x100)
            x ^= 0x11D;
    }
    for (int i = 255; i < 512; ++i)
        gf_exp[i] = gf_exp[i - 255];
    auto gf_mul = [&](int a, int b) {
        return (a && b) ? gf_exp[gf_log[a] + gf_log[b]] : std::uint8_t(0);
    };
    // generator polynomial, gen[j] = coefficient of x^j (leading gen[ecc_len]=1)
    std::vector<std::uint8_t> gen(static_cast<std::size_t>(ecc_len) + 1, 0);
    gen[0] = 1;
    int degree = 0;
    for (int i = 0; i < ecc_len; ++i)
    {
        gen[degree + 1] = 1;
        for (int j = degree; j > 0; --j)
            gen[j] = gf_mul(gen[j], gf_exp[i]) ^ gen[j - 1];
        gen[0] = gf_mul(gen[0], gf_exp[i]);
        ++degree;
    }

    auto rs_remainder = [&](const std::uint8_t *in, int in_len, std::uint8_t *out) {
        std::vector<std::uint8_t> rem(static_cast<std::size_t>(ecc_len), 0);
        for (int i = 0; i < in_len; ++i)
        {
            const std::uint8_t factor = in[i] ^ rem[0];
            std::move(rem.begin() + 1, rem.end(), rem.begin());
            rem[ecc_len - 1] = 0;
            if (factor)
                for (int j = 0; j < ecc_len; ++j)
                    rem[j] ^= gf_mul(gen[ecc_len - 1 - j], factor);
        }
        std::memcpy(out, rem.data(), static_cast<std::size_t>(ecc_len));
    };

    // ---- split into blocks, compute ecc, interleave ----
    const int num_short = num_blocks - raw % num_blocks;
    const int short_data = raw / num_blocks - ecc_len;
    std::vector<std::uint8_t> blocks_data[8];
    std::vector<std::uint8_t> blocks_ecc[8];
    int off = 0;
    for (int b = 0; b < num_blocks; ++b)
    {
        const int dl = short_data + (b >= num_short ? 1 : 0);
        blocks_data[b].assign(data.begin() + off, data.begin() + off + dl);
        off += dl;
        blocks_ecc[b].resize(static_cast<std::size_t>(ecc_len));
        rs_remainder(blocks_data[b].data(), dl, blocks_ecc[b].data());
    }
    std::vector<std::uint8_t> codewords;
    codewords.reserve(static_cast<std::size_t>(raw));
    for (int i = 0; i < short_data + 1; ++i)
        for (int b = 0; b < num_blocks; ++b)
            if (i < static_cast<int>(blocks_data[b].size()))
                codewords.push_back(blocks_data[b][static_cast<std::size_t>(i)]);
    for (int i = 0; i < ecc_len; ++i)
        for (int b = 0; b < num_blocks; ++b)
            codewords.push_back(blocks_ecc[b][static_cast<std::size_t>(i)]);

    // ---- matrix ----
    const int size = 21 + 4 * (version - 1);
    std::vector<std::uint8_t> mod(static_cast<std::size_t>(size * size), 0);
    std::vector<std::uint8_t> reserved(static_cast<std::size_t>(size * size), 0);
    auto set = [&](int cx, int cy, std::uint8_t v) {
        mod[static_cast<std::size_t>(cy * size + cx)] = v;
        reserved[static_cast<std::size_t>(cy * size + cx)] = 1;
    };
    auto finder = [&](int fx, int fy) {
        for (int dy = -1; dy <= 7; ++dy)
            for (int dx = -1; dx <= 7; ++dx)
            {
                const int px = fx + dx, py = fy + dy;
                if (px < 0 || py < 0 || px >= size || py >= size)
                    continue;
                const bool dark = (dx >= 0 && dx <= 6 && dy >= 0 && dy <= 6) &&
                                  (dx == 0 || dx == 6 || dy == 0 || dy == 6 ||
                                   (dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4));
                set(px, py, dark ? 1 : 0);
            }
    };
    finder(0, 0);
    finder(size - 7, 0);
    finder(0, size - 7);
    // timing
    for (int i = 8; i < size - 8; ++i)
    {
        set(6, i, i % 2 == 0 ? 1 : 0);
        set(i, 6, i % 2 == 0 ? 1 : 0);
    }
    // alignment patterns
    static const int kAlign[10][3] = {{0, 0, 0},  {6, 18, 0}, {6, 22, 0}, {6, 26, 0}, {6, 30, 0},
                                      {6, 34, 0}, {6, 22, 38}, {6, 24, 42}, {6, 26, 46}, {6, 28, 50}};
    const int *apos = kAlign[version - 1];
    const int anum = version == 1 ? 0 : (version <= 6 ? 2 : 3);
    for (int i = 0; i < anum; ++i)
        for (int j = 0; j < anum; ++j)
        {
            const int cx = apos[i], cy = apos[j];
            if ((cx == 6 && cy == 6) || (cx == 6 && cy == size - 7) ||
                (cx == size - 7 && cy == 6))
                continue;
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx)
                    set(cx + dx, cy + dy,
                        (std::max(std::abs(dx), std::abs(dy)) != 1) ? 1 : 0);
        }
    // dark module + format reservations
    set(8, size - 8, 1);
    // reserve format info areas (both copies) before placing data
    for (int i = 0; i <= 8; ++i)
    {
        if (i != 6)
        {
            reserved[static_cast<std::size_t>(i * size + 8)] = 1; // col 8, top-left
            reserved[static_cast<std::size_t>(8 * size + i)] = 1; // row 8, top-left
        }
    }
    for (int i = 0; i < 8; ++i)
    {
        reserved[static_cast<std::size_t>((size - 1 - i) * size + 8)] = 1; // col 8, bottom-left
        reserved[static_cast<std::size_t>(8 * size + (size - 1 - i))] = 1; // row 8, top-right
    }

    // ---- place data in zigzag, mask 0: (x+y)%2==0 ----
    int bit_index = 0;
    const int total_bits = raw * 8;
    for (int right = size - 1; right >= 1; right -= 2)
    {
        if (right == 6)
            right = 5;
        for (int vert = 0; vert < size; ++vert)
        {
            const int y = ((right + 1) & 2) == 0 ? size - 1 - vert : vert;
            for (int j = 0; j < 2; ++j)
            {
                const int cx = right - j;
                const std::size_t idx = static_cast<std::size_t>(y * size + cx);
                if (reserved[idx])
                    continue;
                std::uint8_t bit = 0;
                if (bit_index < total_bits)
                    bit = (codewords[static_cast<std::size_t>(bit_index / 8)] >>
                           (7 - bit_index % 8)) & 1;
                ++bit_index;
                if (((cx + y) & 1) == 0)
                    bit ^= 1; // mask 0
                mod[idx] = bit;
            }
        }
    }

    // ---- format info: ECC M (00), mask 0 ----
    auto bch_format = [](int value) {
        int rem = value;
        for (int i = 0; i < 10; ++i)
        {
            rem = (rem << 1) ^ ((rem >> 9) * 0x537);
        }
        return ((value << 10) | (rem & 0x3FF)) ^ 0x5412;
    };
    const int format = bch_format(0x0); // M, mask 0
    for (int i = 0; i <= 5; ++i)
        set(8, i, (format >> i) & 1);
    set(8, 7, (format >> 6) & 1);
    set(8, 8, (format >> 7) & 1);
    set(7, 8, (format >> 8) & 1);
    for (int i = 9; i < 15; ++i)
        set(14 - i, 8, (format >> i) & 1);
    for (int i = 0; i < 8; ++i)
        set(size - 1 - i, 8, (format >> i) & 1);
    for (int i = 8; i < 15; ++i)
        set(8, size - 15 + i, (format >> i) & 1);

    modules = std::move(mod);
    return size;
}

} // namespace psplay
