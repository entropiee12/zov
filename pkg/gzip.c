/* SPDX-License-Identifier: GPL-3.0-only */
#include "gzip.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ARCHIVE_META_CAP (1024u * 1024u)
#define ARCHIVE_EXPANDED_CAP ((uint64_t)1073741824)
#define DEFLATE_WINDOW 32768u
#define DEFLATE_OUTPUT_CHUNK 16384u

typedef struct BitReader {
    FILE *file;
    uint32_t bits;
    unsigned have;
    int failed;
} BitReader;

typedef struct Huffman {
    unsigned short count[16];
    unsigned short symbol[288];
    unsigned short max_bits;
    unsigned short symbols;
} Huffman;

typedef struct InflateOutput {
    FILE *file;
    unsigned char window[DEFLATE_WINDOW];
    unsigned char chunk[DEFLATE_OUTPUT_CHUNK];
    size_t window_pos;
    size_t chunk_used;
    uint64_t total;
    uint64_t member_size;
    uint32_t member_crc;
    PkgError *error;
    int failed;
} InflateOutput;

static void archive_error(PkgError *error, PkgErrorCode code,
                          const char *message)
{
    if (!error)return;
    memset(error, 0, sizeof(*error));
    error->code = code;
    snprintf(error->message, sizeof(error->message), "%s", message);
}

static uint32_t crc32_byte(uint32_t crc, unsigned char byte)
{
    crc ^= byte;
    for (unsigned i = 0; i < 8; ++i)
        crc = (crc >> 1) ^ (0xedb88320u & (uint32_t)-(int32_t)(crc & 1u));
    return crc;
}

static int inflate_emit(InflateOutput *output, unsigned char byte)
{
    if (output->total >= ARCHIVE_EXPANDED_CAP) {
        archive_error(output->error, PKG_ERROR_VALUE,
                      "expanded archive exceeds the 1 GiB safety limit");
        output->failed = 1;
        return 0;
    }
    output->window[output->window_pos] = byte;
    output->window_pos = (output->window_pos + 1) & (DEFLATE_WINDOW - 1);
    output->chunk[output->chunk_used++] = byte;
    output->total++;
    output->member_size++;
    output->member_crc = crc32_byte(output->member_crc, byte);
    if (output->chunk_used == sizeof(output->chunk)) {
        if (fwrite(output->chunk, 1, output->chunk_used, output->file)
            != output->chunk_used) {
            archive_error(output->error, PKG_ERROR_IO,
                          "cannot write decompressed archive temporary file");
            output->failed = 1;
            return 0;
        }
        output->chunk_used = 0;
    }
    return 1;
}

static int inflate_flush(InflateOutput *output)
{
    if (output->chunk_used
        && fwrite(output->chunk, 1, output->chunk_used, output->file)
        != output->chunk_used) {
        archive_error(output->error, PKG_ERROR_IO,
                      "cannot write decompressed archive temporary file");
        output->failed = 1;
        return 0;
    }
    output->chunk_used = 0;
    return 1;
}

static unsigned read_bits(BitReader *reader, unsigned count)
{
    unsigned value;
    while (reader->have < count) {
        int next = fgetc(reader->file);
        if (next == EOF) {
            reader->failed = 1;
            return 0;
        }
        reader->bits |= (uint32_t)(unsigned char)next << reader->have;
        reader->have += 8;
    }
    value = (unsigned)(reader->bits & ((1u << count) - 1u));
    reader->bits >>= count;
    reader->have -= count;
    return value;
}

static void align_bits(BitReader *reader)
{
    unsigned skip = reader->have & 7u;
    if (skip)(void)read_bits(reader, skip);
}

static int huffman_build(Huffman *huffman, const unsigned char *lengths,
                         size_t symbol_count)
{
    unsigned short offsets[16];
    int left = 1;
    memset(huffman, 0, sizeof(*huffman));
    if (symbol_count > sizeof(huffman->symbol) / sizeof(huffman->symbol[0]))
        return 0;
    for (size_t symbol = 0; symbol < symbol_count; ++symbol) {
        if (lengths[symbol] > 15)return 0;
        huffman->count[lengths[symbol]]++;
        if (lengths[symbol] > huffman->max_bits)
            huffman->max_bits = lengths[symbol];
    }
    huffman->count[0] = 0;
    for (unsigned bits = 1; bits <= 15; ++bits) {
        left = (left << 1) - huffman->count[bits];
        if (left < 0)return 0;
    }
    if (!huffman->max_bits)return 1;
    offsets[1] = 0;
    for (unsigned bits = 1; bits < 15; ++bits)
        offsets[bits + 1] = (unsigned short)(offsets[bits]
                                             + huffman->count[bits]);
    for (size_t symbol = 0; symbol < symbol_count; ++symbol) {
        unsigned bits = lengths[symbol];
        if (bits)huffman->symbol[offsets[bits]++] = (unsigned short)symbol;
    }
    huffman->symbols = 0;
    for (unsigned bits = 1; bits <= 15; ++bits)
        huffman->symbols = (unsigned short)(huffman->symbols
                                            + huffman->count[bits]);
    return 1;
}

