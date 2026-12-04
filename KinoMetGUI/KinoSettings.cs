using KinometGui.Properties;

namespace KinometGui
{
    public static class KinoSettings
    {
        // Old cartoons are animated on 2s (12 drawings/s at 24fps), so above 12fps
        // more frames mostly repeat drawings while splitting the same bytes thinner
        // -- that's what favored 12fps in the real-footage SSIM measurement below.
        // Bumped to 24fps anyway with the larger 4MB budget + cheaper 8000Hz audio
        // (see MediaBudgetBytes/RenderAudio.mffreq) clawing room back for it; not
        // yet re-measured by SSIM at 24fps, just checked by eye/ear against this
        // budget -- if that changes, the SSIM numbers below are from the 12/15fps
        // comparison only and don't cover this setting.
        // Measured on real Steamboat Willie footage at its real budget (~2.5KB/s
        // of video), mean SSIM: 15fps full 0.748, 12fps full 0.766,
        // 15fps half 0.819, 12fps half 0.824.
        public static int FPS = 30;
        public static int SampleRate = RenderAudio.mffreq;
        // VideoFile.bin + audio_outputmain.bin together must fit in this many bytes;
        // the KVC1 encoder is given whatever the audio leaves over.
        public static long MediaBudgetBytes = 8000000;
        // If ADPCM audio at the normal rate would use more than this share of the budget
        // (long videos), it is re-encoded at LowAudioRate instead to leave room for video.
        public static double MaxAudioShare = 0.5;
        public static int LowAudioRate = 8000;
        // KVC1 --half-res: "auto" encodes at 120x80 (the GBA scales it 2x) when the
        // video budget is under ~1 bit/pixel/second -- long videos like Steamboat
        // Willie (0.5) look far cleaner (SSIM 0.824 vs 0.766); short/high-budget ones
        // (the ALIE trailer, 2.0) stay full res. "on"/"off" force it.
        public static string HalfRes = "off";

        // Which audio codec KinometizeKvc1 uses by default (Program.cs's CLI
        // entry point reads this instead of a bare hardcoded literal): 4 = 4-bit
        // ADPCM, 5 = 3-bit ADPCM, 6 = AudioV6 "delta-VQ" (per-clip-trained
        // codebook + BIOS LZ77 -- measured ~27% smaller than 4 AND higher SNR on
        // the project's real test clip; see Program.cs's fuller comment). Switched
        // to 6: on a real 22-minute episode (pkmn.mp4) at the 8MB MediaBudgetBytes
        // cap, audio at AudioVersion 4 was 4,043,720 bytes (ADPCM, LowAudioRate
        // fallback already triggered), leaving video only ~23 kbit/s -- visibly
        // blocky on real hardware in high-motion/high-saturation scenes. AudioV6's
        // ~27% smaller output hands roughly 1MB back to the video budget on this
        // clip (confirmed: a deliberate choice, not a silent flip).
        public static int AudioVersion = 6;
    }
}
