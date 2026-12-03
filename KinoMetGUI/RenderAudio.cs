using NAudio.Wave;
using Newtonsoft.Json;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Net;
using System.Security.Cryptography;

namespace KinometGui.Properties
{

    public class Tmp
    {
        public int count;
        public int len;
        public int offset;
        public Tmp(int c, int l,int o)
        {
            count = c;
            len = l;
            offset = o;
        }
    }
    public class RenderAudio
    {
        public static int mffreq =10512; //7884;//8000;
        public static int zmfreq = 13379;
        public static int freq = mffreq;
        // MP3 (MPEG Layer III) only supports a fixed set of sample rates. 11025Hz (MPEG-2.5)
        // is the closest standard rate to mffreq and is what AudioV3/RenderAudioV3 use.
        public static int mp3freq = 11025;
        // Mono CBR bitrate (kbps) used when encoding AudioV3 tracks. Low enough to keep
        // files small for a GBA cart, plenty for the GBA's speaker/headphone output.
        public static int mp3Bitrate = 32;
        private string OutputFolder { get; set; }
        private string srcFile { get; set; }
        private int fps { get; set; }
        private int numframes { get; set; }
        private int audiov { get; set; }
        public static short DecompSize = 0x500;
        public RenderAudio(int type, string outFolder, string sf, int framps, int noframes)
        {
            audiov = type;
            OutputFolder = outFolder;
            srcFile = sf;
            fps = framps;
            numframes = noframes;
        }
        public void Render()
        {
            switch (audiov)
            {
                case 0:
                    RenderAudio_old();
                    break;
                case 1:
                    RenderAudioV1();
                    break;
                case 2:
                    RenderAudioV2();
                    break;
                case 3:
                    RenderAudioV3();
                    break;
                case 4:
                    RenderAudioV4();
                    break;
                case 5:
                    RenderAudioV5();
                    break;
                case 6:
                    RenderAudioV6();
                    break;
            }
        }
        private List<sbyte> DecodeFile(FileInfo srcAudio)
        {
            List<sbyte> data = null;
            WaveStream srcStream = null;
            //we need to be 8bit and mono channel, apply desired frequency.
            var outFormat = new WaveFormat(freq, 8, 1);

            if (srcAudio.Extension.ToLower() == ".mp3")
            {
                Console.WriteLine("Decoding mp3.");
                srcStream = new Mp3FileReader(srcFile);
            }

            if (srcAudio.Extension.ToLower() == ".wav")
            {
                Console.WriteLine("Decoding wav.");
                srcStream = new WaveFileReader(srcFile);
            }
            using (WaveFormatConversionStream conversionStream = new WaveFormatConversionStream(outFormat, srcStream))
            {
                using (RawSourceWaveStream raw = new RawSourceWaveStream(conversionStream, outFormat))
                {
                    //Convert to signed 8bit.
                    raw.Seek(0, SeekOrigin.Begin);
                    int len = 0;
                    data = new List<sbyte>();
                    for (; len < raw.Length; len++)
                    {
                        sbyte n = Convert.ToSByte(raw.ReadByte() - 128);
                        data.Add(n);

                    }
                }
            }

            return data;
        }
        private void RenderAudio_old()
        {
            FileInfo srcAudio = new FileInfo(srcFile);

            //Find out level of decode 
            List<sbyte> srcStream = DecodeFile(srcAudio);


            if (srcStream == null)
            {
                Console.WriteLine($"{srcAudio.Extension} is an unsupported format");
                return;
            }
            //Convert to signed 8bit.
            AudioHeader aHdr = new AudioHeader(0x41555630, int.MaxValue, (uint)srcAudio.Length, (ushort)audiov, (ushort)fps, (uint)freq);
            string fn = srcAudio.Name.Replace(srcAudio.Extension, "");
            if (File.Exists($"{OutputFolder}\\{fn}.raw")) File.Delete($"{OutputFolder}\\{fn}.raw");
            using (FileStream fs = new FileStream($"{OutputFolder}\\{fn}.raw", FileMode.OpenOrCreate))
            using (BinaryWriter bw = new BinaryWriter(fs))
            {
                //tmp
                byte[] fbuffer = new byte[AudioHeader.GetHdrSize()];
                Util.Memset(fbuffer, 0, fbuffer.Length);
                bw.Write(fbuffer);

                
                for (int len = 0; len < srcStream.Count; len++)
                {
                    bw.Write(srcStream[len]);
                }
                aHdr.compressedlength = (uint)((int)bw.BaseStream.Length - AudioHeader.GetHdrSize());
                aHdr.Write(bw);


                bw.Close();
            }

            // Shipped as a raw binary (GBA links data/<fn>.bin; Windows loads it at runtime).
            File.Copy($"{OutputFolder}\\{fn}.raw", $"{OutputFolder}\\{fn}.bin", true);
            Debug.Write(JsonConvert.SerializeObject(aHdr));
        }

