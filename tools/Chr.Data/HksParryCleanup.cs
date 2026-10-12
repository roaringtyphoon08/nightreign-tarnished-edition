using System.Text;
using System.Text.Json;
using System.Security.Cryptography;

internal static class HksParryCleanup
{
    public static int Run(string[] args)
    {
        var source = File.ReadAllBytes(Path.GetFullPath(args[1]));
        var script = HksFile.Read(source);
        var update = script.AllFunctions().Single(f => f.Name != null && Encoding.UTF8.GetString(f.Name) == "Update");
        // Pin the complete inspected cleanup block, not every HERO_MAGIC check.
        uint[] block = [0xb6001e00,0x98001f14,0x32002101,0x04040200,0xb6002201,0x98002314,
            0x08000100,0x39001300,0xb6002500,0x98002614,0x32002801,0x04040200,
            0x08012900,0x39000d00,0xb6001e00,0x98001f14,0x32002a01,0x32002b02,
            0x04060200,0xb6002c01,0x98002d14,0x08000100,0x39000400];
        if (!update.Code.Skip(31).Take(block.Length).SequenceEqual(block) ||
            update.Constants[34].Text != "HERO_MAGIC" || update.Constants[40].Text != "AddAutoParryBlend" ||
            update.Constants[43].Num != 1801500f || update.Constants[33].Num != 371f)
            throw new InvalidDataException("Auto-parry cleanup differs from inspected code");
        int before = Verify(update, false);
        // EQ r0,r0 removes only the hero gate. Existing blend==1 and expired
        // effect checks still govern cleanup, including after changing skills.
        update.Code[37] = 0x08000000;
        int after = Verify(update, true);
        var bytes = script.Write();
        if (!HksFile.Read(bytes).Write().AsSpan().SequenceEqual(bytes)) throw new InvalidDataException("Script round trip failed");
        update.Code[37] = block[6];
        if (!script.Write().AsSpan().SequenceEqual(source)) throw new InvalidDataException("Unrelated script changes");
        var output = Path.GetFullPath(args[2]);
        if (Directory.Exists(output)) throw new IOException("Choose fresh output");
        Directory.CreateDirectory(Path.Combine(output, "mod/action/script"));
        File.WriteAllBytes(Path.Combine(output, "mod/action/script/c0000.hks"), bytes);
        File.WriteAllText(Path.Combine(output, "parry-cleanup-verification.json"), JsonSerializer.Serialize(new {
            sourceSha256 = Convert.ToHexString(SHA256.HashData(source)).ToLowerInvariant(),
            sha256 = Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant(),
            changedInstructions = 1, exactSourceReconstruction = true, behaviorCases = before + after
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"PASS: one cleanup instruction, {before + after} behavior cases, exact source reconstruction");
        return 0;
    }

    private static int Verify(HksFile.HksFunction f, bool patched)
    {
        int cases = 0;
        foreach (int hero in Enumerable.Range(0, 12))
        foreach (int blend in new[] { 0, 1 })
        foreach (int effect in new[] { 0, 1 })
        {
            object?[] r = new object?[16]; int result = blend, pc = 31, steps = 0;
            object? K(int i) => f.Constants[i].Type == 3 ? (double)f.Constants[i].Num!.Value : f.Constants[i].Text;
            object? RK(int i) => (i & 256) != 0 ? K(i & 255) : r[i];
            while (pc < 59 && ++steps < 80)
            {
                uint w = f.Code[pc++]; int op = (int)(w >> 25), a = (int)(w & 255), b = (int)((w >> 17) & 255),
                    c = (int)((w >> 8) & 511), bx = (int)((w >> 8) & 0x1ffff);
                switch (op)
                {
                    case 25: r[a] = K(bx); break;
                    case 91: r[a] = K(bx) switch { "HERO_MAGIC" => 7d, "FALSE" => 0d, var value => value }; break;
                    case 76: break;
                    case 4: if (Equals(r[b], RK(c))) ++pc; break;
                    case 28: pc += (bx & 0xffff) + 1; break;
                    case 2:
                    case 69:
                        object? answer = null;
                        if (Equals(r[a], "env"))
                        {
                            if (Equals(r[a+1],371d)) answer = (double)hero;
                            else if (Equals(r[a+1],1116d) && Equals(r[a+2],1801500d)) answer = (double)effect;
                            else throw new InvalidDataException("Unexpected effect query");
                        }
                        else if (Equals(r[a], "GetVariable") && Equals(r[a+1],"AddAutoParryBlend")) answer = (double)result;
                        else if (Equals(r[a], "SetVariable") && Equals(r[a+1],"AddAutoParryBlend") && Equals(r[a+2],0d)) result = 0;
                        else throw new InvalidDataException("Unexpected cleanup call");
                        for (int k=a;k<r.Length;k++) r[k]=null;
                        r[a]=answer; break;
                    default: throw new InvalidDataException($"Unexpected cleanup opcode {op}");
                }
            }
            if (steps >= 80 || pc != 59) throw new InvalidDataException($"Cleanup did not terminate at boundary {pc}");
            int expected = (patched || hero == 7) && effect == 0 ? 0 : blend;
            if (result != expected) throw new InvalidDataException("Cleanup behavior differs");
            cases++;
        }
        return cases;
    }
}
