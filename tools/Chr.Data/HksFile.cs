using System.Buffers.Binary;
using System.Text;

// Read/write model for compiled HavokScript (Lua 5.1 "HKS") files such as action/script/c0000.hks. Every field the decompiler treats as
// unknown is kept verbatim, so an unmodified file round-trips to identical bytes (checked by hks-check). All multi-byte values are big-endian
// after the 0xEE-byte header. Layout per function (see DSLuaDecompiler LuaFile.cs):
//   i32 f0, u32 params, u8 b0, u32 slots, u32 u1, i32 instructionCount, pad to 4, instructions (u32 BE each),
//   i32 constantCount, constants (u8 type: 0 nil | 1 bool(u8) | 3 number(4 bytes) | 4 string(u64 length incl. NUL, bytes, NUL)),
//   i32 u2, i32 u3, i32 localCount, i32 upvalueCount, i32 lineBegin, i32 lineEnd, string path, string name,
//   i32 lineInfo[instructionCount], locals (string name, i32 start, i32 end), upvalue names (strings), i32 childCount, children.
internal sealed class HksFile
{
    public const int HeaderSize = 0xEE;
    public byte[] Header = Array.Empty<byte>();
    public HksFunction Main = new();
    public byte[] Trailer = Array.Empty<byte>();

    public sealed class Constant
    {
        public byte Type;
        public byte[] Raw = Array.Empty<byte>();   // payload: bool byte, number bytes, or string bytes without the NUL
        public static Constant Nil() => new() { Type = 0 };
        public static Constant Number(float v) { var b = new byte[4]; BinaryPrimitives.WriteSingleBigEndian(b, v); return new Constant { Type = 3, Raw = b }; }
        public static Constant String(string s) => new() { Type = 4, Raw = Encoding.UTF8.GetBytes(s) };
        public string? Text => Type == 4 ? Encoding.UTF8.GetString(Raw) : null;
        public float? Num => Type == 3 ? BinaryPrimitives.ReadSingleBigEndian(Raw) : null;
    }

    public sealed class LocalVar { public byte[]? Name; public int Start, End; }

    public sealed class HksFunction
    {
        public int F0; public uint Params; public byte B0; public uint Slots, U1; public byte[] Pad = Array.Empty<byte>();
        public List<uint> Code = new();
        public List<Constant> Constants = new();
        public int U2, U3, LineBegin, LineEnd;
        public byte[]? Path, Name;
        public List<int> Lines = new();
        public List<LocalVar> Locals = new();
        public List<byte[]?> UpvalueNames = new();
        public List<HksFunction> Children = new();
    }

    // ---- reading ---------------------------------------------------------------------------------------------------------
    private sealed class Reader
    {
        public readonly byte[] Data; public int Pos;
        public Reader(byte[] data, int pos) { Data = data; Pos = pos; }
        public int I32() { var v = BinaryPrimitives.ReadInt32BigEndian(Data.AsSpan(Pos)); Pos += 4; return v; }
        public uint U32() { var v = BinaryPrimitives.ReadUInt32BigEndian(Data.AsSpan(Pos)); Pos += 4; return v; }
        public ulong U64() { var v = BinaryPrimitives.ReadUInt64BigEndian(Data.AsSpan(Pos)); Pos += 8; return v; }
        public byte U8() => Data[Pos++];
        public byte[] Bytes(int n) { var b = Data[Pos..(Pos + n)]; Pos += n; return b; }
        public byte[]? Str()
        {
            ulong length = U64();
            if (length == 0) return null;
            var b = Bytes((int)length - 1);
            if (U8() != 0) throw new InvalidDataException("String not NUL terminated at " + Pos);
            return b;
        }
    }

    public static HksFile Read(byte[] data)
    {
        var file = new HksFile { Header = data[..HeaderSize] };
        var r = new Reader(data, HeaderSize);
        file.Main = ReadFunction(r);
        file.Trailer = data[r.Pos..];
        return file;
    }

    private static HksFunction ReadFunction(Reader r)
    {
        var f = new HksFunction { F0 = r.I32(), Params = r.U32(), B0 = r.U8(), Slots = r.U32(), U1 = r.U32() };
        int count = r.I32();
        { int start = r.Pos; while (r.Pos % 4 != 0) r.Pos++; f.Pad = r.Data[start..r.Pos]; }
        for (int i = 0; i < count; i++) f.Code.Add(r.U32());
        int constants = r.I32();
        for (int i = 0; i < constants; i++)
        {
            var c = new Constant { Type = r.U8() };
            switch (c.Type)
            {
                case 0: break;
                case 1: c.Raw = r.Bytes(1); break;
                case 3: c.Raw = r.Bytes(4); break;
                case 4: c.Raw = r.Str() ?? Array.Empty<byte>(); break;
                default: throw new InvalidDataException("Constant type " + c.Type);
            }
            f.Constants.Add(c);
        }
        f.U2 = r.I32(); f.U3 = r.I32();
        int locals = r.I32(), upvalues = r.I32();
        f.LineBegin = r.I32(); f.LineEnd = r.I32();
        f.Path = r.Str(); f.Name = r.Str();
        for (int i = 0; i < count; i++) f.Lines.Add(r.I32());
        for (int i = 0; i < locals; i++) f.Locals.Add(new LocalVar { Name = r.Str(), Start = r.I32(), End = r.I32() });
        for (int i = 0; i < upvalues; i++) f.UpvalueNames.Add(r.Str());
        int children = r.I32();
        for (int i = 0; i < children; i++) f.Children.Add(ReadFunction(r));
        return f;
    }