        private void RenderAudioV1()
        {

            Dictionary<string, Tmp> found = new Dictionary<string, Tmp>();
            FileInfo srcAudio = new FileInfo(srcFile);

            //Find out level of decode 
            List<sbyte> srcStream = DecodeFile(srcAudio);


            if (srcStream == null)
            {
                Console.WriteLine($"{srcAudio.Extension} is an unsupported format");
                return;
            }

            AudioHeader aHdr = new AudioHeader(0x41555631, int.MaxValue, (uint) srcAudio.Length, (ushort)audiov, (ushort)fps, (uint)freq);

            string fn = srcAudio.Name.Replace(srcAudio.Extension, "");
            using (FileStream fs = new FileStream($"{OutputFolder}\\{fn}.raw", FileMode.OpenOrCreate))
            using (BinaryWriter bw = new BinaryWriter(fs))
            {
                using (MemoryStream pointerTable = new MemoryStream())
                {
                    using (MemoryStream dataTable = new MemoryStream())
                    {
                        //tmp
                        byte[] fbuffer = new byte[AudioHeader.GetHdrSize()];
                        Util.Memset(fbuffer, 0, fbuffer.Length);
                        bw.Write(fbuffer);

                        //done writing temp data
                        int encodedFileInfo = (int)bw.BaseStream.Position;




                        bw.Write(0xFFFFFFFF);//Count
                        bw.Write(0xFFFFFFFF);//Index Pointers
                        bw.Write(0xFFFFFFFF);//Data 
                        int streamLength = srcStream.Count;
                        int bufsize = 800;// KinoSettings.SampleRate;
                        int fnsize = ((int)streamLength / bufsize);
                        int sz = bufsize;
                        int ezCount = 0;
                        Array astream = srcStream.ToArray();
                        for (int i = 0; i < streamLength / sz; i++)
                        {
                            //buffer is fps*size;
                            byte[] buf = new byte[sz];
                            Buffer.BlockCopy(astream, i * sz, buf, 0, sz);
                            byte[] hashBytes;

                            using (SHA256 sha256Hash = SHA256.Create())
                            {
                                hashBytes = sha256Hash.ComputeHash(buf);
                            }

                            string hashString = BitConverter.ToString(hashBytes).Replace("-", "").ToLowerInvariant();
                            bool wasFound = false;
                            Tmp curCount = null;
                            if (found.ContainsKey(hashString))
                            {
                                wasFound = true;
                            }
                            else
                            {
                                found.Add(hashString, new Tmp(0, buf.Length, (int)dataTable.Position));
                            }
                            curCount = found[hashString];
                            curCount.count++;
                            MimirData dat = new MimirData(new IOStream(buf));

                            ChariotWheels compType = ChariotWheels.Raw;
                            IOStream stream = dat.srcDat;
                            UInt16 best = (UInt16)dat.srcDat.Length;
                            if (dat.lz.Length < best)
                            {
                                compType = ChariotWheels.LZ;
                                stream = dat.lz;
                                best = (UInt16)stream.Length;
                            }

                            if (dat.rle.Length < best)
                            {
                                compType = ChariotWheels.RLE;
                                stream = dat.rle;
                                best = (UInt16)stream.Length;
                            }

                            if(!wasFound)
                            {
                                pointerTable.Write(BitConverter.GetBytes(dataTable.Position), 0, 4);
                                // dataTable.Write(BitConverter.GetBytes(0xDEADBEEF), 0, 4);
                                //dataTable.Write(BitConverter.GetBytes(ezCount), 0, 4);//wtf
                                dataTable.WriteByte((byte)compType);
                                dataTable.Write(BitConverter.GetBytes(best), 0, 2);
                                dataTable.Write(stream.Data, 0, best);
                            }
                            else 
                            { 
                                pointerTable.Write(BitConverter.GetBytes(curCount.offset), 0, 4); 
                            }

                            ezCount++;
                        }

                        int pointerTableIndex = (int)bw.BaseStream.Position;
                        bw.Write(pointerTable.ToArray(), 0, (int)pointerTable.Length);

                        int dataTableOffset = (int)bw.BaseStream.Position;

                        bw.Write(dataTable.ToArray(), 0, (int)dataTable.Length);

                       

                        bw.BaseStream.Position = encodedFileInfo;
                        bw.Write(ezCount);
                        bw.Write(pointerTableIndex);
                        bw.Write(dataTableOffset);
                        aHdr.compressedlength =(uint)( (int)bw.BaseStream.Length - AudioHeader.GetHdrSize());
                        aHdr.Write(bw);                      

                        bw.Close();

                    }
                }
                int saved = 0;
                found.Keys.ToList().ForEach(key =>
                {
                    if (found[key].count > 1)
                    {
                        Console.WriteLine($"{key} found {found[key].count} times with a size of {found[key].len}");

                
                        saved += found[key].count * found[key].len;
                    }
                });

                Console.WriteLine($"Saved {saved} bytes thanks to pointers");
                // Shipped as a raw binary (GBA links data/<fn>.bin; Windows loads it at runtime).
                File.Copy($"{OutputFolder}\\{fn}.raw", $"{OutputFolder}\\{fn}.bin", true);

            }
        }

