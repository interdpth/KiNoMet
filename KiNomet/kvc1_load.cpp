/*
 * KVC1-C container loader/player. See kvc1_load.h for the calling contract
 * and KinoMetGUI/kvc1_tools/kvc1_encoder.py's module docstring for the exact
 * file format this parses.
 *
 * Reuses the existing Cinepak-pipeline plumbing that isn't actually about
 * Cinepak: audio pacing (ProcessAudio, defined in KiNomet.cpp) just drains
 * AudioManager on each video frame tick regardless of which video codec is
 * playing, and CreateFrameBuffer/Kinomet_FrameBuffer just set up the shared
 * 240x160 RGB555 output surface -- this calls those exactly as LoadAVI does
 * rather than duplicating them.
 */
#include "KiNoMet.h"
#include "AudioManager.h"
#include "kvc1_decode.h"
#include "kvc1_load.h"
#ifdef GBA
#include "Gba.h"
#endif

/* Defined in KiNomet.cpp; not exposed via KiNoMet.h because they're
 * Cinepak-pipeline internals, but they're genuinely codec-agnostic. */
extern unsigned char* Kinomet_FrameBuffer;
extern void CreateFrameBuffer(int w, int h);
extern void ProcessAudio(AudioManager* audio, int& readSize, int curFrame, KinometAviControl* options);

/* One decoded chunk at a time (the encoder caps chunks at KVC1_CHUNK_CAP
 * decoded bytes). On GBA it lives in EWRAM: plain globals go to .bss in the
 * 32KB IWRAM. ".sbss" is devkitARM's zero-initialised NOLOAD EWRAM section
 * (libgba's EWRAM_BSS), so it costs no ROM either. */
#ifdef GBA
#define KVC1_EWRAM_BSS __attribute__((section(".sbss"), aligned(4)))
#else
#define KVC1_EWRAM_BSS
#endif
static unsigned char kvc1_chunk_buf[KVC1_CHUNK_CAP] KVC1_EWRAM_BSS __attribute__((aligned(4)));
/* Scratch for one frame's MOTION blocks (16KB of EWRAM). */
static uint16_t kvc1_motion_buf[KVC1_MOTION_CAP * 16] KVC1_EWRAM_BSS __attribute__((aligned(4)));

/* Stops playback for good. On GBA it first paints the top 16 rows of the
 * screen a solid colour so the reason is visible without a debugger:
 *   red     = VideoFile.bin is the wrong format version (re-encode it)
 *   yellow  = a chunk is bigger than KVC1_CHUNK_CAP (--chunk-cap mismatch)
 *   magenta = corrupt video data
 *   blue    = not a KVC1 file at all */
static void kvc1_halt(const char* why, unsigned short colour) {
    (void)why;
#ifdef GBA
    *(volatile unsigned short*)0x04000000 = 0x0403;           /* mode 3, BG2 on */
    volatile unsigned short* vram = (volatile unsigned short*)0x06000000;
    for (int i = 0; i < 240 * 16; i++) vram[i] = colour;
#else
    (void)colour;
#endif
    while (1) { }
}

#ifdef GBA
// ---------------------------------------------------------------------
// Press-START-to-skip overlay ("Press start again to skip").
//
// Tiny fixed 4-wide x 6-tall pixel font, hand-drawn -- not general purpose,
// it only covers the exact glyphs that message needs (space draws as a
// blank, which is also correct for word gaps). Rows are packed one nibble
// per row, MSB = leftmost column (0x8,0x4,0x2,0x1 for columns 0..3).
struct Glyph4x6 { char c; unsigned char rows[6]; };
static const Glyph4x6 kSkipFont[] = {
    { 'P', { 0b1111,0b1001,0b1001,0b1111,0b1000,0b1000 } },
    { 'r', { 0b0000,0b1011,0b1100,0b1000,0b1000,0b1000 } },
    { 'e', { 0b0000,0b0110,0b1001,0b1111,0b1000,0b0111 } },
    { 's', { 0b0000,0b0111,0b1000,0b0110,0b0001,0b1110 } },
    { 't', { 0b0100,0b1110,0b0100,0b0100,0b0100,0b0011 } },
    { 'a', { 0b0000,0b0110,0b0001,0b0111,0b1001,0b0111 } },
    { 'g', { 0b0000,0b0111,0b1001,0b0111,0b0001,0b1110 } },
    { 'i', { 0b0100,0b0000,0b1100,0b0100,0b0100,0b1110 } },
    { 'n', { 0b0000,0b1011,0b1101,0b1001,0b1001,0b1001 } },
    { 'o', { 0b0000,0b0110,0b1001,0b1001,0b1001,0b0110 } },
    { 'k', { 0b1000,0b1010,0b1100,0b1100,0b1010,0b1001 } },
    { 'p', { 0b0000,0b1110,0b1001,0b1110,0b1000,0b1000 } },
};

static const unsigned char* FindSkipGlyph(char c) {
    for (unsigned i = 0; i < sizeof(kSkipFont) / sizeof(kSkipFont[0]); i++) {
        if (kSkipFont[i].c == c) return kSkipFont[i].rows;
    }
    return nullptr; // space (or anything else unneeded by this message) -- blank
}

