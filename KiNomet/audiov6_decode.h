#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// AudioV6 ("delta-VQ"): see KinoMetGUI/kvc1_tools/audiov6_encoder.py's module
// docstring for the full design and the Python reference prototype this was
// checked bit-exact against before being written here (same practice as
// adpcm_decode.c/adpcm3_decode.c).
//
// AudioV4/V5's ADPCM uses one fixed, generic step table for every clip.
// This instead trains a small (8- or 16-entry) codebook of actual delta
// values per clip via a 1D Lloyd-Max quantizer -- the same tool KVC1 video
// already uses for its greyscale palette, just on scalar audio deltas
// instead of 3D pixel blocks -- so the codebook fits THIS clip's real
// distribution instead of a one-size-fits-all geometric ladder. Decode per
// sample is actually cheaper than ADPCM: no adaptive step-table index to
// track, just code -> codebook lookup -> add -> clamp.
//
// On top of that, every chunk of samples is additionally BIOS-LZ77
// compressed, reusing kvc1_decode.h's kvc1_decompress_stream -- the same
// decompressor KVC1 video chunks already use on real hardware (GBA_LZDECOMP,
// swi 0x11). Plain ADPCM can't benefit from this at all, since every sample
// costs the same bits whether or not the signal repeats. The encoder picks,
// per chunk, whichever of the two codebook widths (3-bit/8-level or
// 4-bit/16-level) compresses smaller after LZ77, and tags the chunk with
// its choice -- see RenderAudio.cs/audiov6_encoder.py.
//
// Wire format (payload immediately follows the usual 20-byte AudioHeader --
// see AudioHandler.h -- read by AudioV6's constructor same as AudioV4/V5):
//   offset  0  int8  codebook3[8]    whole-clip-trained 3-bit delta table
//   offset  8  int8  codebook4[16]   whole-clip-trained 4-bit delta table
//   offset 24  u32   n_samples       total PCM samples in the stream
//   offset 28  chunks until n_samples is covered:
//     u8  tag              0 = stored, 1 = BIOS LZ77 (kvc1_decompress_stream)
//     u8  width             3 or 4 -- which codebook/packing this chunk uses
//     u16 reserved          = 0
//     u32 n_samples_chunk
//     u32 comp_len          payload bytes immediately following; the next
//                            chunk's header starts at a 4-byte-aligned
//                            offset after that (0-3 pad bytes)
//     payload[comp_len]     decodes (kvc1_decompress_stream) to exactly
//                            ceil(n_samples_chunk / codes_per_word) * 4
//                            bytes, codes_per_word = 10 (width 3) or 8
//                            (width 4) -- see below.
//
// Codes are packed LSB-first into little-endian 32-bit words once
// decompressed, same convention as adpcm3_decode.h's AudioV5: 3-bit codes
// are 10-per-word (30 bits used, top 2 always zero -- see adpcm3_decode.c's
// comment for why), 4-bit codes are 8-per-word (plain nibbles, all 32 bits
// used). A short final group in a chunk is zero-padded by the encoder, same
// as AudioV5.

// Decoded (post-LZ77, pre-unpack) bytes per chunk the scratch buffer must
// hold. Matches AudioV4/V5's existing 0x1000-byte per-codec output buffers
// in spirit; chosen to keep EWRAM use modest while still giving BIOS LZ77
// enough of a window to find repeats (silence, held notes, loops).
#define AUDIOV6_CHUNK_CAP 4096u

#define AUDIOV6_OK           0
#define AUDIOV6_ERR_BUFFER  -1
#define AUDIOV6_ERR_CORRUPT -2

// Self-contained decode cursor: file position, both codebooks, and the
// running predictor state all live here (unlike adpcm_state_t, which is
// deliberately tiny and kept separate -- this codec already needs the
// bulkier per-stream bookkeeping a chunked/LZ77'd format requires, so
// there's nothing saved by splitting it the same way).
typedef struct {
    const uint8_t *file;   // whole AudioV6 payload, starting at codebook3
    uint32_t size;
    const uint8_t *p;      // next chunk header to read
    int8_t codebook3[8];
    int8_t codebook4[16];
    uint32_t n_samples;    // total samples in the stream
    uint32_t samples_done; // total samples decoded so far
    int8_t valpred;        // last reconstructed sample, carried across calls

    uint8_t *scratch;        // caller-owned, >= AUDIOV6_CHUNK_CAP, 4-byte aligned
    uint32_t scratch_size;
    uint32_t word_pos;       // byte offset of the next word to read from scratch
    uint32_t codes_left_in_word;
    uint32_t word;           // current word being drained of codes
    uint8_t  width;          // 3 or 4, for the chunk currently sitting in scratch
    uint32_t chunk_samples_left; // samples left undecoded in the current chunk
} audiov6_reader_t;

// buf must be >= AUDIOV6_CHUNK_CAP bytes and 4-byte aligned (the GBA BIOS
// LZ77 call writes words). payload/size is everything after the AudioHeader
// (src->data/src->compressedlength from AudioV6's constructor).
int audiov6_reader_init(audiov6_reader_t *rd, const uint8_t *payload, uint32_t size,
                        uint8_t *buf, uint32_t bufsize);

// Decodes up to `nsamples` signed 8-bit PCM samples into dst, refilling
// (decompressing) chunks from the file as needed. Returns how many were
// actually produced; 0 means the stream is exhausted. A chunk boundary
// mid-request is invisible to the caller, same contract as
// adpcm_decode/adpcm3_decode -- those two never error out, so neither
// does this: a malformed/truncated stream just stops decoding early
// (returns fewer than requested, same as reaching genuine end of stream)
// rather than returning a negative error code, since there's nothing
// useful the GBA-side caller could do with one in the middle of the
// per-frame audio pump anyway.
int audiov6_decode(audiov6_reader_t *rd, int nsamples, int8_t *dst);

#ifdef __cplusplus
}
#endif