        private void RenderAudioV2()
        {
            Dictionary<string, Tmp> found = new Dictionary<string, Tmp>();
            FileInfo srcAudio = new FileInfo(srcFile);

            //Find out level of decode 
            List<sbyte> srcStream = DecodeFile(srcAudio);


            if (srcStream == null)
            {
                Console.WriteLine($"{srcAudio.Extension} is an unsupported format");
                return;
            }
            string fn = srcAudio.Name.Replace(srcAudio.Extension, "");
            using (FileStream fs = new FileStream($"{OutputFolder}\\{fn}.raw", FileMode.OpenOrCreate))
            using (BinaryWriter bw = new BinaryWriter(fs))
            {
                using (MemoryStream pointerTable = new MemoryStream())
                {
                    using (MemoryStream dataTable = new MemoryStream())
                    {

                        bw.Write(0x41555632);//AUV1

                        UInt16 atype = (UInt16)audiov;

                        byte[] hdr = BitConverter.GetBytes(atype);
                        bw.Write(hdr);
                        int compressedsizeoff = (int)bw.BaseStream.Position;
                        bw.Write(0xFFFFFFFF);
                      
                        bw.Write(srcAudio.Length);
                        atype = (UInt16)fps;

                        hdr = BitConverter.GetBytes(atype);
                        bw.Write(hdr);

                        var atype2 = freq;

                        hdr = BitConverter.GetBytes(atype2);
                        bw.Write(hdr);

                        int hdrOffset = (int)bw.BaseStream.Position;
                        bw.Write(0xFFFFFFFF);//Count
                        bw.Write(0xFFFFFFFF);//Index Pointers
                        bw.Write(0xFFFFFFFF);//Data 

                        int hdrsize = (int)bw.BaseStream.Position;
                        int bufsize = 32;




                        int fnsize = ((int)srcStream.Count / bufsize);
                        // int sz = fps * bufsize;
                        int ezCount = 0;
                        int audioSamples = (fnsize);

                        //How can we sync, we don't :) 
                        for (int i = 0; i < audioSamples; i++)
                        {
                            //buffer is fps*size;
                            byte[] buf = new byte[bufsize];
                            Buffer.BlockCopy(srcStream.ToArray(), i * bufsize, buf, 0, bufsize);
                            byte[] hashBytes;

                            using (SHA256 sha256Hash = SHA256.Create())
                            {
                                hashBytes = sha256Hash.ComputeHash(buf);
                            }

                            string hashString = BitConverter.ToString(hashBytes).Replace("-", "").ToLowerInvariant();

                            Tmp curCount = null;
                            if (found.ContainsKey(hashString))
                            {
                            }
                            else
                            {
                                found.Add(hashString, new Tmp(0, buf.Length, (int) dataTable.Position));
                            }
                            curCount = found[hashString];
                            curCount.count++;
                            found[hashString] = curCount;
                            MimirData dat = new MimirData(new IOStream(buf));

                            ChariotWheels compType = ChariotWheels.Raw;
                            IOStream stream = dat.srcDat;
                            int best = (int)dat.srcDat.Length;
                            if (dat.lz.Length < best)
                            {
                                compType = ChariotWheels.LZ;
                                stream = dat.lz;
                                best = (int)stream.Length;
                            }

                            if (dat.rle.Length < best)
                            {
                                compType = ChariotWheels.RLE;
                                stream = dat.rle;
                                best = (int)stream.Length;
                            }

                            //HELLO DOES THE DATA EXIST?

                            pointerTable.Write(BitConverter.GetBytes(dataTable.Position), 0, 4);
                            dataTable.WriteByte((byte)compType);
                            dataTable.Write(BitConverter.GetBytes((ushort)best), 0, 2);
                            dataTable.Write(stream.Data, 0, best);
                            ezCount++;
                        }




                        int pointerTableIndex = (int)bw.BaseStream.Position;
                        bw.Write(pointerTable.ToArray(), 0, (int)pointerTable.Length);

                        int dataTableOffset = (int)bw.BaseStream.Position;

                        bw.Write(dataTable.ToArray(), 0, (int)dataTable.Length);
                    
                      
                        bw.BaseStream.Position = hdrOffset;
                        bw.Write(ezCount);
                        bw.Write(pointerTableIndex);
                        bw.Write(dataTableOffset);
                        bw.Seek(0, SeekOrigin.End);
                        int lol = (int)bw.BaseStream.Position;
                        

                            bw.BaseStream.Position = compressedsizeoff;
                        bw.Write(lol-compressedsizeoff);
                        bw.Close();

                    }
                }



                //lets see all the data we could have saved!

                found.Keys.ToList().ForEach(key =>
                {
                    Console.WriteLine($"{key} found {found[key].count} times with a size of {found[key].len}");
                });
                // Shipped as a raw binary (GBA links data/<fn>.bin; Windows loads it at runtime).
                File.Copy($"{OutputFolder}\\{fn}.raw", $"{OutputFolder}\\{fn}.bin", true);

                return;
            }


            //private void EmergencyRender()

            //{
            //    using (RawSourceWaveStream raw = new RawSourceWaveStream(srcStream, outFormat))
            //    {
            //        //Convert to signed 8bit.
            //        raw.Seek(0, SeekOrigin.Begin);
            //        int len = 0;
            //        List<sbyte> data = new List<sbyte>();
            //        for (; len < raw.Length; len++)
            //        {
            //            byte[] tmp = new byte[12];
            //            raw.Read(tmp, 0, 12);
            //            len += 12;
            //            for (int i = 0; i < 12; i++)
            //            {
            //                sbyte n = Convert.ToSByte(tmp[i] - 128);
            //                data.Add(n);
            //            }


            //        }                    //Generate 
            //                             //Write it
            //        string fn = srcAudio.Name.Replace(".wav", "");
            //        using (FileStream fs = new FileStream($"{OutputFolder}\\{fn}.raw", FileMode.OpenOrCreate))
            //        using (BinaryWriter bw = new BinaryWriter(fs))
            //        {
            //            for (len = 0; len < data.Count; len++)
            //            {
            //                bw.Write(data[len]);
            //            }
            //            bw.Close();
            //        }

            //        ROM.MakeSource(fn, data.ToArray(), OutputFolder);
            //        ROM.Write(OutputFolder, fn);

            //    }
            //}

        }

