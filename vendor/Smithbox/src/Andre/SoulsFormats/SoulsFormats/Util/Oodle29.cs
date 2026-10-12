using System;
using System.Runtime.InteropServices;

namespace SoulsFormats
{
    internal class Oodle29 : IOodleCompressor
    {
        public unsafe byte[] Compress(Span<byte> source, Oodle.OodleLZ_Compressor compressor, Oodle.OodleLZ_CompressionLevel level)
        {
            // Oodle 2.9 uses the packed 84-byte options ABI. The shared legacy
            // 48-byte structure omits jobify and the remaining fields, allowing
            // the native encoder to read beyond the allocation. Preserve the
            // complete native defaults, changing only the two seek fields.
            IntPtr defaults = OodleLZ_CompressOptions_GetDefault(compressor, level);
            if (defaults == IntPtr.Zero) throw new InvalidOperationException("Oodle compression defaults unavailable");
            byte[] options = new byte[84];
            Marshal.Copy(defaults, options, 0, options.Length);
            BitConverter.GetBytes(1).CopyTo(options, 8);
            BitConverter.GetBytes(0x40000).CopyTo(options, 12);
            IntPtr pOptions = Marshal.AllocHGlobal(options.Length);

            try
            {
                Marshal.Copy(options, 0, pOptions, options.Length);
                long compressedBufferSizeNeeded = OodleLZ_GetCompressedBufferSizeNeeded(0, source.Length);
                byte[] compBuf = new byte[compressedBufferSizeNeeded];
                fixed (byte* ptr = source)
                {
                    long compLen = OodleLZ_Compress(compressor, ptr, source.Length, compBuf, level, pOptions,
                        IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, 0);
                    if (compLen <= 0 || compLen > compBuf.Length) throw new InvalidOperationException("Oodle compression failed");
                    Array.Resize(ref compBuf, checked((int)compLen));
                    return compBuf;
                }
            }
            finally
            {
                Marshal.FreeHGlobal(pOptions);
            }
        }

        public unsafe Memory<byte> Decompress(Span<byte> source, long uncompressedSize)
        {
            long decodeBufferSize = OodleLZ_GetDecodeBufferSize(0, uncompressedSize, true);
            byte[] rawBuf = new byte[decodeBufferSize];
            fixed (byte* ptr = source)
            {
                long rawLen = OodleLZ_Decompress(ptr, source.Length, rawBuf, uncompressedSize);
                return new Memory<byte>(rawBuf, 0, (int)rawLen);
            }
        }


        /// <param name="compressor"></param>
        /// <param name="rawBuf"></param>
        /// <param name="rawLen"></param>
        /// <param name="compBuf"></param>
        /// <param name="level"></param>
        /// <param name="pOptions">= NULL</param>
        /// <param name="dictionaryBase">= NULL</param>
        /// <param name="lrm">= NULL</param>
        /// <param name="scratchMem">= NULL</param>
        /// <param name="scratchSize">= 0</param>
#if WINDOWS
        [DllImport("oo2core_9_win64.dll", CallingConvention = CallingConvention.StdCall)]
#elif OSX
        [DllImport("liboo2coremac64.2.9.dylib", CallingConvention = CallingConvention.StdCall)]
#elif LINUX
        [DllImport("liboo2corelinux64.so.9", CallingConvention = CallingConvention.StdCall)]
#endif
        private static extern unsafe long OodleLZ_Compress(
            Oodle.OodleLZ_Compressor compressor,
            byte* rawBuf,
            long rawLen,
            [MarshalAs(UnmanagedType.LPArray)]
            byte[] compBuf,
            Oodle.OodleLZ_CompressionLevel level,
            IntPtr pOptions,
            IntPtr dictionaryBase,
            IntPtr lrm,
            IntPtr scratchMem,
            long scratchSize);

        private static unsafe long OodleLZ_Compress(Oodle.OodleLZ_Compressor compressor, byte* rawBuf, long rawLen, byte[] compBuf, Oodle.OodleLZ_CompressionLevel level)
            => OodleLZ_Compress(compressor, rawBuf, rawLen, compBuf, level,
                IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, 0);


