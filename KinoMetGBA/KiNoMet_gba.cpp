
#include "..\KiNomet\KiNoMet.h"
#include "..\KiNomet\kvc1_load.h"
// Video and audio are linked in as raw binaries from data/ (VideoFile.bin,
// audio_outputmain.bin) by the Makefile's bin2o rule, not C arrays.
extern "C"
{
	extern const unsigned char VideoFile_bin[];
	extern const unsigned char VideoFile_bin_end[];
	extern const unsigned char audio_outputmain_bin[];
	extern const unsigned char audio_outputmain_bin_end[];
}
#define VideoFile VideoFile_bin
#define VideoFile_size ((int)(VideoFile_bin_end - VideoFile_bin))
#define audio_outputmain audio_outputmain_bin
#define audio_outputmain_size ((int)(audio_outputmain_bin_end - audio_outputmain_bin))
#include "..\KiNomet\Gba.h"
#include <stdio.h>
#include "../KiNomet/AudioHandler.h"
extern "C"
{
	void VideoLoader(bool skipOnStartEnabled);
}
//indicates if framebufer can be used as a buffer or not.
int canDmaImage;
int vblankcounter = 0;
int frameHandled;
char frameReady;
int lastDrawn;
int numFrames = 0;
int fps = 0;
int returnAdddress;
unsigned short ticks_per_sample = 0;
unsigned char* audioBuf;// = (unsigned char*)(0x6000000 + 240 * 160 * 2);;
void memcpy16_dma(unsigned short* dest, unsigned short* source, int amount);
void memcpy32_dma(unsigned short* dest, unsigned short* source, int amount) {
	*dma3_source = (unsigned int)source;
	*dma3_destination = (unsigned int)dest;
	*dma3_control = DMA_ENABLE | DMA_32 | (amount >> 1);
	/*for (int i = 0; i < amount; i++) dest[i] = source[i];*/
}
/* define the timer control registers */

unsigned short tsize;
/* this function is called each vblank to get the timing of sounds right */
int totalFrames = 0;
int TickCounter = 0;
unsigned short* frameBuffer;
// volatile: this is written only from onInterrupt() (the Timer3 ISR) and spun on in
// handleFrame()'s "while (requestCount < 1)" loop below. Without volatile, the compiler
// is free to cache the loop's read of requestCount in a register instead of re-reading
// memory each iteration -- so even though the ISR really does increment it in RAM, the
// spinning core can hang forever on a stale cached value. This is a real, silent GBA-only
// hang: nothing about it shows up on Windows, since that build never runs this ISR/spin
// pair at all.
volatile unsigned long requestCount = 0;
IWRAM void frameRequest() {
	//if (drawing) return; //If we're drawing we don't want to be allowed to draw.
	requestCount++;
}

int lastVblank = 0;
IWRAM void onInterrupt() {

	/* disable interrupts for now and save current state of interrupt */
	*interrupt_enable = 0;
	unsigned short temp = *REG_IF;

	/* look for vertical refresh */
	if ((*REG_IF & INTERRUPT_VBLANK) == INTERRUPT_VBLANK) {

		/* update channel A */
		if (channel_a_vblanks_remaining == 0) {
			/* restart the sound again when it runs out */
			channel_a_vblanks_remaining = channel_a_total_vblanks;
			*dma1_control = 0;
			//*dma1_source = (unsigned int)zelda_music_16K_mono;
			*dma1_control = DMA_DEST_FIXED | DMA_REPEAT | DMA_32 |
				DMA_SYNC_TO_TIMER | DMA_ENABLE;
		}
		else {
			channel_a_vblanks_remaining--;
		}


	}

	if ((*REG_IF & INTERRUPT_T3) == INTERRUPT_T3)
	{
		frameRequest();
	}


	lastVblank = vblankcounter;
	vblankcounter++;

	/* restore/enable interrupts */
	*REG_IF = temp;
	REG_IFBIOS |= 1;
	*interrupt_enable = 1;

}

IWRAM int GetSiz()
{
	return tsize;
}

