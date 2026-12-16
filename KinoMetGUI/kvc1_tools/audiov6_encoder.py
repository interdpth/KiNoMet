#!/usr/bin/env python3
"""
AudioV6 ("delta-VQ") encoder -- the Python half of the new audio codec.

Why Python at all, when AudioV4/V5's encoders live inline in RenderAudio.cs?
Because this project has no dotnet/mono available anywhere it's built from
this chat, so any encoder logic written directly in C# can't be run or
checked here. RenderAudioV6() in RenderAudio.cs instead shells out to this
script -- the same pattern Kinomet.cs already uses to invoke
kvc1_encoder.py for video (RunPython/FindKvc1Encoder) -- so the one new
piece of real algorithmic complexity (codebook training, chunked
adaptive-width packing, LZ77) is something that was actually run and
checked against the real GBA-side decoder (audiov6_decode.c) before it
shipped, instead of untestable C#.

Design (see KiNomet/audiov6_decode.h for the full wire-format doc and the
exact chunk header/codebook/packing layout this must match byte for byte):

  1. delta[i] = sample[i] - valpred, where valpred is the running
     reconstructed signal (not the raw original) -- the "once you have
     that delta" step from the original ask.
  2. Train two small whole-clip codebooks via a 1D Lloyd-Max scalar
     quantizer -- 8 levels (3-bit) and 16 levels (4-bit) -- on the actual
     delta distribution of THIS clip ("index all unique audio samples"),
     the same tool KVC1 video already uses for its greyscale palette, just
     in 1D instead of 3D. The trained centroids are rounded to int8 BEFORE
     any encoding happens, and every arithmetic step after that is done in
     exact integer (int8-range) math -- not float -- so the reconstructed
     trajectory this script computes is bit-identical to what
     audiov6_decode.c's integer valpred will produce on real hardware.
     (Encoding against a float codebook/accumulator instead would let the
     encoder's and decoder's reconstructed signals silently drift apart
     over a long clip, since each step's code choice depends on the exact
     value of the previous step's reconstruction.)
  3. Re-encode the whole clip once per codebook width with a greedy
     sequential nearest-codeword search against the running predictor
     (continuous valpred across the whole stream, carried across chunk
     boundaries exactly like the GBA decoder's audiov6_reader_t.valpred).
  3b. Two-pass refinement (build_payload's `refine` argument, on by
     default): step 2's codebooks are trained on the RAW backward
     differences of the original signal (sample[i] - sample[i-1]) -- a
     shape estimate, not what the quantizer actually sees once valpred
     drift and per-chunk width switches are in the picture. So pass 1 does
     one full real encode (exactly steps 3-5 below) with those initial
     codebooks, which also decides, per chunk, whether 3-bit or 4-bit
     compresses smaller -- then each codebook is RETRAINED (same Lloyd-Max
     quantizer) on the real target_delta values (sample[i] - actual
     running valpred) from only the chunks that pass 1 actually assigned
     to that width, i.e. the genuine on-device quantization targets rather
     than a zeroth-order proxy for them. Pass 2 re-encodes the whole clip
     again from scratch with the refined codebooks -- that second pass's
     output is what actually gets written out. A width that pass 1 never
     chose for any chunk has no real deltas to refine against, so its
     codebook is left as the initial (raw-backward-diff-trained) one.
  4. Split into fixed-size chunks (AUDIOV6_CHUNK_SAMPLES, chosen so every
     chunk's packed bytes fit in the GBA decoder's 4096-byte scratch
     buffer at EITHER bit width -- see audiov6_decode.h's AUDIOV6_CHUNK_CAP).
     Pack each chunk's codes LSB-first into little-endian 32-bit words,
     10-per-word at 3-bit / 8-per-word at 4-bit (adpcm3_decode.c's existing
     convention, reused here).
  5. Per chunk, independently: run the project's existing GBA BIOS LZ77
     compressor (ported in gba_lz77.py, already used for KVC1 video chunks)
     over BOTH the 3-bit-packed and 4-bit-packed bytes, falling back to
     stored (tag 0) for whichever width if LZ77 doesn't shrink it, then
     keep whichever of the two widths ends up smaller overall -- the
     "swap between 3bit and 4bit if the end compression is better" check,
     confirmed worthwhile (~0.3-0.6% extra, ~free) across a 15-window
     whole-clip validation sweep before this was built.

Bit-exactness against KiNomet/audiov6_decode.c was checked by round-tripping
this script's own output through a small standalone decoder test built with
gcc (off-GBA kvc1_decompress_stream path) -- see the test harness run
alongside this file.
"""
import argparse
import bisect
import struct
import sys
import numpy as np