        /// <param name="compressor">= OodleLZ_Compressor_Invalid</param>
        /// <param name="lzLevel">= OodleLZ_CompressionLevel_Normal</param>
#if WINDOWS
        [DllImport("oo2core_9_win64.dll", CallingConvention = CallingConvention.StdCall)]
#elif OSX
        [DllImport("liboo2coremac64.2.9.dylib", CallingConvention = CallingConvention.StdCall)]
#elif LINUX
        [DllImport("liboo2corelinux64.so.9", CallingConvention = CallingConvention.StdCall)]
#endif
        public static extern IntPtr OodleLZ_CompressOptions_GetDefault(Oodle.OodleLZ_Compressor compressor, Oodle.OodleLZ_CompressionLevel level);

        /// <param name="compBuf"></param>
        /// <param name="compBufSize"></param>
        /// <param name="rawBuf"></param>
        /// <param name="rawLen"></param>
        /// <param name="fuzzSafe">= OodleLZ_FuzzSafe_Yes</param>
        /// <param name="checkCRC">= OodleLZ_CheckCRC_No</param>
        /// <param name="verbosity">= OodleLZ_Verbosity_None</param>
        /// <param name="decBufBase">= NULL</param>
        /// <param name="decBufSize">= 0</param>
        /// <param name="fpCallback">= NULL</param>
        /// <param name="callbackUserData">= NULL</param>
        /// <param name="decoderMemory">= NULL</param>
        /// <param name="decoderMemorySize">= 0</param>
        /// <param name="threadPhase">= OodleLZ_Decode_Unthreaded</param>
#if WINDOWS
        [DllImport("oo2core_9_win64.dll", CallingConvention = CallingConvention.StdCall)]
#elif OSX
        [DllImport("liboo2coremac64.2.9.dylib", CallingConvention = CallingConvention.StdCall)]
#elif LINUX
        [DllImport("liboo2corelinux64.so.9", CallingConvention = CallingConvention.StdCall)]
#endif
        private static extern unsafe long OodleLZ_Decompress(
            byte* compBuf,
            long compBufSize,
            [MarshalAs(UnmanagedType.LPArray)]
            byte[] rawBuf,
            long rawLen,
            Oodle.OodleLZ_FuzzSafe fuzzSafe,
            Oodle.OodleLZ_CheckCRC checkCRC,
            Oodle.OodleLZ_Verbosity verbosity,
            IntPtr decBufBase,
            long decBufSize,
            IntPtr fpCallback,
            IntPtr callbackUserData,
            IntPtr decoderMemory,
            long decoderMemorySize,
            Oodle.OodleLZ_Decode_ThreadPhase threadPhase);

        private static unsafe long OodleLZ_Decompress(byte* compBuf, long compBufSize, byte[] rawBuf, long rawLen)
            => OodleLZ_Decompress(compBuf, compBufSize, rawBuf, rawLen,
                Oodle.OodleLZ_FuzzSafe.OodleLZ_FuzzSafe_Yes, Oodle.OodleLZ_CheckCRC.OodleLZ_CheckCRC_No, Oodle.OodleLZ_Verbosity.OodleLZ_Verbosity_None,
                IntPtr.Zero, 0, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, 0, Oodle.OodleLZ_Decode_ThreadPhase.OodleLZ_Decode_Unthreaded);


#if WINDOWS
        [DllImport("oo2core_9_win64.dll", CallingConvention = CallingConvention.StdCall)]
#elif OSX
        [DllImport("liboo2coremac64.2.9.dylib", CallingConvention = CallingConvention.StdCall)]
#elif LINUX
        [DllImport("liboo2corelinux64.so.9", CallingConvention = CallingConvention.StdCall)]
#endif
        private static extern long OodleLZ_GetCompressedBufferSizeNeeded(
                byte unk,
                long rawSize);


#if WINDOWS
        [DllImport("oo2core_9_win64.dll", CallingConvention = CallingConvention.StdCall)]
#elif OSX
        [DllImport("liboo2coremac64.2.9.dylib", CallingConvention = CallingConvention.StdCall)]
#elif LINUX
        [DllImport("liboo2corelinux64.so.9", CallingConvention = CallingConvention.StdCall)]
#endif
        private static extern long OodleLZ_GetDecodeBufferSize(
            byte unk,
            long rawSize,
            [MarshalAs(UnmanagedType.Bool)]
            bool corruptionPossible);



    }
}