        /// <summary>
        /// Stores the audio as a real MP3 file (see Kinomet.cs, which encodes
        /// audio_outputmain.wav to audio_outputmain.mp3 via ffmpeg/libmp3lame before
        /// calling Render() with audiov==3). Unlike V0/V1/V2, which store raw or
        /// lightly RLE/LZ-compressed 8-bit PCM, this keeps the compressed MP3 bytes
        /// as-is -- MP3 typically compresses 8-15x smaller than that PCM, which is
        /// the actual fix for "videos are huge due to audio". Decoding happens at
        /// playback time (see KiNomet/AudioV3.cpp).
        /// </summary>
        private void RenderAudioV3()
        {
            FileInfo srcAudio = new FileInfo(srcFile);

            if (srcAudio.Extension.ToLower() != ".mp3")
            {
                Console.WriteLine($"RenderAudioV3 expects an already-encoded .mp3 file, got {srcAudio.Extension}");
                return;
            }

            byte[] mp3Bytes = File.ReadAllBytes(srcFile);
            if (mp3Bytes == null || mp3Bytes.Length == 0)
            {
                Console.WriteLine("MP3 source is empty or missing.");
                return;
            }

            AudioHeader aHdr = new AudioHeader(0x41555633, (uint)mp3Bytes.Length, (uint)mp3Bytes.Length, (ushort)audiov, (ushort)fps, (uint)mp3freq);

            string fn = srcAudio.Name.Replace(srcAudio.Extension, "");
            if (File.Exists($"{OutputFolder}\\{fn}.raw")) File.Delete($"{OutputFolder}\\{fn}.raw");
            using (FileStream fs = new FileStream($"{OutputFolder}\\{fn}.raw", FileMode.OpenOrCreate))
            using (BinaryWriter bw = new BinaryWriter(fs))
            {
                byte[] fbuffer = new byte[AudioHeader.GetHdrSize()];
                Util.Memset(fbuffer, 0, fbuffer.Length);
                bw.Write(fbuffer);

                bw.Write(mp3Bytes);

                aHdr.compressedlength = (uint)mp3Bytes.Length;
                aHdr.Write(bw);

                bw.Close();
            }

            Console.WriteLine($"MP3 audio: {mp3Bytes.Length} bytes @ {mp3Bitrate}kbps");

            // Shipped as a raw binary (GBA links data/<fn>.bin; Windows loads it at runtime).
            File.Copy($"{OutputFolder}\\{fn}.raw", $"{OutputFolder}\\{fn}.bin", true);
        }

