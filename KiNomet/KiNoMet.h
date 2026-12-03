
#ifndef KINOMET_H
#define KINOMET_H

#include <stdlib.h>

#include "Packets.h"
#include "Cinepak.h"
enum KinoFileFormat {
	Cinepak,
	Kinopack
};
#include "AudioKinometPacket.h"
#include "VideoKinometPacket.h"
#define 	AVIIF_LIST   0x00000001
#define 	AVIIF_KEYFRAME   0x00000010
#define 	AVIIF_NO_TIME   0x00000100
//https://cdn.hackaday.io/files/274271173436768/avi.pdf
typedef struct KinometAviControl
{
	bool (*videoCallBack)(VideoKinometPacket*);
	bool (*audiocallback)(AudioKinometPacket*);
	int(*GetSize)();
	unsigned int(*GetTicks)();
	void (*init)();
	KinoFileFormat Format;
	// If true, the first START press during playback shows "Press start
	// again to skip" and a second START press ends the video early (see
	// kvc1_load.cpp's LoadKvc1 loop). Platforms that don't zero-init
	// KinometAviControl (e.g. KinoMetGBA's "KinometAviControl l;") must set
	// this explicitly -- VideoLoader() in KiNoMet_gba.cpp does.
	bool SkipEnabled;
};
void LoadAVI(unsigned char* file,
		int size,
		unsigned char* audiofile,
		int audiofsize,
	KinometAviControl* options);
#endif // ! KINOMET_H
