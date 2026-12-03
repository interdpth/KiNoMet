#include "AudioManager.h"
#include <cstddef>

//WE NEED TO STORE RAW FILE AND COMPRESSED FILE SIZE
//AUDOIOFSIZE IS COMPRESSED
//LEN IS UNCOMPRESSED
//COMPRESSED FOR PACKETS
//DECOMPRESSED FOR LENGTH.
void AudioManager::Init(AudioHeader* src, int len, int fps, int frames, int (*func)())
{
	int hdr = src->hdr;
	if (hdr == 0x41555633)//AUV3 (MP3)
	{
		hndlr = new AudioV3(src, frames, func);
		ver = V3;
	}
	else if (hdr == 0x41555632)//AUV2
	{
		hndlr = new AudioV2(src, frames, func);
		ver = V2;
	}
	else if (hdr == 0x41555634)//AUV4 (ADPCM -- see AudioV4.h)
	{
		hndlr = new AudioV4(src, frames, func);
		ver = V4;
	}
	else if (hdr == 0x41555635)//AUV5 (3-bit ADPCM -- see AudioV5.h)
	{
		hndlr = new AudioV5(src, frames, func);
		ver = V5;
	}
	else if (hdr == 0x41555636)//AUV6 (delta-VQ + per-chunk BIOS LZ77 -- see AudioV6.h)
	{
		hndlr = new AudioV6(src, frames, func);
		ver = V6;
	}
	if (hdr == 0x41555631)//AUV1
	{
		hndlr = new AudioV1(src, frames, func);
		ver = V1;
	}
	else if (hdr == 0x41555630)//AUV0
	{
		hndlr = new AudioV0(src, frames, func);
		ver = V0;
	}
}


int AudioManager::Copy(AudioKinometPacket* curPack, unsigned char* dstBuf, int size)
{
	return	(hndlr)->Copy(curPack, dstBuf, size);
}


int AudioManager::ProcessAudio()
{
	return	hndlr->ProcessAudio();
}


unsigned char* AudioManager::GetBuffer()
{
	return	hndlr->GetBuffer();
}

int AudioManager::GetSampleFreq()
{
	return	hndlr->GetSampleFreq();
}

AudioVersion AudioManager::GetType()
{
	return	hndlr->GetType();
}

AudioKinometPacket* AudioManager::GetNextFrame()
{
	return	hndlr->GetNextFrame();
}


void AudioManager::Queue(AudioKinometPacket* packet)
{
	return hndlr->QueueAudio(packet);
}

AudioKinometPacket* AudioManager::GetCurrPacket()
{
	return hndlr->GetCurrentPacket();
}

int AudioManager::GetBytesLeft(AudioKinometPacket* curPack)
{

	int bytesLeft = curPack->len - (curPack->tracked);


	return bytesLeft;
}