        // Step/index tables and the encode algorithm below MUST stay bit-for-bit
        // identical to KiNomet/adpcm_decode.c's kAdpcmStepTable/kAdpcmIndexTable/
        // adpcm_decode(). Both sides were derived from, and checked bit-exact
        // against, the same Python reference prototype before either was
        // written -- see adpcm_decode.h's module comment for why this is a
        // from-scratch 8-bit-domain table rather than the standard 16-bit IMA
        // table scaled down. If you touch one side, mirror the change on the
        // other, or every AudioV4 track will decode to noise.
        private static readonly int[] AdpcmStepTable = {
              1,  2,  3,  4,  5,  6,  7,  8,  9, 10,
             11, 12, 13, 14, 15, 16, 17, 18, 19, 20,
             21, 22, 23, 24, 25, 26, 27, 28, 29, 30,
             31, 32, 33, 34, 35, 36, 38, 42, 46, 51,
             57, 63, 69, 77, 85, 94,104,115,127,
        };
        private static readonly int[] AdpcmIndexTable = { -1, -1, -1, -1, 2, 4, 6, 8 };

        private static int AdpcmClamp(int v, int lo, int hi) => v < lo ? lo : (v > hi ? hi : v);

        /// <summary>
        /// Encodes 8-bit signed PCM into the 4-bit ADPCM nibble stream AudioV4 /
        /// adpcm_decode.c expect (2 samples/byte, high nibble first). valpred/index
        /// persist across the WHOLE track, matching adpcm_state_t's lifetime on the
        /// decode side (AudioV4.h) -- resetting them per chunk would re-sync against
        /// a decoder that never resets and audibly degrade quality at every frame
        /// boundary. The nibble stream itself IS flushed to a byte boundary at the
        /// end of every chunkSize-sample chunk (padding with a zero low nibble if
        /// chunkSize happens to be odd for this fps), because AudioV4::DecodeMore()
        /// also starts each GetNextFrame() call on a fresh byte. chunkSize = freq/fps
        /// is even for this project's actual fps targets (e.g. 10512/15 = 700), so
        /// that padding is a correctness guard for other fps values, not a
        /// routinely-exercised path.
        /// </summary>
        private static byte[] AdpcmEncodeTrack(List<sbyte> pcm, int targetFps)
        {
            int chunkSize = targetFps > 0 ? freq / targetFps : freq;
            if (chunkSize < 1) chunkSize = 1;

            using (MemoryStream outStream = new MemoryStream())
            {
                int valpred = 0;
                int index = 0;
                int pos = 0;
                int n = pcm.Count;

                while (pos < n)
                {
                    int take = Math.Min(chunkSize, n - pos);
                    int step = AdpcmStepTable[index];
                    int? pendingHi = null;

                    for (int i = 0; i < take; i++)
                    {
                        int sample = pcm[pos + i];
                        int diff = sample - valpred;
                        int sign = diff < 0 ? 8 : 0;
                        if (sign != 0) diff = -diff;

                        int vpdiff = step >> 3;
                        int delta = 0;
                        int d = diff;
                        int t = step;
                        if (d >= t) { delta = 4; d -= t; vpdiff += t; }
                        t >>= 1;
                        if (d >= t) { delta |= 2; d -= t; vpdiff += t; }
                        t >>= 1;
                        if (d >= t) { delta |= 1; vpdiff += t; }

                        if (sign != 0) valpred -= vpdiff; else valpred += vpdiff;
                        valpred = AdpcmClamp(valpred, -128, 127);

                        delta |= sign;
                        index = AdpcmClamp(index + AdpcmIndexTable[delta & 7], 0, AdpcmStepTable.Length - 1);
                        step = AdpcmStepTable[index];

                        if (pendingHi == null)
                        {
                            pendingHi = delta;
                        }
                        else
                        {
                            outStream.WriteByte((byte)(((pendingHi.Value << 4) & 0xF0) | (delta & 0x0F)));
                            pendingHi = null;
                        }
                    }
                    if (pendingHi != null)
                    {
                        outStream.WriteByte((byte)((pendingHi.Value << 4) & 0xF0));
                    }

                    pos += take;
                }

                return outStream.ToArray();
            }
        }