    // ---- writing ---------------------------------------------------------------------------------------------------------
    public byte[] Write()
    {
        var o = new List<byte>(Header);
        WriteFunction(Main, o);
        o.AddRange(Trailer);
        return o.ToArray();
    }

    private static void I32(List<byte> o, int v) { var b = new byte[4]; BinaryPrimitives.WriteInt32BigEndian(b, v); o.AddRange(b); }
    private static void U32(List<byte> o, uint v) { var b = new byte[4]; BinaryPrimitives.WriteUInt32BigEndian(b, v); o.AddRange(b); }
    private static void Str(List<byte> o, byte[]? s)
    {
        var b = new byte[8];
        BinaryPrimitives.WriteUInt64BigEndian(b, s == null ? 0UL : (ulong)s.Length + 1);
        o.AddRange(b);
        if (s != null) { o.AddRange(s); o.Add(0); }
    }

    private static void WriteFunction(HksFunction f, List<byte> o)
    {
        I32(o, f.F0); U32(o, f.Params); o.Add(f.B0); U32(o, f.Slots); U32(o, f.U1); I32(o, f.Code.Count);
        { int need = (4 - o.Count % 4) % 4; if (need == f.Pad.Length) o.AddRange(f.Pad); else o.AddRange(new byte[need]); }
        foreach (var w in f.Code) U32(o, w);
        I32(o, f.Constants.Count);
        foreach (var c in f.Constants)
        {
            o.Add(c.Type);
            if (c.Type == 4) Str(o, c.Raw); else o.AddRange(c.Raw);
        }
        I32(o, f.U2); I32(o, f.U3); I32(o, f.Locals.Count); I32(o, f.UpvalueNames.Count); I32(o, f.LineBegin); I32(o, f.LineEnd);
        Str(o, f.Path); Str(o, f.Name);
        foreach (var l in f.Lines) I32(o, l);
        foreach (var l in f.Locals) { Str(o, l.Name); I32(o, l.Start); I32(o, l.End); }
        foreach (var u in f.UpvalueNames) Str(o, u);
        I32(o, f.Children.Count);
        foreach (var c in f.Children) WriteFunction(c, o);
    }

    public IEnumerable<HksFunction> AllFunctions() { var stack = new Stack<HksFunction>(); stack.Push(Main); while (stack.Count > 0) { var f = stack.Pop(); yield return f; foreach (var c in f.Children) stack.Push(c); } }
}

// hks-check <c0000.hks>: parses the file and verifies it re-serializes to identical bytes; prints field statistics for small functions.
internal static class HksCheck
{
    public static int Run(string[] args)
    {
        var data = File.ReadAllBytes(Path.GetFullPath(args[1]));
        var file = HksFile.Read(data);
        var again = file.Write();
        Console.WriteLine($"functions {file.AllFunctions().Count()}, trailer {file.Trailer.Length} bytes, round trip identical: {again.AsSpan().SequenceEqual(data)}");
        if (!again.AsSpan().SequenceEqual(data))
            for (int i = 0; i < Math.Min(data.Length, again.Length); i++) if (data[i] != again[i]) { Console.WriteLine($"first difference at 0x{i:X}"); break; }
        var stats = file.AllFunctions().GroupBy(f => (f.F0, f.B0, f.U1, f.U2, f.U3, f.UpvalueNames.Count == 0)).OrderByDescending(g => g.Count()).Take(8);
        foreach (var g in stats) Console.WriteLine($"f0={g.Key.F0} b0={g.Key.B0} u1={g.Key.U1} u2={g.Key.U2} u3={g.Key.U3} noUpvalues={g.Key.Item6}: {g.Count()} functions");
        return 0;
    }
}

// hks-small <c0000.hks>: prints a few small two-parameter functions with their header fields and code (read-only).
internal static class HksSmall
{
    public static int Run(string[] args)
    {
        var file = HksFile.Read(File.ReadAllBytes(Path.GetFullPath(args[1])));
        foreach (var f in file.AllFunctions().Where(f => f.Params == 2 && f.Code.Count is >= 6 and <= 14).Take(4))
        {
            Console.WriteLine($"name={(f.Name == null ? "-" : System.Text.Encoding.UTF8.GetString(f.Name))} params={f.Params} slots={f.Slots} u2={f.U2} u3={f.U3} lineBegin={f.LineBegin} lineEnd={f.LineEnd} locals={f.Locals.Count} consts={f.Constants.Count} pad={f.Pad.Length}");
            foreach (var l in f.Locals) Console.WriteLine($"  local {(l.Name == null ? "-" : System.Text.Encoding.UTF8.GetString(l.Name))} {l.Start}..{l.End}");
            foreach (var w in f.Code) Console.WriteLine($"  {w:X8}");
            Console.WriteLine("  lines " + string.Join(",", f.Lines));
        }
        return 0;
    }
}
