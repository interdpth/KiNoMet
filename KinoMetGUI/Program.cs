using System;
using System.Windows.Forms;

namespace KinometGui
{
    static class Program
    {
        /// <summary>
        /// The main entry point for the application.
        /// </summary>
        [STAThread]
        static void Main(string[] args)
        {
            if (args.Length == 0)
            {
                Application.EnableVisualStyles();
                Application.SetCompatibleTextRenderingDefault(false);
                Application.Run(new Form1());
            }
            else
            {
                // Optional 2nd arg selects the audio codec: 0/1/2 = raw/RLE variants, 3 = MP3
                // (see RenderAudio.RenderAudioV3 / KiNomet/AudioV3.cpp -- silent on real GBA
                // hardware today, its decoder is still a stub), 4 = 4-bit ADPCM (default; see
                // RenderAudio.RenderAudioV4 / KiNomet/AudioV4.cpp -- actually plays on GBA,
                // 2:1 over raw PCM), 5 = 3-bit ADPCM (see RenderAudio.RenderAudioV5 /
                // KiNomet/AudioV5.cpp -- 2.5:1, ~25% smaller than option 4 for a measured
                // ~1.4dB SNR cost; pick this when the size budget is tight), 6 = AudioV6
                // "delta-VQ" (see RenderAudio.RenderAudioV6 / KiNomet/AudioV6.cpp -- a
                // per-clip-trained delta codebook plus per-chunk BIOS LZ77, not a fixed
                // ADPCM step table; measured ~27% smaller than option 4 AND a higher SNR
                // on the project's real test clip, so prefer this over 4/5 unless you
                // specifically need their fixed, content-independent bit cost).
                int audioType = KinoSettings.AudioVersion;
                if (args.Length > 1) int.TryParse(args[1], out audioType);
                // KinometizeKvc1(), not Kinometize(): bakes video with KVC1-C (see
                // KiNomet/kvc1_load.cpp) instead of Cinepak.
                (new Kinomet(args[0], "E:\\processing\\", "E:\\Output", audioType)).KinometizeKvc1();
            }
        }
    }
}