        /// <summary>
        /// Stores audio as 4-bit ADPCM (see adpcm_decode.h/.c, AudioV4.h/.cpp).
        /// Half the size of raw 8-bit PCM (AudioV0/V1/V2's uncompressed case) with
        /// much better quality than those codecs' RLE/LZ-on-raw-PCM fallback, and --
        /// unlike AudioV3/MP3, whose real GBA decoder is still a stub -- actually
        /// produces audible output on real hardware today. See AudioV4.h's class
        /// comment for the full tradeoff.
        /// </summary>
        private void RenderAudioV4()
        {
            FileInfo srcAudio = new FileInfo(srcFile);

            List<sbyte> srcStream = DecodeFile(srcAudio);
            if (srcStream == null)
            {
                Console.WriteLine($"{srcAudio.Extension} is an unsupported format");
                return;
            }

            byte[] encoded = AdpcmEncodeTrack(srcStream, fps);

            AudioHeader aHdr = new AudioHeader(0x41555634, (uint)encoded.Length, (uint)srcAudio.Length, (ushort)audiov, (ushort)fps, (uint)freq);

            string fn = srcAudio.Name.Replace(srcAudio.Extension, "");
            if (File.Exists($"{OutputFolder}\\{fn}.raw")) File.Delete($"{OutputFolder}\\{fn}.raw");
            using (FileStream fs = new FileStream($"{OutputFolder}\\{fn}.raw", FileMode.OpenOrCreate))
            using (BinaryWriter bw = new BinaryWriter(fs))
            {
                byte[] fbuffer = new byte[AudioHeader.GetHdrSize()];
                Util.Memset(fbuffer, 0, fbuffer.Length);
                bw.Write(fbuffer);

                bw.Write(encoded);

                aHdr.compressedlength = (uint)encoded.Length;
                aHdr.Write(bw);

                bw.Close();
            }

            double ratio = encoded.Length > 0 ? (double)srcStream.Count / encoded.Length : 0;
            Console.WriteLine($"ADPCM audio: {srcStream.Count} PCM bytes -> {encoded.Length} bytes ({ratio:0.00}x)");

            // Shipped as a raw binary (GBA links data/<fn>.bin; Windows loads it at runtime).
            File.Copy($"{OutputFolder}\\{fn}.raw", $"{OutputFolder}\\{fn}.bin", true);
        }

        // Step/index tables and the encode algorithm below MUST stay bit-for-bit
        // identical to KiNomet/adpcm3_decode.c's kAdpcm3StepTable/kAdpcm3IndexTable/
        // adpcm3_decode(). Both sides were derived from, and checked bit-exact
        // against, the same Python reference prototype before either was written.
        // AudioV5 is a 3-bit sibling of AudioV4's 4-bit ADPCM above: sign bit +
        // 2-bit magnitude (4 levels) instead of sign + 3-bit magnitude (8 levels),
        // so these tables are NOT AdpcmStepTable/AdpcmIndexTable truncated -- they
        // were re-picked by a fresh search (see AudioV5.h's class comment for the
        // measured size/SNR tradeoff) because halving the magnitude resolution
        // changes which step sizes are actually reachable per adaptation step. If
        // you touch one side, mirror the change on the other, or every AudioV5
        // track will decode to noise.
        private static readonly int[] Adpcm3StepTable = {
              1,  2,  3,  4,  5,  6,  7,  8,  9, 10,
             11, 12, 13, 14, 15, 16, 18, 20, 23, 26,
             30, 34, 39, 44, 50, 57, 65, 74, 84, 96,
            109,124,
        };
        private static readonly int[] Adpcm3IndexTable = { -2, -1, 1, 1 };
        private const int Adpcm3CodesPerWord = 10;

        /// <summary>
        /// Encodes 8-bit signed PCM into the 3-bit ADPCM code stream AudioV5 /
        /// adpcm3_decode.c expect: codes packed 10-per-32-bit-little-endian-word
        /// (3 bits each, low 30 bits of the word; top 2 bits always zero), every
        /// word fully self-contained so the decoder can pull a whole group of 10
        /// samples from a single aligned 32-bit load (see adpcm3_decode.h's module
        /// comment for why -- this is the part of the design that keeps the extra
        /// compression from costing meaningful decode-side CPU).
        ///
        /// valpred/index persist across the WHOLE track, exactly like
        /// AdpcmEncodeTrack above -- only the WORD boundary is flushed at the end
        /// of every chunkSize-sample chunk (zero-padding the final partial group
        /// of codes up to a full word if chunkSize isn't a multiple of 10), because
        /// AudioV5::DecodeMore() needs every chunk it reads to start on a 4-byte-
        /// aligned offset. Resetting valpred/index per chunk (instead of just the
        /// packing) would re-sync against a decoder that never resets and audibly
        /// degrade quality at every frame boundary, same as AudioV4.
        /// </summary>
        private static byte[] Adpcm3EncodeTrack(List<sbyte> pcm, int targetFps)
        {
            int chunkSize = targetFps > 0 ? freq / targetFps : freq;
            if (chunkSize < 1) chunkSize = 1;

            using (MemoryStream outStream = new MemoryStream())
            {
                int valpred = 0;
                int index = 0;
                int pos = 0;
                int n = pcm.Count;

                while (pos < n)
                {
                    int take = Math.Min(chunkSize, n - pos);
                    int step = Adpcm3StepTable[index];

                    uint word = 0;
                    int codesInWord = 0;

                    for (int i = 0; i < take; i++)
                    {
                        int sample = pcm[pos + i];
                        int diff = sample - valpred;
                        int sign = diff < 0 ? 4 : 0;
                        if (sign != 0) diff = -diff;

                        int vpdiff = step >> 2;
                        int mag = 0;
                        int d = diff;
                        int t = step;
                        if (d >= t) { mag = 2; d -= t; vpdiff += t; }
                        t >>= 1;
                        if (d >= t) { mag |= 1; vpdiff += t; }

                        if (sign != 0) valpred -= vpdiff; else valpred += vpdiff;
                        valpred = AdpcmClamp(valpred, -128, 127);

                        int code = sign | mag;
                        index = AdpcmClamp(index + Adpcm3IndexTable[mag], 0, Adpcm3StepTable.Length - 1);
                        step = Adpcm3StepTable[index];

                        word |= ((uint)code & 7) << (3 * codesInWord);
                        codesInWord++;
                        if (codesInWord == Adpcm3CodesPerWord)
                        {
                            outStream.Write(BitConverter.GetBytes(word), 0, 4);
                            word = 0;
                            codesInWord = 0;
                        }
                    }
                    if (codesInWord > 0)
                    {
                        // Flush this chunk's final partial group, zero-padded, to
                        // its own whole word -- the alignment contract
                        // AudioV5::DecodeMore() relies on between chunks.
                        outStream.Write(BitConverter.GetBytes(word), 0, 4);
                    }

                    pos += take;
                }

                return outStream.ToArray();
            }
        }

