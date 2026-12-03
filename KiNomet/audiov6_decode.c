#include "audiov6_decode.h"
#include "kvc1_decode.h"
#include <string.h>

// Unaligned-safe little-endian header reads, same byte-wise style as
// kvc1_decode.c's own rd16/rd32 helpers (used here for the chunk headers,
// which sit between LZ77 payloads of caller-chosen length -- no reason to
// assume word alignment there even though in practice this format's
// 4-byte-padding keeps them aligned).
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int audiov6_reader_init(audiov6_reader_t *rd, const uint8_t *payload, uint32_t size,
                        uint8_t *buf, uint32_t bufsize) {
    if (bufsize < AUDIOV6_CHUNK_CAP || size < 28) {
        return AUDIOV6_ERR_BUFFER;
    }
    memset(rd, 0, sizeof(*rd));
    rd->file = payload;
    rd->size = size;
    memcpy(rd->codebook3, payload, 8);
    memcpy(rd->codebook4, payload + 8, 16);
    rd->n_samples = rd32(payload + 24);
    rd->p = payload + 28;
    rd->valpred = 0;
    rd->samples_done = 0;
    rd->scratch = buf;
    rd->scratch_size = bufsize;
    rd->chunk_samples_left = 0;
    rd->codes_left_in_word = 0;
    rd->word_pos = 0;
    return AUDIOV6_OK;
}

// Decompresses the next chunk into rd->scratch and points the bit-reader at
// it. Returns 1 on success, 0 at genuine end of stream, or a negative
// AUDIOV6_ERR_* if the chunk header/lengths don't fit what's left of the
// file or the scratch buffer -- either way the caller treats "not 1" as
// "no more samples available", per audiov6_decode's own contract.
static int refill_chunk(audiov6_reader_t *rd) {
    if (rd->samples_done >= rd->n_samples) {
        return 0;
    }
    if (rd->p + 12 > rd->file + rd->size) {
        return AUDIOV6_ERR_CORRUPT;
    }
    uint8_t tag = rd->p[0];
    uint8_t width = rd->p[1];
    // rd->p[2], rd->p[3] = reserved, currently unused.
    uint32_t n_samples_chunk = rd32(rd->p + 4);
    uint32_t comp_len = rd32(rd->p + 8);
    const uint8_t *chunk_payload = rd->p + 12;

    if (width != 3 && width != 4) {
        return AUDIOV6_ERR_CORRUPT;
    }
    if (chunk_payload + comp_len > rd->file + rd->size) {
        return AUDIOV6_ERR_CORRUPT;
    }

    uint32_t codes_per_word = (width == 3) ? 10u : 8u;
    uint32_t dec_len = ((n_samples_chunk + codes_per_word - 1) / codes_per_word) * 4u;
    if (dec_len > rd->scratch_size) {
        return AUDIOV6_ERR_BUFFER;
    }

    // Same decompressor KVC1 video chunks already use: tag 0 is a straight
    // copy (the encoder gives up on LZ77 when it doesn't help), tag 1 is
    // BIOS-compatible LZ77 (GBA_LZDECOMP on hardware, a verified software
    // port everywhere else).
    kvc1_decompress_stream(tag, chunk_payload, rd->scratch, dec_len);

    // Next chunk header starts after this one's payload, rounded up to a
    // 4-byte boundary (the encoder pads with zero bytes to get there).
    rd->p = chunk_payload + ((comp_len + 3u) & ~3u);

    rd->width = width;
    rd->chunk_samples_left = n_samples_chunk;
    rd->word_pos = 0;
    rd->codes_left_in_word = 0;
    return 1;
}

int audiov6_decode(audiov6_reader_t *rd, int nsamples, int8_t *dst) {
    int produced = 0;
    while (produced < nsamples) {
        if (rd->chunk_samples_left == 0) {
            if (refill_chunk(rd) != 1) {
                break;
            }
        }
        if (rd->codes_left_in_word == 0) {
            if (rd->word_pos + 4 > rd->scratch_size) {
                break; // corrupt chunk length vs scratch contents -- stop here
            }
            // Direct aligned word load, same convention adpcm3_decode.c
            // already relies on for its packed-code words: word_pos is
            // always a multiple of 4 (every increment below is exactly 4),
            // and the scratch buffer is required to be 4-byte aligned by
            // audiov6_reader_init's contract.
            rd->word = *(const uint32_t *)(rd->scratch + rd->word_pos);
            rd->word_pos += 4;
            rd->codes_left_in_word = (rd->width == 3) ? 10u : 8u;
        }

        uint32_t mask = (rd->width == 3) ? 0x7u : 0xFu;
        uint8_t code = (uint8_t)(rd->word & mask);
        rd->word >>= rd->width;
        rd->codes_left_in_word--;

        const int8_t *cb = (rd->width == 3) ? rd->codebook3 : rd->codebook4;
        int v = (int)rd->valpred + (int)cb[code];
        if (v < -128) v = -128;
        else if (v > 127) v = 127;
        rd->valpred = (int8_t)v;

        dst[produced++] = rd->valpred;
        rd->chunk_samples_left--;
        rd->samples_done++;
    }
    return produced;
}
