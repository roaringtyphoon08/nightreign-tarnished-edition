using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

// everdark-menu <NR-game-dir> <menu-package-dir> <flag> <new-output>
//   The Roundtable expedition table (t600001000) opens the expedition menu in group 2147483643 (state 1: command 1:151, then waits for it to
//   close). This puts a two-entry choice in front of it: "Nightlord expedition" (clears the flag) and "Everdark Sovereign expedition (offline)"
//   (sets it); either then opens the normal expedition menu. The runtime (build 200) marks the chosen Nightlord as its Everdark version while
//   the flag is on (session target byte +0xe0), the way an online, server-revealed Everdark Sovereign starts. Build 203 adds "Enemy scaling:
//   1 / 2 / 3 players" (flags flag+1 / flag+2; the current one marked, the list reopens) for the runtime's player-count answer. The list helpers (clear, open,
//   wait for the choice) are copied from the garb script t615001000, which already runs our menus. Copies the package's talk binder and
//   menu_dlc01 texts; every other state of t600 and every other script is verified unchanged.
internal static class EverdarkMenu
{
    private const string Talk = "script/talk/m10_00_00_00.talkesdbnd.dcx";
    private const string Text = "msg/engus/menu_dlc01.msgbnd.dcx";
    private const long OpenGroup = 2147483643, GarbGroup = 2147483644;
    private const int NormalText = 900000160, EverdarkText = 900000161, ScaleText = 900000162, ScaleCurrentText = 900000165, BackText = 20000009;
    private const long First = 20;
    private static readonly JsonSerializerOptions JsonOptions = new() { IncludeFields = true, WriteIndented = true };