        /// <summary>
        /// Stores audio as 3-bit ADPCM (see adpcm3_decode.h/.c, AudioV5.h/.cpp).
        /// 2.5:1 over raw 8-bit PCM -- 25% smaller than AudioV4's 4-bit ADPCM for
        /// the same source -- traded against ~1.4dB lower measured SNR. Pick this
        /// over AudioV4 when the extra headroom in a size budget matters more than
        /// the small extra quantization noise; see AudioV5.h's class comment.
        /// </summary>
        private void RenderAudioV5()
        {
            FileInfo srcAudio = new FileInfo(srcFile);

            List<sbyte> srcStream = DecodeFile(srcAudio);
            if (srcStream == null)
            {
                Console.WriteLine($"{srcAudio.Extension} is an unsupported format");
                return;
            }

            byte[] encoded = Adpcm3EncodeTrack(srcStream, fps);

            AudioHeader aHdr = new AudioHeader(0x41555635, (uint)encoded.Length, (uint)srcAudio.Length, (ushort)audiov, (ushort)fps, (uint)freq);

            string fn = srcAudio.Name.Replace(srcAudio.Extension, "");
            if (File.Exists($"{OutputFolder}\\{fn}.raw")) File.Delete($"{OutputFolder}\\{fn}.raw");
            using (FileStream fs = new FileStream($"{OutputFolder}\\{fn}.raw", FileMode.OpenOrCreate))
            using (BinaryWriter bw = new BinaryWriter(fs))
            {
                byte[] fbuffer = new byte[AudioHeader.GetHdrSize()];
                Util.Memset(fbuffer, 0, fbuffer.Length);
                bw.Write(fbuffer);

                bw.Write(encoded);

                aHdr.compressedlength = (uint)encoded.Length;
                aHdr.Write(bw);

                bw.Close();
            }

            double ratio = encoded.Length > 0 ? (double)srcStream.Count / encoded.Length : 0;
            Console.WriteLine($"ADPCM3 audio: {srcStream.Count} PCM bytes -> {encoded.Length} bytes ({ratio:0.00}x)");

            // Shipped as a raw binary (GBA links data/<fn>.bin; Windows loads it at runtime).
            File.Copy($"{OutputFolder}\\{fn}.raw", $"{OutputFolder}\\{fn}.bin", true);
        }
        /// <summary>
        /// Stores audio as AudioV6 ("delta-VQ"): a per-clip-trained scalar delta
        /// codebook (8- or 16-level, picked per chunk by whichever compresses
        /// smaller after BIOS LZ77) instead of AudioV4/V5's fixed ADPCM step
        /// tables -- see KiNomet/audiov6_decode.h for the full wire-format design
        /// and KinoMetGUI/kvc1_tools/audiov6_encoder.py for the actual encoder and
        /// the whole-clip/15-window validation behind picking this over plain
        /// ADPCM (smaller AND a higher measured SNR on the project's real test
        /// clip, not just a straight size-for-quality trade like AudioV5 is).
        ///
        /// Unlike AudioV4/V5 above, the actual compression is NOT implemented
        /// here: this project has no dotnet/mono available in the environment
        /// this codec was developed and verified in, so real compression logic
        /// written directly in C# would have shipped untested. Instead this
        /// shells out to audiov6_encoder.py -- the same RunPython/script-discovery
        /// pattern Kinomet.cs already uses to invoke kvc1_encoder.py for video --
        /// which WAS run and checked bit-exact, sample for sample, against the
        /// real GBA-side decoder (audiov6_decode.c) on the full real test clip
        /// before this was wired in.
        /// </summary>
        private void RenderAudioV6()
        {
            FileInfo srcAudio = new FileInfo(srcFile);

            List<sbyte> srcStream = DecodeFile(srcAudio);
            if (srcStream == null)
            {
                Console.WriteLine($"{srcAudio.Extension} is an unsupported format");
                return;
            }

            string fn = srcAudio.Name.Replace(srcAudio.Extension, "");
            // Two temp files handed to/from the Python encoder: raw signed-8-bit
            // PCM in, the AudioV6 payload (codebooks + n_samples + chunks, no
            // AudioHeader yet -- that's added below, same as every other codec
            // here) out. Both are cleaned up once the payload's been read.
            string pcmPath = $"{OutputFolder}\\{fn}_av6_pcm8.raw";
            string payloadPath = $"{OutputFolder}\\{fn}_av6_payload.bin";

            using (FileStream pcmFs = new FileStream(pcmPath, FileMode.Create))
            using (BinaryWriter pcmBw = new BinaryWriter(pcmFs))
            {
                foreach (sbyte s in srcStream) pcmBw.Write(s);
            }

            byte[] encoded;
            try
            {
                string encoderScript = FindAudioV6Encoder();
                if (encoderScript == null)
                {
                    Console.WriteLine($"Could not find kvc1_tools\\audiov6_encoder.py next to {AppDomain.CurrentDomain.BaseDirectory} or in any parent folder. Rebuild so the scripts are copied to the output folder.");
                    return;
                }
                if (File.Exists(payloadPath)) File.Delete(payloadPath);
                string encoderArgs = $"\"{encoderScript}\" \"{pcmPath}\" \"{payloadPath}\" --freq {freq}";
                // Reuses Kinomet.cs's RunPython (py -3 / python / python3 probing,
                // 9009 = no working interpreter) rather than duplicating it --
                // unlike FindKvc1Encoder, which is hardcoded to one script name,
                // RunPython already just takes a command line, so there was
                // nothing codec-specific to re-derive.
                string encoderLog = Kinomet.RunPython(encoderArgs, out int encoderExit);
                if (encoderLog.Length > 0) Console.WriteLine(encoderLog);
                if (encoderExit != 0 || !File.Exists(payloadPath))
                {
                    Console.WriteLine($"audiov6_encoder.py failed (exit code {encoderExit}). It needs Python 3 with numpy.");
                    return;
                }
                encoded = File.ReadAllBytes(payloadPath);
            }
            finally
            {
                if (File.Exists(pcmPath)) File.Delete(pcmPath);
                if (File.Exists(payloadPath)) File.Delete(payloadPath);
            }

            AudioHeader aHdr = new AudioHeader(0x41555636, (uint)encoded.Length, (uint)srcAudio.Length, (ushort)audiov, (ushort)fps, (uint)freq);

            if (File.Exists($"{OutputFolder}\\{fn}.raw")) File.Delete($"{OutputFolder}\\{fn}.raw");
            using (FileStream fs = new FileStream($"{OutputFolder}\\{fn}.raw", FileMode.OpenOrCreate))
            using (BinaryWriter bw = new BinaryWriter(fs))
            {
                byte[] fbuffer = new byte[AudioHeader.GetHdrSize()];
                Util.Memset(fbuffer, 0, fbuffer.Length);
                bw.Write(fbuffer);

                bw.Write(encoded);

                aHdr.compressedlength = (uint)encoded.Length;
                aHdr.Write(bw);

                bw.Close();
            }

            double ratio = encoded.Length > 0 ? (double)srcStream.Count / encoded.Length : 0;
            Console.WriteLine($"AudioV6 (delta-VQ): {srcStream.Count} PCM bytes -> {encoded.Length} bytes ({ratio:0.00}x)");

            // Shipped as a raw binary (GBA links data/<fn>.bin; Windows loads it at runtime).
            File.Copy($"{OutputFolder}\\{fn}.raw", $"{OutputFolder}\\{fn}.bin", true);
        }

        /// <summary>
        /// Locates kvc1_tools\audiov6_encoder.py, the same way Kinomet.cs's
        /// FindKvc1Encoder locates kvc1_encoder.py: normally copied next to the
        /// exe by the build, but walks up parent folders too so running from
        /// bin\Debug against the source tree also works. Kept separate from
        /// FindKvc1Encoder (rather than parameterizing it) since that method is
        /// private to a different class and hardcodes its one target filename;
        /// duplicating this ~10-line walk is cheaper and lower-risk than
        /// widening and re-threading its signature for a second caller.
        /// </summary>
        private static string FindAudioV6Encoder()
        {
            var dir = new DirectoryInfo(AppDomain.CurrentDomain.BaseDirectory);
            while (dir != null)
            {
                foreach (var sub in new[] { "kvc1_tools", Path.Combine("KinoMetGUI", "kvc1_tools") })
                {
                    string candidate = Path.Combine(dir.FullName, sub, "audiov6_encoder.py");
                    if (File.Exists(candidate)) return candidate;
                }
                dir = dir.Parent;
            }
            return null;
        }
    }
}