sys.path.insert(0, ".")
import gba_lz77  # noqa: E402

# Must match AUDIOV6_CHUNK_CAP (4096 bytes) in KiNomet/audiov6_decode.h:
# worst case is 4-bit packing (8 codes/word), so the largest safe chunk is
# 8 * (4096/4) = 8192 samples -- also safe for 3-bit (10 codes/word, so a
# 3-bit chunk of the same sample count packs into FEWER bytes, not more).
AUDIOV6_CHUNK_SAMPLES = 8192

CODES_PER_WORD = {3: 10, 4: 8}


def lloyd_max_1d(values, weights, n_levels, iters=40):
    """Trains an N-level scalar quantizer on a weighted histogram of values.
    Returns sorted codebook (float; the caller rounds to int8 before this
    is actually used for encoding -- see module docstring point 2)."""
    values = values.astype(np.float64)
    weights = weights.astype(np.float64)
    order = np.argsort(values)
    v, w = values[order], weights[order]
    cw = np.cumsum(w)
    total = cw[-1]
    targets = (np.arange(n_levels) + 0.5) / n_levels * total
    idx = np.clip(np.searchsorted(cw, targets), 0, len(v) - 1)
    codebook = np.unique(v[idx])
    while len(codebook) < n_levels:
        codebook = np.append(codebook, codebook[-1] + 1)
    codebook = np.sort(codebook)[:n_levels]

    for _ in range(iters):
        d = np.abs(values[:, None] - codebook[None, :])
        assign = np.argmin(d, axis=1)
        new_codebook = codebook.copy()
        changed = False
        for k in range(n_levels):
            m = assign == k
            if m.any():
                c = np.average(values[m], weights=weights[m])
                if abs(c - codebook[k]) > 1e-6:
                    changed = True
                new_codebook[k] = c
        codebook = np.sort(new_codebook)
        if not changed:
            break
    return codebook


def train_codebook(samples: np.ndarray, n_levels: int) -> np.ndarray:
    deltas = np.diff(samples.astype(np.int32), prepend=0)
    vals, counts = np.unique(deltas, return_counts=True)
    return lloyd_max_1d(vals.astype(np.float64), counts.astype(np.float64), n_levels)


def quantize_codebook_i8(codebook_f):
    """Rounds a trained float codebook to the exact int8 values that will
    be embedded in the file and used by the real decoder. Order-preserving
    (rounding is monotonic), so the result is still ascending."""
    return [int(x) for x in np.clip(np.round(codebook_f), -128, 127).astype(np.int64)]


def encode_chunk(samples_chunk: np.ndarray, codebook_i8, valpred_start: int,
                  clamp_lo=-128, clamp_hi=127):
    """Greedy sequential encode of ONE chunk against the running
    reconstructed predictor, in exact integer arithmetic throughout (see
    module docstring point 2 for why this must not be float). Starts from
    an explicit `valpred_start` rather than always 0: with per-chunk
    adaptive width, the real decoder enters this chunk with whatever
    valpred the PREVIOUS chunk's chosen width actually left it at, which
    depends on that chunk's own quantization error -- it is NOT the same
    as the value a hypothetical all-one-width encode of the whole clip
    would have reached by this point (an earlier version of this encoder
    ran two independent whole-clip passes, one per width, and spliced
    chunks out of whichever happened to compress smaller; that silently
    desynced the moment two consecutive chunks picked different widths,
    since each pass's internal valpred trajectory only agrees with the
    other's by coincidence -- caught by round-tripping real encoder output
    through the actual GBA-side decoder and diffing sample-for-sample).

    Nearest-codeword search uses the standard sorted-codebook
    decision-boundary trick (bisect on the midpoints between adjacent
    entries) instead of an argmin over the whole codebook every sample --
    same result, far cheaper per sample over a multi-million-sample clip.

    Returns (codes[uint8 np array], decoded[int8 np array], valpred_end,
    deltas[int32 np array] -- the raw pre-quantization target_delta for
    each sample, i.e. sample[i] minus the real valpred at that step; used
    by build_payload's two-pass refinement to retrain the codebook on
    what was actually asked of it, not a proxy -- and n_sat, how many of
    this chunk's samples landed on the codebook's lowest or highest entry.
    A high n_sat means the codebook's range doesn't actually cover the
    deltas this chunk needs -- see build_payload's refinement sanity
    check)."""
    cb = list(codebook_i8)  # ascending, int8-range
    n_levels = len(cb)
    midpoints = [(cb[i] + cb[i + 1]) / 2.0 for i in range(n_levels - 1)]
    n = len(samples_chunk)
    samples_list = samples_chunk.astype(np.int32).tolist()

    codes_list = [0] * n
    decoded_list = [0] * n
    deltas_list = [0] * n  # raw (pre-quantization) targets -- see refine_codebook
    valpred = valpred_start
    for i in range(n):
        target_delta = samples_list[i] - valpred
        deltas_list[i] = target_delta
        k = bisect.bisect_left(midpoints, target_delta)
        codes_list[i] = k
        v = valpred + cb[k]
        if v < clamp_lo:
            v = clamp_lo
        elif v > clamp_hi:
            v = clamp_hi
        valpred = v
        decoded_list[i] = v

    codes_arr = np.array(codes_list, dtype=np.uint8)
    n_sat = int(np.count_nonzero((codes_arr == 0) | (codes_arr == n_levels - 1)))
    return (codes_arr, np.array(decoded_list, dtype=np.int8),
            valpred, np.array(deltas_list, dtype=np.int32), n_sat)


