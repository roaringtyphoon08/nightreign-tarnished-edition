using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

// Upgrade the existing custom wrapper only. All original game functions and
// redirects remain byte-identical; only the hero-11 answer becomes synchronous.
internal static class HksStartupBridge
{
    private static uint ABC(uint op, uint a, uint b, uint c) => op << 25 | b << 17 | c << 8 | a;
    private static uint ABX(uint op, uint a, uint bx) => op << 25 | bx << 8 | a;
    public static int Run(string[] args)
    {
        var source = File.ReadAllBytes(args[1]);
        var f = HksFile.Read(source);
        var wrapper = f.Main.Children.Single(x => x.Name != null && Encoding.UTF8.GetString(x.Name) == "EnvHeroTypeWrapper");
        if (wrapper != f.Main.Children.Last() || wrapper.Constants.Count != 12 || wrapper.Code.Count != 53 ||
            wrapper.Constants[5].Num != 3710 || wrapper.Constants[6].Num != 3711 || wrapper.Constants[10].Num != 3712 ||
            wrapper.Constants[4].Num != 11 || wrapper.Constants[7].Num != 1)
            throw new InvalidDataException("Unexpected wrapper; refusing to patch.");
        var original = wrapper.Code.ToArray();
        var code = new List<uint>();
        var labels = new Dictionary<string, int>();
        var jumps = new List<(int pc, string label)>();
        void Emit(uint word) => code.Add(word);
        void Jump(string label) { jumps.Add((code.Count, label)); code.Add(0); }
        void Label(string label) => labels.Add(label, code.Count);
        void Select(uint constant, string next)
        {
            Emit(ABC(4, 0, 0, 0x100 | constant)); Jump(next);
            Emit(ABX(25, 4, constant)); Emit(ABX(25, 0, 3)); Jump("dispatch");
            Label(next);
        }
        Select(5, "notSkill"); Select(6, "notUltimate"); Select(10, "base");
        Emit(ABX(25, 4, 7)); Label("dispatch");
        void CallOriginal(int extra)
        {
            Emit(ABX(91, 5, 0)); Emit(ABX(76, 20, 1));
            for (uint i = 0; i <= extra; ++i) Emit(ABC(7, 6 + i, i, 0));
            Emit(ABC(2, 5, (uint)(2 + extra), 2));
        }
        Emit(ABC(1, 3, 0, 0)); Jump("three"); CallOriginal(3); Jump("check");
        Label("three"); Emit(ABC(1, 2, 0, 0)); Jump("two"); CallOriginal(2); Jump("check");
        Label("two"); Emit(ABC(1, 1, 0, 0)); Jump("one"); CallOriginal(1); Jump("check");
        Label("one"); CallOriginal(0);
        Label("check");
        Emit(ABC(4, 0, 0, 0x103)); Jump("return");
        Emit(ABC(4, 0, 5, 0x104)); Jump("return");
        Emit(ABC(4, 0, 4, 0x107)); Jump("chosen");
        Emit(ABC(7, 5, 4, 0)); Jump("return");
        Label("chosen");
        Emit(ABX(91, 5, 12)); Emit(ABX(76, 20, 13));
        Emit(ABC(7, 6, 4, 0)); Emit(ABC(2, 5, 2, 2));
        Label("return"); Emit(ABC(9, 5, 2, 0));
        foreach (var (pc, label) in jumps) code[pc] = ABX(28, 0, 0x10000u | (uint)(labels[label] - pc - 2));
        wrapper.Constants.Add(HksFile.Constant.String("chrTarnishedLoadout"));
        wrapper.Constants.Add(HksFile.Constant.Nil()); wrapper.Constants.Add(HksFile.Constant.Nil());
        wrapper.Code = code; wrapper.U3 = code.Count;
        wrapper.Lines = Enumerable.Repeat(1, code.Count).ToList();
        foreach (var local in wrapper.Locals) local.End = code.Count;
        int cases = Verify(wrapper);
        var bytes = f.Write();
        var check = HksFile.Read(bytes);
        if (!check.Write().SequenceEqual(bytes)) throw new InvalidDataException("Round trip failed.");
        // Undo only our wrapper edits: the complete source must be recovered.
        wrapper.Code = original.ToList(); wrapper.U3 = original.Length;
        wrapper.Lines = Enumerable.Repeat(1, original.Length).ToList();
        foreach (var local in wrapper.Locals) local.End = original.Length;
        wrapper.Constants.RemoveRange(12, 3);
        if (!f.Write().SequenceEqual(source)) throw new InvalidDataException("Changes outside wrapper.");
        var dest = Path.GetFullPath(args[2]);
        if (Directory.Exists(dest)) throw new IOException("Choose a fresh output.");
        Directory.CreateDirectory(Path.Combine(dest, "mod/action/script"));
        File.WriteAllBytes(Path.Combine(dest, "mod/action/script/c0000.hks"), bytes);
        File.WriteAllText(Path.Combine(dest, "verification.json"), JsonSerializer.Serialize(new {
            sourceSha256 = Convert.ToHexString(SHA256.HashData(source)),
            sha256 = Convert.ToHexString(SHA256.HashData(bytes)),
            wrapperOnly = true, roundTrip = true, instructions = code.Count, behaviorCases = cases,
            requires = "chr_hero11 synchronous HKS binding (build 212)"
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"PASS: wrapper-only bridge, {code.Count} instructions, {cases} behavior cases, exact round trip and source reconstruction");
        return 0;
    }

    // Execute the generated instructions against mock native calls, including
    // calls that clobber every temporary above their base register as HKS does.
    private static int Verify(HksFile.HksFunction f)
    {
        int cases = 0;
        foreach (int id in new[] { 371, 3710, 3711, 3712, 999 })
        foreach (int nativeHero in Enumerable.Range(0, 12))
        foreach (int chosen in Enumerable.Range(0, 11))
        foreach (int argc in Enumerable.Range(0, 4))
        {
            object?[] r = new object?[16]; r[0] = (double)id;
            // Numeric zero is truthy in Lua and must still be forwarded.
            for (int i = 1; i <= argc; ++i) r[i] = (double)(i - 1);
            int nativeCalls = 0, bridgeCalls = 0, pc = 0, steps = 0;
            object? K(int i) => f.Constants[i].Type == 3 ? (double)f.Constants[i].Num!.Value : f.Constants[i].Text;
            object? RK(int i) => (i & 256) != 0 ? K(i & 255) : r[i];
            bool Truth(object? value) => value != null && value is not false;
            bool privateId = id is 3710 or 3711 or 3712;
            int wanted = chosen != 0 ? chosen : id == 3712 ? 1 : 11;
            while (++steps < 100)
            {
                uint w = f.Code[pc++]; int op = (int)(w >> 25), a = (int)(w & 255), b = (int)((w >> 17) & 255), c = (int)((w >> 8) & 511), bx = (int)((w >> 8) & 0x1ffff);
                switch (op)
                {
                    case 25: r[a] = K(bx); break;
                    case 7: r[a] = r[b]; break;
                    case 91: r[a] = K(bx); break;
                    case 76: break;
                    case 4: if (Equals(r[b], RK(c))) ++pc; break;
                    case 1: if (Truth(r[a])) ++pc; break;
                    case 28: pc += (bx & 0xffff) + 1; break;
                    case 2:
                        object? answer;
                        if (Equals(r[a], "__env_orig"))
                        {
                            ++nativeCalls;
                            if (b != argc + 2 || !Equals(r[a + 1], (double)(privateId ? 371 : id))) throw new InvalidDataException("Native arguments changed.");
                            for (int i = 1; i <= argc; ++i) if (!Equals(r[a + 1 + i], (double)(i - 1))) throw new InvalidDataException("Extra native argument changed.");
                            answer = (double)nativeHero;
                        }
                        else if (Equals(r[a], "chrTarnishedLoadout"))
                        {
                            ++bridgeCalls;
                            if (b != 2 || !Equals(r[a + 1], (double)id)) throw new InvalidDataException("Wrong bridge role.");
                            answer = (double)wanted;
                        }
                        else throw new InvalidDataException("Unexpected call.");
                        for (int i = a; i < r.Length; ++i) r[i] = null;
                        r[a] = answer; break;
                    case 9:
                        bool bridge = privateId && nativeHero == 11;
                        double expected = nativeHero == 11 && id == 371 ? 1 : bridge ? wanted : nativeHero;
                        if (!Equals(r[a], expected) || nativeCalls != 1 || bridgeCalls != (bridge ? 1 : 0)) throw new InvalidDataException("Wrapper behavior differs.");
                        goto Passed;
                    default: throw new InvalidDataException("Unexpected opcode.");
                }
            }
            throw new InvalidDataException("Wrapper did not terminate.");
            Passed: ++cases;
        }
        return cases;
    }
}