    public static int Run(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var package = Path.GetFullPath(args[2]);
        int flag = int.Parse(args[3]);
        int scale2Flag = flag + 1, scale3Flag = flag + 2;   // build 203: enemy scaling 2 / 3 players (runtime kScale2Flag / kScale3Flag)
        var output = Path.GetFullPath(args[4]);
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase)) throw new IOException("Choose a new output directory outside the game.");
        System.Runtime.InteropServices.NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) =>
            name.StartsWith("oo2core_", StringComparison.Ordinal) ? System.Runtime.InteropServices.NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);

        var talk = BND4.Read(Path.Combine(package, "mod", Talk));
        var originals = talk.Files.ToDictionary(f => f.Name, f => f.Bytes.ToArray());
        var table = talk.Files.Single(f => f.Name.EndsWith("t600001000.esd"));
        var garb = ESD.Read(talk.Files.Single(f => f.Name.EndsWith("t615001000.esd")).Bytes);
        var esd = ESD.Read(table.Bytes);
        var group = esd.StateGroups[OpenGroup];
        var before = esd.StateGroups.ToDictionary(g => g.Key, g => g.Value.ToDictionary(p => p.Key, p => JsonSerializer.Serialize(p.Value, JsonOptions)));
        if (group.Count != 4 || group[1].EntryCommands.Count != 1 || group[1].EntryCommands[0].CommandID != 151 || group[0].Conditions.Count != 1 || group[0].Conditions[0].TargetState != 1)
            throw new InvalidDataException("Unexpected expedition table script.");

        byte[] Imm(int value) => value is >= -64 and <= 63 ? [(byte)(value + 0x40)] : [0x82, .. BitConverter.GetBytes(value)];
        byte[] Int(int value) => [.. Imm(value), 0xA1];
        byte[] Result(int n) => [0x57, 0x84, 0xA6, .. Imm(n), 0x95, 0xA1];
        ESD.CommandCall Entry(int slot, int text) => new(1, 149, Int(slot), Int(text), Int(-1), Int(0), Int(0));
        T Clone<T>(T value) => JsonSerializer.Deserialize<T>(JsonSerializer.Serialize(value, JsonOptions), JsonOptions)!;
        var template = garb.StateGroups[GarbGroup][103];
        ESD.State Clear(long next) { var s = new ESD.State(); s.EntryCommands.Add(new ESD.CommandCall(1, 110)); s.EntryCommands.Add(new ESD.CommandCall(1, 20)); s.Conditions.Add(new ESD.Condition(next, Int(1))); return s; }
        ESD.State Open(long next) { var s = new ESD.State(); s.EntryCommands.Add(new ESD.CommandCall(1, 76, Int(0))); s.Conditions.Add(new ESD.Condition(next, Int(1))); return s; }
        ESD.State Wait(long next) { var s = Clone(template); s.Conditions.Clear(); s.Conditions.Add(Clone(template.Conditions[0])); s.Conditions[0].TargetState = next; return s; }
        ESD.State SetFlag(int value, long next) { var s = new ESD.State(); s.EntryCommands.Add(new ESD.CommandCall(1, 11, Int(flag), Int(value))); s.Conditions.Add(new ESD.Condition(next, Int(1))); return s; }

        // GetEventFlag(f) == 1, as the game's own scripts write it (function 15, one argument).
        byte[] FlagOn(int f) => [0x4F, .. Imm(f), 0x85, 0xA6, 0x41, 0x95, 0xA1];
        ESD.CommandCall Set(int f, int v) => new(1, 11, Int(f), Int(v));

        // 0 -> First (was: straight to 1). First clears the menu, then branches on the scaling flags to one of three lists that differ only in
        // which scaling entry says "(current)". Entries: 1 Nightlord / 2 Everdark (set the Everdark flag, then state 1 = open the expedition
        // menu), 3..5 enemy scaling 1 / 2 / 3 players (set the scaling flags, back to First), 99 back -> 3 (end).
        group[0].Conditions[0].TargetState = First;
        group[First] = Clear(First + 1);
        var branch = new ESD.State();
        branch.Conditions.Add(new ESD.Condition(First + 7, FlagOn(scale3Flag)));
        branch.Conditions.Add(new ESD.Condition(First + 6, FlagOn(scale2Flag)));
        branch.Conditions.Add(new ESD.Condition(First + 5, Int(1)));
        group[First + 1] = branch;
        for (int current = 1; current <= 3; current++)
        {
            var list = new ESD.State();
            list.EntryCommands.Add(Entry(1, NormalText));
            list.EntryCommands.Add(Entry(2, EverdarkText));
            for (int k = 1; k <= 3; k++) list.EntryCommands.Add(Entry(2 + k, (k == current ? ScaleCurrentText : ScaleText) + k - 1));
            list.EntryCommands.Add(Entry(99, BackText));
            list.Conditions.Add(new ESD.Condition(First + 2, Int(1)));
            group[First + 4 + current] = list;
        }
        group[First + 2] = Open(First + 3);
        group[First + 3] = Wait(First + 4);
        var eval = new ESD.State();
        eval.Conditions.Add(new ESD.Condition(First + 10, Result(1)));
        eval.Conditions.Add(new ESD.Condition(First + 11, Result(2)));
        for (int k = 1; k <= 3; k++) eval.Conditions.Add(new ESD.Condition(First + 11 + k, Result(2 + k)));
        eval.Conditions.Add(new ESD.Condition(3, Int(1)));
        group[First + 4] = eval;
        group[First + 10] = SetFlag(0, 1);
        group[First + 11] = SetFlag(1, 1);
        for (int k = 1; k <= 3; k++)
        {
            var s = new ESD.State();
            s.EntryCommands.Add(Set(scale2Flag, k == 2 ? 1 : 0));
            s.EntryCommands.Add(Set(scale3Flag, k == 3 ? 1 : 0));
            s.Conditions.Add(new ESD.Condition(First, Int(1)));
            group[First + 11 + k] = s;
        }
        table.Bytes = esd.Write();

        var text = BND4.Read(Path.Combine(package, "mod", Text));
        var actions = text.Files.Single(f => f.ID == 33);
        var fmg = FMG.Read(actions.Bytes);
        var used = fmg.Entries.Select(e => e.ID).ToHashSet();
        var labels = new List<(int, string)> { (NormalText, "Nightlord expedition"), (EverdarkText, "Everdark Sovereign expedition (offline)") };
        string[] scales = ["Enemy scaling: 1 player", "Enemy scaling: 2 players", "Enemy scaling: 3 players"];
        for (int k = 0; k < 3; k++) { labels.Add((ScaleText + k, scales[k])); labels.Add((ScaleCurrentText + k, scales[k] + " (current)")); }
        foreach (var (id, value) in labels)
        {
            if (!used.Add(id)) throw new InvalidDataException("Text ID already used: " + id);
            fmg.Entries.Add(new FMG.Entry(fmg, id, value));
        }
        fmg.Entries.Sort((a, b) => a.ID.CompareTo(b.ID));
        actions.Bytes = fmg.Write();

        var talkOut = Path.Combine(output, "mod", Talk);
        var textOut = Path.Combine(output, "mod", Text);
        Directory.CreateDirectory(Path.GetDirectoryName(talkOut)!);
        Directory.CreateDirectory(Path.GetDirectoryName(textOut)!);
        talk.Write(talkOut); text.Write(textOut);
        var reread = BND4.Read(talkOut);
        foreach (var f in reread.Files)
            if (!f.Name.EndsWith("t600001000.esd") && !f.Bytes.Span.SequenceEqual(originals[f.Name])) throw new InvalidDataException("Other script changed: " + f.Name);
        var back = ESD.Read(reread.Files.Single(f => f.Name.EndsWith("t600001000.esd")).Bytes);
        foreach (var (groupId, states) in before)
            foreach (var (stateId, json) in states)
                if (!(groupId == OpenGroup && stateId == 0) && JsonSerializer.Serialize(back.StateGroups[groupId][stateId], JsonOptions) != json)
                    throw new InvalidDataException($"State {groupId}/{stateId} changed.");
        File.WriteAllText(Path.Combine(output, "armor-menu.json"), JsonSerializer.Serialize(new
        {
            kind = "everdark-table-menu", sets = Array.Empty<object>(), flag,
            files = new[] { Talk, Text }.Select(p => new { path = p, sha256 = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(Path.Combine(output, "mod", p)))).ToLowerInvariant() })
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Expedition table: Nightlord / Everdark choice, flag {flag}");
        return 0;
    }
}