def pack_words(codes: np.ndarray, width: int) -> bytes:
    """LSB-first little-endian word packing, matching audiov6_decode.c's
    unpacking exactly: codes_per_word codes per 32-bit word, code k occupies
    bits [k*width, k*width+width)."""
    cpw = CODES_PER_WORD[width]
    n = len(codes)
    n_words = (n + cpw - 1) // cpw
    padded = np.zeros(n_words * cpw, dtype=np.uint32)
    padded[:n] = codes.astype(np.uint32)
    groups = padded.reshape(n_words, cpw)
    words = np.zeros(n_words, dtype=np.uint32)
    for j in range(cpw):
        words |= (groups[:, j] & ((1 << width) - 1)) << (j * width)
    return words.astype("<u4").tobytes()


def snr_db(orig, decoded):
    orig = orig.astype(np.float64)
    decoded = decoded.astype(np.float64)
    noise_p = np.mean((orig - decoded) ** 2)
    sig_p = np.mean(orig ** 2)
    return 999.0 if noise_p == 0 else 10 * np.log10(sig_p / noise_p)


def encode_chunk_candidate(codes_slice: np.ndarray, width: int):
    """Returns (tag, payload_bytes) -- the smaller of stored vs BIOS-LZ77
    for this chunk's packed codes, same per-chunk fallback KVC1 video
    chunks already use."""
    packed = pack_words(codes_slice, width)
    comp = gba_lz77.compress(packed)
    if len(comp) < len(packed):
        return 1, comp
    return 0, packed


def refine_codebook(deltas: np.ndarray, n_levels: int, fallback_i8):
    """Retrains a codebook on the real target_delta values a first encode
    pass actually produced for the chunks assigned to it (see module
    docstring point 3b), instead of the raw-backward-difference proxy
    train_codebook uses. If this width was never actually chosen for any
    chunk in that pass, there's nothing real to refine against -- keep the
    initial codebook rather than training on an empty/meaningless sample."""
    if deltas.size == 0:
        return fallback_i8
    vals, counts = np.unique(deltas, return_counts=True)
    refined_f = lloyd_max_1d(vals.astype(np.float64), counts.astype(np.float64), n_levels)
    return quantize_codebook_i8(refined_f)