// Silver in RGB555 (GBA's BGR order: bits 0-4 = R, 5-9 = G, 10-14 = B):
// (192,192,192)/255 scaled to 5 bits/channel -> 23,23,23 -> 0x17 in each field.
#define SKIP_MSG_COLOR ((unsigned short)(0x17 | (0x17 << 5) | (0x17 << 10)))

static void DrawSkipGlyph(uint16_t* fb, int stride, int rows, int x, int y, char c) {
    const unsigned char* g = FindSkipGlyph(c);
    if (!g) return;
    for (int row = 0; row < 6; row++) {
        int py = y + row;
        if (py < 0 || py >= rows) continue;
        unsigned char bits = g[row];
        for (int col = 0; col < 4; col++) {
            int px = x + col;
            if (px < 0 || px >= stride) continue;
            if (bits & (0x8 >> col)) fb[py * stride + px] = SKIP_MSG_COLOR;
        }
    }
}

// Bottom-left corner, growing right, per the requested layout. 2px margin
// from the left edge and from the bottom edge; glyphs are 4px wide with a
// 1px gap between them (5px advance per character, including space).
static void DrawSkipMessage(uint16_t* fb, int stride, int rows) {
    static const char* kMsg = "Press start again to skip";
    int x = 2;
    int y = rows - 6 - 2;
    for (const char* p = kMsg; *p; p++) {
        DrawSkipGlyph(fb, stride, rows, x, y, *p);
        x += 5;
    }
}
#endif // GBA

void LoadKvc1(unsigned char* file, int size, unsigned char* audiofile, int audiofsize, KinometAviControl* options) {
    kvc1_reader_t rd;
    int err = kvc1_reader_init(&rd, file, (uint32_t)size, kvc1_chunk_buf, sizeof(kvc1_chunk_buf));
    if (err == KVC1_ERR_BUFFER) kvc1_halt("kvc1: chunk larger than KVC1_CHUNK_CAP -- re-encode with a matching --chunk-cap", 0x03FF);
    if (err == KVC1_ERR_VERSION) kvc1_halt("kvc1: wrong KVC1 format version -- re-encode with the current kvc1_encoder.py", 0x001F);
    if (err != KVC1_OK) kvc1_halt("kvc1: VideoFile.bin is not a KVC1 file", 0x7C00);
    if (rd.motion) rd.scratch = kvc1_motion_buf;

    rectangle screen;
    screen.x = 0; screen.y = 0;
    screen.w = (unsigned char)rd.width; screen.h = (unsigned char)rd.height;

    AudioManager audiomgr;
    AudioManager* audio = nullptr;
    if (audiofile != nullptr) {
        audiomgr.Init((AudioHeader*)audiofile, audiofsize, rd.fps, rd.n_frames, options->GetSize);
        audio = &audiomgr;
        AudioKinometPacket akp(audio->GetType(), audio->GetSampleFreq());
        akp.FrameId = -1;
        options->audiocallback(&akp);
    }

    VideoKinometPacket videoPack(screen, rd.fps, -1, nullptr, 0);
    options->videoCallBack(&videoPack);

    CreateFrameBuffer(rd.width, rd.height);
    uint16_t* fb16 = (uint16_t*)Kinomet_FrameBuffer;
#ifdef GBA
    /* 240x160 plays in mode 3 (stride 240). Anything smaller plays in mode 5,
     * whose framebuffer is 160 pixels wide; handleFrame's Setup() scales it
     * up to the full screen with the BG2 affine registers. */
    int stride = (rd.width == 240) ? 240 : 160;
    int rows = (rd.width == 240) ? 160 : 128;
#else
    int stride = rd.width;
    int rows = rd.height;
#endif
    /* SKIP blocks keep what's already there, so start from black. */
    for (int i = 0; i < stride * rows; i++) fb16[i] = 0;

#ifdef GBA
    // Press-START-to-skip state: skipArmed latches true on the first START
    // press (the message starts showing and stays up); a second START press
    // while armed breaks out of the decode loop below, ending the video the
    // same way reaching n_frames normally does. prevStartDown is what turns
    // the raw (held-down-for-many-frames) button register into a one-shot
    // edge per physical press.
    bool skipArmed = false;
    bool prevStartDown = false;
#endif

    int readSize = 0;
    int curFrame = 0;
    while (rd.frame < rd.n_frames) {
        ProcessAudio(audio, readSize, curFrame, options);
        if (kvc1_reader_next_frame(&rd, fb16, stride) != 1) kvc1_halt("kvc1: corrupt video data", 0x7C1F);

#ifdef GBA
        if (options->SkipEnabled) {
            bool startDown = ((*buttons) & BUTTON_START) == 0; // active-low
            bool startEdge = startDown && !prevStartDown;
            prevStartDown = startDown;
            if (startEdge) {
                if (!skipArmed) {
                    skipArmed = true;
                } else {
                    break; // second START press -- end the video now
                }
            }
            if (skipArmed) {
                DrawSkipMessage(fb16, stride, rows);
            }
        }
#endif

        VideoKinometPacket videoPacket(screen, rd.fps, curFrame, Kinomet_FrameBuffer, (int)(stride * rows * 2));
        options->videoCallBack(&videoPacket);
        curFrame++;
    }
}