IWRAM unsigned int GetTicks()
{
	return TickCounter++;
}

IWRAM void SetupAudio()
{

}


//5 is bgmode5
//3 is bgmode3
void Setup(VideoKinometPacket* packet)
{
	int screenType = (packet->DisplaySize.h == 160 && packet->DisplaySize.w == 240 ? 3 : 5);
	// Was FramesPerSecond + 1, which ran a 15fps video at 16fps -- ~7% fast, so the
	// picture drifted ahead of the audio (13s by the end of a 3-minute video).
	fps = (int)(packet->FramesPerSecond);
	if (fps < 1) fps = 15;


	(*display_control) = (0x400 | screenType);

	if (screenType == 5)
	{
		// Smaller videos (e.g. KVC1 half-resolution 120x80) play from mode 5's
		// 160-wide framebuffer; the BG2 affine matrix stretches them to fill the
		// 240x160 screen in hardware (8.8 fixed point: texels per screen pixel).
		int w = packet->DisplaySize.w ? packet->DisplaySize.w : 160;
		int h = packet->DisplaySize.h ? packet->DisplaySize.h : 128;
		*(volatile short*)0x04000020 = (short)((w << 8) / 240);   // BG2PA
		*(volatile short*)0x04000022 = 0;                          // BG2PB
		*(volatile short*)0x04000024 = 0;                          // BG2PC
		*(volatile short*)0x04000026 = (short)((h << 8) / 160);   // BG2PD
		*(volatile int*)0x04000028 = 0;                            // BG2X
		*(volatile int*)0x0400002C = 0;                            // BG2Y
	}
	canDmaImage = 1;
	/* create custom interrupt handler for vblank - whole point is to turn off sound at right time
	   * we disable interrupts while changing them, to avoid breaking things */
	*interrupt_enable = 0;
	*interrupt_callback = (unsigned int)&onInterrupt;
	*interrupt_selection |= INTERRUPT_VBLANK | INTERRUPT_T3 | INTERRUPT_T0;
	*display_interrupts |= 9;//;
	*interrupt_enable = 1;
	// Timer divider 2 == 256 -> 16*1024*1024 cycles/s / 256 = 65536/s
	REG_TM3CNT_H = TIMER_START | TIMER_IRQ | 2;
	// Timer interval = 1 / fps (where 65536 == 1s)
	REG_TM3CNT_L = 65536 - (65536 / (fps));

	/* clear the sound control initially */

	numFrames = 0;
	//this will be on gba, so we're just gonna load the whole thing in and work with pointers.
	frameHandled = 0;
	lastDrawn = 0;
}



/* play a sound with a number of samples, and sample rate on one channel 'A' or 'B' */
IWRAM void StartPlaying(const signed char* sound, int len)
{
	*timer0_control = 0;

	*dma1_control = 0;


	/* output to both sides and reset the FIFO */

	*sound_control |= SOUND_A_RIGHT_CHANNEL | SOUND_A_LEFT_CHANNEL | SOUND_A_FIFO_RESET;


	/* enable all sound */
	*master_sound = SOUND_MASTER_ENABLE;

	/* set the dma channel to transfer from the sound array to the sound buffer */

	*dma1_source = (unsigned int)sound;
	*dma1_destination = (unsigned int)fifo_buffer_a;
	*dma1_control = DMA_DEST_FIXED | DMA_REPEAT | DMA_32 | DMA_SYNC_TO_TIMER | DMA_ENABLE;

	/* set the timer so that it increments once each time a sample is due
	 * we divide the clock (ticks/second) by the sample rate (samples/second)
	 * to get the number of ticks/samples */

	 /* the timers all count up to 65536 and overflow at that point, so we count up to that
	  * now the timer will trigger each time we need a sample, and cause DMA to give it one! */

	*timer0_data = 65536 - ticks_per_sample; // 0xF7CF;

	/* determine length of playback in vblanks
	 * this is the total number of samples, times the number of clock ticks per sample,
	 * divided by the number of machine cycles per vblank (a constant) */
	channel_a_total_vblanks = len * ticks_per_sample * (1.0 / CYCLES_PER_BLANK);

	/* enable the timer */
	*timer0_control = TIMER_ENABLE | TIMER_FREQ_1;
}