def _encode_all_chunks(samples: np.ndarray, cb3_i8, cb4_i8, collect_deltas: bool):
    """Runs the real per-chunk encode (steps 3-5 of the module docstring)
    once against the given codebooks: per chunk, tries both widths from
    the same real running valpred, keeps whichever compresses smaller, and
    carries that chunk's real valpred forward. Used for both the
    refinement pass (collect_deltas=True, to harvest real quantization
    targets) and the final output pass (collect_deltas=False).

    Returns (payload_body[bytes, no header], full_decoded[int8 array],
    used_3bit, used_4bit, sat_3bit, sat_4bit, deltas3[int32 array or
    None], deltas4[...]) -- deltas3/deltas4 hold the real target_delta
    values from only the chunks that ended up choosing that width,
    concatenated in playback order; sat_3bit/sat_4bit are the total
    saturated-sample counts (see encode_chunk's docstring) from only the
    samples that ended up on that width, used by build_payload to sanity
    -check a codebook's actual range against what it's really decoding."""
    n_total = len(samples)
    n_chunks = (n_total + AUDIOV6_CHUNK_SAMPLES - 1) // AUDIOV6_CHUNK_SAMPLES
    used_3bit = 0
    used_4bit = 0
    sat_3bit = 0
    sat_4bit = 0
    valpred = 0  # single real predictor state, carried across every chunk
    full_decoded = np.empty(n_total, dtype=np.int8)
    out = bytearray()
    deltas3_parts = [] if collect_deltas else None
    deltas4_parts = [] if collect_deltas else None

    for ci in range(n_chunks):
        s = ci * AUDIOV6_CHUNK_SAMPLES
        e = min(s + AUDIOV6_CHUNK_SAMPLES, n_total)
        chunk_samples = samples[s:e]

        # Both candidates start from the SAME real valpred (wherever the
        # previous chunk's chosen width actually left it) -- this is the
        # fix for the cross-width desync bug described in encode_chunk's
        # docstring.
        codes3, dec3, vp3, d3, sat3 = encode_chunk(chunk_samples, cb3_i8, valpred)
        codes4, dec4, vp4, d4, sat4 = encode_chunk(chunk_samples, cb4_i8, valpred)

        tag3, payload3 = encode_chunk_candidate(codes3, 3)
        tag4, payload4 = encode_chunk_candidate(codes4, 4)

        if len(payload3) <= len(payload4):
            width, tag, payload = 3, tag3, payload3
            valpred = vp3
            full_decoded[s:e] = dec3
            used_3bit += 1
            sat_3bit += sat3
            if collect_deltas:
                deltas3_parts.append(d3)
        else:
            width, tag, payload = 4, tag4, payload4
            valpred = vp4
            full_decoded[s:e] = dec4
            used_4bit += 1
            sat_4bit += sat4
            if collect_deltas:
                deltas4_parts.append(d4)

        out += struct.pack("<BBHII", tag, width, 0, e - s, len(payload))
        out += payload
        pad = (-len(payload)) % 4
        if pad:
            out += b"\x00" * pad

    if collect_deltas:
        # np.concatenate([]) raises -- a width that never won a single
        # chunk in this pass (common: e.g. a clip quiet/simple enough that
        # 3-bit always compresses smaller) must still yield a valid empty
        # array here, not crash the whole encode.
        deltas3 = np.concatenate(deltas3_parts) if deltas3_parts else np.array([], dtype=np.int32)
        deltas4 = np.concatenate(deltas4_parts) if deltas4_parts else np.array([], dtype=np.int32)
    else:
        deltas3 = deltas4 = None
    return bytes(out), full_decoded, used_3bit, used_4bit, sat_3bit, sat_4bit, deltas3, deltas4


# Refinement is rejected (falls back to the unrefined, whole-clip-trained
# codebook) if it does not measurably help -- see build_payload. A width's
# refinement is trained only on the real deltas from whichever chunks pass 1
# happened to assign to it (a file-size proxy, not a fidelity guarantee), so
# on a clip where that subset isn't representative of the full dynamic range
# a width is actually used for, the retrained codebook can end up far
# narrower than the signal it's asked to decode -- confirmed on real
# ~3.3-minute clips, where a refined 4-bit codebook (int8 range [-128,127])
# came out covering as little as [-4,13], and the chunks the final pass then
# sent through it saturated (landed on that codebook's lowest/highest entry,
# i.e. couldn't actually track the sample) up to 71% of the time -- audible
# as crackle/distortion concentrated in those chunks. SAT_RATE_MAX catches
# that directly (saturation is content-independent, unlike comparing SNR
# across two different chunk-assignment outcomes); SNR_EPS guards against
# refinement that passes the saturation check but still nets out worse.
SAT_RATE_MAX = 0.08
SNR_EPS = 0.05


