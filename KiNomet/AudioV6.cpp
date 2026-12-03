#include "AudioV6.h"
#include "MemoryBuffers.h"

// Two separate static buffers, same EWRAM-vs-VRAM reasoning as AudioV4/V5's
// own adpcm(3)_out: MemoryBuffers::AudioDecompBuffer is VRAM on GBA (ignores
// 8-bit stores), and both buffers below take byte stores somewhere in the
// decode path, so they need true EWRAM (".sbss"), not VRAM.
//
// `audiov6_scratch` is deliberately NOT shared with KVC1 video's own chunk
// buffer even though both ultimately wrap the same kvc1_decompress_stream:
// video's buffer must stay valid across many GetNextFrame() calls between
// video's own chunk boundaries, and audio's refill cadence is uncorrelated
// with video's -- sharing one buffer between them would risk one codec
// corrupting the other's still-in-use chunk.
#ifdef GBA
static unsigned char audiov6_scratch[AUDIOV6_CHUNK_CAP] __attribute__((section(".sbss"), aligned(4)));
static signed char audiov6_out[0x1000] __attribute__((section(".sbss"), aligned(4)));
#else
static unsigned char audiov6_scratch[AUDIOV6_CHUNK_CAP] __attribute__((aligned(4)));
static signed char audiov6_out[0x1000];
#endif

AudioV6::AudioV6(AudioHeader* src, int frames, int (*func)()) :
	AudioHandler(src, frames, func)
{
	frame = 0;
	audiov6_reader_init(&reader, (const uint8_t*)src->data, (uint32_t)src->compressedlength,
	                    audiov6_scratch, sizeof(audiov6_scratch));

	int fps = src->fps > 0 ? src->fps : 1;
	chunkSize = (int)(src->freq / fps);
	if (chunkSize < 1) chunkSize = 1;
	// audiov6_out is a fixed 0x1000 bytes, same clamp reasoning as AudioV4/V5.
	if (chunkSize > 0x1000) chunkSize = 0x1000;
}

#ifdef GBA
IWRAM
#endif
AudioKinometPacket* AudioV6::GetNextFrame()
{
	int outLen = audiov6_decode(&reader, chunkSize, (int8_t*)audiov6_out);
	if (outLen == 0) return nullptr;

	AudioKinometPacket* curPack = new AudioKinometPacket(V6, NULL, frame, outLen, (unsigned char*)audiov6_out);
	frame++;
	return curPack;
}