static int huffman_decode(BitReader *reader, const Huffman *huffman)
{
    unsigned code = 0, first = 0, index = 0;
    if (!huffman->max_bits)return -1;
    for (unsigned len = 1; len <= huffman->max_bits; ++len) {
        code |= read_bits(reader, 1);
        if (reader->failed)return -1;
        unsigned count = huffman->count[len];
        if (code >= first && code - first < count)
            return huffman->symbol[index + (code - first)];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}

static int fixed_trees(Huffman *literal, Huffman *distance)
{
    unsigned char literal_lengths[288], distance_lengths[32];
    for (unsigned i = 0; i <= 143; ++i)literal_lengths[i] = 8;
    for (unsigned i = 144; i <= 255; ++i)literal_lengths[i] = 9;
    for (unsigned i = 256; i <= 279; ++i)literal_lengths[i] = 7;
    for (unsigned i = 280; i <= 287; ++i)literal_lengths[i] = 8;
    memset(distance_lengths, 5, sizeof(distance_lengths));
    return huffman_build(literal, literal_lengths, 288)
           && huffman_build(distance, distance_lengths, 32);
}

static int dynamic_trees(BitReader *reader, Huffman *literal,
                         Huffman *distance)
{
    static const unsigned char order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    unsigned char code_lengths[19] = {0};
    unsigned char lengths[288 + 32] = {0};
    Huffman code_tree;
    unsigned hlit = read_bits(reader, 5) + 257;
    unsigned hdist = read_bits(reader, 5) + 1;
    unsigned hclen = read_bits(reader, 4) + 4;
    if (reader->failed || hlit > 286 || hdist > 32)return 0;
    for (unsigned i = 0; i < hclen; ++i)
        code_lengths[order[i]] = (unsigned char)read_bits(reader, 3);
    if (reader->failed || !huffman_build(&code_tree, code_lengths, 19))
        return 0;
    unsigned total = hlit + hdist;
    unsigned used = 0;
    while (used < total) {
        int symbol = huffman_decode(reader, &code_tree);
        if (symbol < 0)return 0;
        if (symbol <= 15) {
            lengths[used++] = (unsigned char)symbol;
        } else if (symbol == 16) {
            if (!used)return 0;
            unsigned repeat = read_bits(reader, 2) + 3;
            if (reader->failed || repeat > total - used)return 0;
            unsigned char previous = lengths[used - 1];
            while (repeat--)lengths[used++] = previous;
        } else if (symbol == 17) {
            unsigned repeat = read_bits(reader, 3) + 3;
            if (reader->failed || repeat > total - used)return 0;
            while (repeat--)lengths[used++] = 0;
        } else if (symbol == 18) {
            unsigned repeat = read_bits(reader, 7) + 11;
            if (reader->failed || repeat > total - used)return 0;
            while (repeat--)lengths[used++] = 0;
        } else {
            return 0;
        }
    }
    if (!lengths[256]
        || !huffman_build(literal, lengths, hlit)
        || !huffman_build(distance, lengths + hlit, hdist))return 0;
    return 1;
}

static int inflate_codes(BitReader *reader, InflateOutput *output,
                         const Huffman *literal, const Huffman *distance)
{
    static const unsigned short length_base[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27,
        31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static const unsigned char length_extra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
        2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static const unsigned short distance_base[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
        193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
        6145, 8193, 12289, 16385, 24577
    };
    static const unsigned char distance_extra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
        6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };
    for (;;) {
        int symbol = huffman_decode(reader, literal);
        if (symbol < 0)return 0;
        if (symbol < 256) {
            if (!inflate_emit(output, (unsigned char)symbol))return 0;
        } else if (symbol == 256) {
            return 1;
        } else if (symbol >= 257 && symbol <= 285) {
            unsigned index = (unsigned)symbol - 257;
            unsigned length = length_base[index]
                              + read_bits(reader, length_extra[index]);
            int dist_symbol = huffman_decode(reader, distance);
            if (reader->failed || dist_symbol < 0 || dist_symbol >= 30)
                return 0;
            unsigned dist_index = (unsigned)dist_symbol;
            unsigned back = distance_base[dist_index]
                            + read_bits(reader, distance_extra[dist_index]);
            if (reader->failed || !back || back > DEFLATE_WINDOW
                || back > output->member_size)return 0;
            while (length--) {
                unsigned char byte = output->window[(output->window_pos
                                                     - back)
                                                    & (DEFLATE_WINDOW - 1)];
                if (!inflate_emit(output, byte))return 0;
            }
        } else {
            return 0;
        }
    }
}

static int inflate_member(FILE *input, InflateOutput *output)
{
    BitReader reader;
    unsigned final = 0;
    output->window_pos = 0;
    output->member_size = 0;
    output->member_crc = 0xffffffffu;
    reader.file = input;
    reader.bits = 0;
    reader.have = 0;
    reader.failed = 0;
    while (!final) {
        unsigned type;
        final = read_bits(&reader, 1);
        type = read_bits(&reader, 2);
        if (reader.failed)return 0;
        if (type == 0) {
            align_bits(&reader);
            unsigned len = read_bits(&reader, 16);
            unsigned nlen = read_bits(&reader, 16);
            if (reader.failed || (len ^ 0xffffu) != nlen)return 0;
            while (len--) {
                unsigned byte = read_bits(&reader, 8);
                if (reader.failed || !inflate_emit(output, (unsigned char)byte))
                    return 0;
            }
        } else if (type == 1 || type == 2) {
            Huffman literal, distance;
            if ((type == 1 && !fixed_trees(&literal, &distance))
                || (type == 2 && !dynamic_trees(&reader, &literal, &distance))
                || !inflate_codes(&reader, output, &literal, &distance))
                return 0;
        } else {
            return 0;
        }
    }
    align_bits(&reader);
    if (reader.failed)return 0;
    return 1;
}

static int gzip_header_byte(FILE *input, uint32_t *crc, unsigned char *byte)
{
    int value = fgetc(input);
    if (value == EOF)return 0;
    *byte = (unsigned char)value;
    *crc = crc32_byte(*crc, *byte);
    return 1;
}

static int gzip_string(FILE *input, uint32_t *crc)
{
    unsigned char byte;
    for (size_t count = 0; count < ARCHIVE_META_CAP; ++count) {
        if (!gzip_header_byte(input, crc, &byte))return 0;
        if (!byte)return 1;
    }
    return 0;
}

int pkg_gzip_inflate(FILE *input, FILE *output, PkgError *error)
{
    InflateOutput sink;
    int members = 0;
    memset(&sink, 0, sizeof(sink));
    sink.file = output;
    sink.error = error;
    for (;;) {
        unsigned char fixed[10], byte;
        uint32_t header_crc = 0xffffffffu;
        int first = fgetc(input);
        if (first == EOF)break;
        fixed[0] = (unsigned char)first;
        header_crc = crc32_byte(header_crc, fixed[0]);
        for (size_t i = 1; i < sizeof(fixed); ++i)
            if (!gzip_header_byte(input, &header_crc, &fixed[i]))goto bad_header;
        if (fixed[0] != 0x1f || fixed[1] != 0x8b || fixed[2] != 8
            || (fixed[3] & 0xe0u))goto bad_header;
        unsigned flags = fixed[3];
        if (flags & 4u) {
            unsigned char lo, hi;
            if (!gzip_header_byte(input, &header_crc, &lo)
                || !gzip_header_byte(input, &header_crc, &hi))goto bad_header;
            unsigned extra = (unsigned)lo | ((unsigned)hi << 8);
            while (extra--)if (!gzip_header_byte(input, &header_crc, &byte))goto bad_header;
        }
        if ((flags & 8u) && !gzip_string(input, &header_crc))goto bad_header;
        if ((flags & 16u) && !gzip_string(input, &header_crc))goto bad_header;
        if (flags & 2u) {
            int lo = fgetc(input), hi = fgetc(input);
            unsigned expected, actual;
            if (lo == EOF || hi == EOF)goto bad_header;
            expected = (unsigned)(unsigned char)lo
                       | ((unsigned)(unsigned char)hi << 8);
            actual = (header_crc ^ 0xffffffffu) & 0xffffu;
            if (expected != actual)goto bad_header;
        }
        if (!inflate_member(input, &sink))goto bad_deflate;
        if (!inflate_flush(&sink))return 0;
        unsigned char trailer[8];
        if (fread(trailer, 1, sizeof(trailer), input) != sizeof(trailer))
            goto bad_trailer;
        uint32_t expected_crc = (uint32_t)trailer[0]
                                | ((uint32_t)trailer[1] << 8)
                                | ((uint32_t)trailer[2] << 16)
                                | ((uint32_t)trailer[3] << 24);
        uint32_t expected_size = (uint32_t)trailer[4]
                                 | ((uint32_t)trailer[5] << 8)
                                 | ((uint32_t)trailer[6] << 16)
                                 | ((uint32_t)trailer[7] << 24);
        if ((sink.member_crc ^ 0xffffffffu) != expected_crc
            || (uint32_t)sink.member_size != expected_size)goto bad_trailer;
        members++;
    }
    if (!members) {
        archive_error(error, PKG_ERROR_VALUE, "archive is not gzip data");
        return 0;
    }
    if (ferror(input)) {
        archive_error(error, PKG_ERROR_IO, "cannot read compressed archive");
        return 0;
    }
    return 1;
bad_header:
    archive_error(error, PKG_ERROR_VALUE, "invalid or unsupported gzip header");
    return 0;
bad_deflate:
    if (!sink.failed)
        archive_error(error, PKG_ERROR_VALUE, "invalid or unsupported DEFLATE stream");
    return 0;
bad_trailer:
    archive_error(error, PKG_ERROR_VALUE, "gzip checksum or size is invalid");
    return 0;
}

