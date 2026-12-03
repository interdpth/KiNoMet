#pragma once
#include "AudioHandler.h"
#include "Gba.h"
#include "audiov6_decode.h"

// AudioV6 ("delta-VQ"): per-clip-trained scalar delta codebook (8 or 16
// levels, whichever a chunk's data compresses smaller with -- see
// audiov6_decode.h's wire-format doc for the full design and KinoMetGUI/
// kvc1_tools/audiov6_encoder.py for how the file is actually built) plus
// BIOS LZ77 over each chunk's packed codes, reusing kvc1_decode.h's
// kvc1_decompress_stream the same way KVC1 video chunks already do.
//
// Where AudioV4 (4-bit ADPCM, fixed step table) and AudioV5 (3-bit ADPCM,
// fixed step table) both spend the same bits on every sample regardless of
// how predictable the clip actually is, AudioV6 fits ITS codebook to the
// real delta distribution of this specific clip and lets BIOS LZ77 claim
// back bits from anything that repeats (silence, held notes, loops) --
// something a fixed-step ADPCM decoder structurally cannot do. Measured on
// the project's own ~22-minute real test clip: ~27% smaller than the
// AudioV4 encode of the same source, at a higher SNR (10.6dB), with
// per-chunk 3-bit/4-bit switching chosen automatically by whichever
// compresses smaller after LZ77 (not a fixed global choice) -- see
// audiov6_decode.c and audiov6_encoder.py's own module docs for how this
// was verified bit-exact end to end before being wired in here.
//
// Unlike AudioV4/V5, decode state here is a single self-contained
// audiov6_reader_t (see audiov6_decode.h) rather than a tiny separate
// adpcm(3)_state_t -- this codec already needs chunk-position/LZ77-scratch
// bookkeeping AudioV4/V5 don't, so there's nothing saved by splitting the
// predictor state out separately.
class AudioV6 :
	public AudioHandler
{
private:
	audiov6_reader_t reader;
	int frame;
	int chunkSize; // samples/frame = freq/fps, same role as AudioV4/V5's

public:
	AudioV6(AudioHeader* src, int frames, int (*func)());
	virtual AudioKinometPacket* GetNextFrame();
};