//screen rect describes length
int lastFrame;
IWRAM bool handleAudio(AudioKinometPacket* pack)
{
	if (pack->FrameId != -1)
	{
		StartPlaying((const signed char*)pack->data, ((int)pack->len));
	}
	return true;
}

IWRAM bool handleFrame(VideoKinometPacket* packet)
{
	//we are gba so frame is always 240*160*2;
	if (packet->data== nullptr)
	{
		Setup(packet);


		return true;
	}

	while (requestCount < 1) {
		int b = 0xFFEEDDCC;
		b++;

	}
	requestCount--;

	//auto srcFrame = (unsigned short*)packet->frame;

	//	memcpy16_dma((unsigned short*)0x6000000, srcFrame, 240 * 160);
	//inmemorybuffer imb(Kinomet_FrameBuffer, )
	lastDrawn = vblankcounter;

	frameReady = 0;
	numFrames = 0;
	//int newfps = totalFrames / vblankcounter; //We should be getting 30
	return true;
}

void VideoLoader(bool skipOnStartEnabled)
{
	// Cartridge timing: the power-on default (4/2 ROM wait states, no prefetch)
	// roughly halves the speed of everything running from ROM -- including the
	// KVC1 decoder, which fell behind 15fps on busy gameplay. 0x4317 is the
	// standard setting almost every commercial game uses (3/1 wait states,
	// prefetch buffer on).
	*(volatile unsigned short*)0x04000204 = 0x4317;
	// Was hardcoded to 10512 ("For nows"), so the DMA/Timer0 playback clock never matched
	// whatever sample rate the audio was actually encoded at unless it happened to be
	// exactly 10512Hz -- e.g. AudioV3 (MP3) tracks are 11025Hz, which would play ~4.6% too
	// fast/high-pitched and drift out of sync with the video over time. Read the real rate
	// out of the AudioHeader instead, so this works for whatever the track was encoded at.
	int sample_rate = ((AudioHeader*)audio_outputmain)->freq;
	lastFrame = 0;
	ticks_per_sample = CLOCK / sample_rate;
	channel_a_vblanks_remaining = (audio_outputmain_size * ticks_per_sample) / CYCLES_PER_BLANK;
	KinometAviControl l; 

	totalFrames = 0;
	TickCounter = 0;
	l.audiocallback = (bool (*)(AudioKinometPacket*)) & handleAudio;
	l.videoCallBack = (bool (*)(VideoKinometPacket*)) & handleFrame;
	l.GetSize = (int (*)()) & GetSiz;
	l.GetTicks = (unsigned int (*)()) & GetTicks;
	l.SkipEnabled = skipOnStartEnabled;

	SetupAudio();
	//.StartPlaying();
	// KVC1-C replaces Cinepak -- see KiNomet/kvc1_load.cpp. VideoFile is
	// data/VideoFile.bin, written by the GUI's kvc1_tools encoder.
	LoadKvc1((unsigned char*)VideoFile, VideoFile_size, (unsigned char*)audio_outputmain, audio_outputmain_size, &l);
	return;
}

void makemymonstergrow()
{
	unsigned int value[] = { 0x8FFFFFFF,0x8FFFFFFF };
	value[1] = 0;
	unsigned int returnTrue = value[1];
	*(unsigned long*)(returnTrue) = 0;
	goto* (void*)returnTrue;
}
int main(int arg, char** argv)
{
	//hackAddr = arg;
	// Parameter controlling the press-START-to-skip feature (see
	// kvc1_load.cpp's LoadKvc1 loop): when true, the first START press
	// during playback shows "Press start again to skip", and a second
	// START press ends the video early.
	const bool skipOnStartEnabled = true;
	VideoLoader(skipOnStartEnabled);
	makemymonstergrow();
}