def build_payload(samples: np.ndarray, freq: int, report=True, refine=True):
    n_total = len(samples)

    # Codebooks are trained once on the whole clip's backward-difference
    # histogram -- a shape estimate, not a simulated trajectory, so it's
    # unaffected by the per-chunk-width bug encode_chunk's docstring
    # describes; that bug was specifically about reusing a precomputed
    # whole-clip *encode*, not about training.
    cb3_i8 = quantize_codebook_i8(train_codebook(samples, 8))
    cb4_i8 = quantize_codebook_i8(train_codebook(samples, 16))

    # Pass 1: a real encode with the initial (unrefined) codebooks. Always
    # run, even when refine=False asks to skip refinement entirely --
    # cheap compared to training/pass 2, and this is also the fallback
    # output if refinement (below) doesn't actually pay for itself.
    (payload1, decoded1, used3_1, used4_1,
     sat3_1, sat4_1, deltas3, deltas4) = _encode_all_chunks(
        samples, cb3_i8, cb4_i8, collect_deltas=refine)
    snr1 = snr_db(samples, decoded1) if report or refine else None

    chosen_cb3, chosen_cb4 = cb3_i8, cb4_i8
    chosen_payload, chosen_used3, chosen_used4 = payload1, used3_1, used4_1
    refine_note = None

    if refine:
        cb3_r = refine_codebook(deltas3, 8, cb3_i8)
        cb4_r = refine_codebook(deltas4, 16, cb4_i8)
        (payload2, decoded2, used3_2, used4_2,
         sat3_2, sat4_2, _, _) = _encode_all_chunks(samples, cb3_r, cb4_r, collect_deltas=False)
        snr2 = snr_db(samples, decoded2)
        sat_rate2 = max(sat3_2 / used3_2 / AUDIOV6_CHUNK_SAMPLES if used3_2 else 0.0,
                         sat4_2 / used4_2 / AUDIOV6_CHUNK_SAMPLES if used4_2 else 0.0)
        # (an approximation when the last chunk is short; good enough for a
        # threshold check -- exact per-sample rates aren't needed here)
        if sat_rate2 <= SAT_RATE_MAX and snr2 >= snr1 - SNR_EPS:
            chosen_cb3, chosen_cb4 = cb3_r, cb4_r
            chosen_payload, chosen_used3, chosen_used4 = payload2, used3_2, used4_2
        else:
            refine_note = (f"rejected: refined codebooks would saturate "
                            f"{sat_rate2:.1%} of samples in their chunks "
                            f"(cap {SAT_RATE_MAX:.0%}) and/or drop SNR "
                            f"{snr1:.2f} -> {snr2:.2f} dB; kept the unrefined "
                            f"codebook instead")

    out = bytearray()
    out += np.array(chosen_cb3, dtype=np.int8).tobytes()
    out += np.array(chosen_cb4, dtype=np.int8).tobytes()
    out += struct.pack("<I", n_total)
    out += chosen_payload

    if report:
        n_chunks = (n_total + AUDIOV6_CHUNK_SAMPLES - 1) // AUDIOV6_CHUNK_SAMPLES
        print(f"[audiov6_encoder] {n_total} samples, {n_chunks} chunks "
              f"({AUDIOV6_CHUNK_SAMPLES} samples/chunk)")
        print(f"  codebook3 (3-bit): {chosen_cb3}")
        print(f"  codebook4 (4-bit): {chosen_cb4}")
        if refine_note is not None:
            print(f"  two-pass refinement: {refine_note}")
            print(f"  whole-clip SNR (unrefined, shipped): {snr1:.2f} dB")
        elif refine:
            print(f"  whole-clip SNR: pass 1 (pre-refinement) {snr1:.2f} dB "
                  f"-> final (refined codebook, shipped): {snr_db(samples, decoded2):.2f} dB")
        else:
            print(f"  whole-clip SNR (actual chosen path): {snr1:.2f} dB")
        print(f"  chunks using 3-bit: {chosen_used3}  4-bit: {chosen_used4}")
        print(f"  payload size: {len(out)} bytes")

    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("input", help="raw signed 8-bit mono PCM file (no header)")
    ap.add_argument("output", help="output path for the AudioV6 payload "
                                    "(codebooks+n_samples+chunks -- RenderAudio.cs wraps this "
                                    "with the usual 20-byte AudioHeader, same as RenderAudioV4)")
    ap.add_argument("--freq", type=int, default=8000, help="sample rate (metadata only; not used by encoding itself)")
    ap.add_argument("--quiet", action="store_true")
    ap.add_argument("--no-refine", action="store_true",
                     help="skip the two-pass codebook refinement (module docstring point 3b) "
                          "and use the raw-backward-diff-trained codebook as-is, single pass")
    args = ap.parse_args()

    samples = np.fromfile(args.input, dtype=np.int8)
    if len(samples) == 0:
        print("error: empty input", file=sys.stderr)
        sys.exit(1)

    payload = build_payload(samples, args.freq, report=not args.quiet, refine=not args.no_refine)
    with open(args.output, "wb") as f:
        f.write(payload)
    if not args.quiet:
        print(f"wrote {args.output} ({len(payload)} bytes)")


if __name__ == "__main__":
    main()
