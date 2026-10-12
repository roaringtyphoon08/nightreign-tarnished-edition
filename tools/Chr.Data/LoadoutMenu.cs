using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using SoulsFormats;

// weapon-menu <NR-game-dir> <menu-package-dir> <flagBase> <weapons.json> <new-output>
//   Adds "Tarnished loadout" to the Roundtable garb list (after "Tarnished stats") with a Mainhand and an Offhand weapon tree built
//   from tools/nr_common_weapons.py output. A choice stores the weapon's 1-based list index as ten event flags
//   (flagBase + 256 + slot * 16 + 1 + bit; flag +0 marks the slot as chosen); offhand 0 means no offhand.
// weapon-data <NR-game-dir> <regulation.bin> <flagBase> <weapons.json> <new-output-dir>
//   Writes the runtime header: the flag base, both id tables and the exact bytes of the Tarnished preset row (CharaInitParam 51000)
//   that the runtime finds in memory and rewrites.
internal static class LoadoutMenu
{
    private const string Talk = "script/talk/m10_00_00_00.talkesdbnd.dcx";
    private const string Text = "msg/engus/menu_dlc01.msgbnd.dcx";
    private const long GroupId = 2147483644;
    private const int SkillText = 900000154, UltimateText = 900000155, PassiveText = 900000156;
    private const int LoadoutText = 900000150, MainText = 900000151, OffText = 900000152, DormantText = 900000153, NoneText = 900000108, BackText = 20000009;
    private const int WeaponText = 900500000, GroupText = 900600000, LeafSize = 8, Branch = 7, Bits = 10;
    private static readonly JsonSerializerOptions JsonOptions = new() { IncludeFields = true, WriteIndented = true };

    private sealed record Weapon(int Id, string Name);

    // Native heroes in HeroParam order (row id = hero type) with their character skill, ultimate and passive names (CL_MenuText 411000+, 413000+,
    // 415000+). The Executor's ultimate is a transformation without a helper item; the animation script redirect runs it.
    private static readonly string[] HeroNames = ["Wylder", "Guardian", "Ironeye", "Duchess", "Raider", "Revenant", "Recluse", "Executor", "Scholar", "Undertaker"];
    private static readonly string[] SkillNames = ["Claw Shot", "Whirlwind", "Marking", "Restage", "Retaliate", "Summon Spirit", "Magic Cocktail", "Cursed Sword", "Analyse", "Trance"];
    private static readonly string[] UltimateNames = ["Onslaught Stake", "Wings of Salvation", "Single Shot", "Finale", "Totem Stela", "Immortal March", "Soulblood Song", "Aspects of the Crucible: Beast", "Communion", "Loathsome Hex"];
    private static readonly string[] PassiveNames = ["Sixth Sense", "Steel Guard", "Eagle Eye", "Magnificent Poise", "Fighter's Resolve", "Necromancy", "Elemental Defense", "Tenacity", "Bagcraft", "Confluence"];
    private static readonly int[] UltimateHeroes = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10];
    private static List<Weapon> SkillList() => Enumerable.Range(0, 10).Select(i => new Weapon(i + 1, HeroNames[i] + ": " + SkillNames[i])).ToList();
    private static List<Weapon> UltimateList() => UltimateHeroes.Select(h => new Weapon(h, HeroNames[h - 1] + ": " + UltimateNames[h - 1])).ToList();
    private static List<Weapon> PassiveList() => Enumerable.Range(0, 10).Select(i => new Weapon(i + 1, HeroNames[i] + ": " + PassiveNames[i])).ToList();
    private const int Slots = 6;

    private static List<Weapon> ReadWeapons(string path)
    {
        using var doc = JsonDocument.Parse(File.ReadAllText(Path.GetFullPath(path)));
        return doc.RootElement.EnumerateArray().Select(e => new Weapon(e.GetProperty("id").GetInt32(), e.GetProperty("name").GetString()!)).ToList();
    }

    public static int RunMenu(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var package = Path.GetFullPath(args[2]);
        int flagBase = int.Parse(args[3]);
        var weapons = ReadWeapons(args[4]);
        var dormant = ReadWeapons(args[5]);
        var lists = new[] { weapons, weapons, dormant, SkillList(), UltimateList(), PassiveList() };
        var output = Path.GetFullPath(args[6]);
        if (Directory.Exists(output) || output.StartsWith(game, StringComparison.OrdinalIgnoreCase))
            throw new IOException("Choose a new output directory outside the game.");
        if (weapons.Count is < 1 or >= 1 << Bits) throw new ArgumentException("1.." + ((1 << Bits) - 1) + " weapons");
        System.Runtime.InteropServices.NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) =>
            name.StartsWith("oo2core_", StringComparison.Ordinal) ? System.Runtime.InteropServices.NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);

        var talk = BND4.Read(Path.Combine(package, "mod", Talk));
        var file = talk.Files.Single(f => f.Name.EndsWith("t615001000.esd"));
        var esd = ESD.Read(file.Bytes);
        var group = esd.StateGroups[GroupId];
        if (group[104].Conditions.Count != 6 || group[101].EntryCommands.Count != 6 || !group.ContainsKey(6000) || group.ContainsKey(10000))
            throw new InvalidDataException("Expected a garb script with the armor, debug and stats menus and without the loadout menu.");

        var template = group[103];
        byte[] Result(int n) => [0x57, 0x84, 0xA6, ..Imm(n), 0x95, 0xA1];
        ESD.State Clear(long next) { var s = new ESD.State(); s.EntryCommands.Add(new ESD.CommandCall(1, 110)); s.EntryCommands.Add(new ESD.CommandCall(1, 20)); s.Conditions.Add(new ESD.Condition(next, Int(1))); return s; }
        ESD.State Open(long next) { var s = new ESD.State(); s.EntryCommands.Add(new ESD.CommandCall(1, 76, Int(0))); s.Conditions.Add(new ESD.Condition(next, Int(1))); return s; }
        ESD.State Wait(long next) { var s = Clone(template); s.Conditions.Clear(); s.Conditions.Add(Clone(template.Conditions[0])); s.Conditions[0].TargetState = next; return s; }
        ESD.CommandCall Entry(int slot, int text) => new(1, 149, Int(slot), Int(text), Int(-1), Int(0), Int(0));
        ESD.CommandCall SetFlag(int flag, int value) => new(1, 11, Int(flag), Int(value));
        int Flag(int slot, int bit) => flagBase + 256 + slot * 16 + bit;

        group[101].EntryCommands.Insert(5, Entry(6, LoadoutText));
        var choice = Clone(group[104].Conditions[1]);
        choice.Evaluator = Result(6); choice.TargetState = 10000;
        group[104].Conditions.Insert(5, choice);

        var texts = new List<(int Id, string Text)> { (LoadoutText, "Tarnished loadout"), (MainText, "Mainhand weapon"), (OffText, "Offhand weapon"), (DormantText, "Dormant Power"), (SkillText, "Character skill"), (UltimateText, "Ultimate"), (PassiveText, "Passive") };
        long next = 10100;
        int groupText = GroupText;
        string Short(string s) => s.Length <= 18 ? s : s[..17] + "~";

        // Builds a list (states b..b+4) of the weapons at `items` and returns its first state. Offhand roots also offer "None".
        long Build(int slot, List<int> items, long back, bool root, bool allowNone)
        {
            long b = next; next += 5;
            var entries = new List<(int Text, long Target)>();
            if (items.Count <= (root ? Branch : LeafSize))
            {
                foreach (var index in items)
                {
                    long pick = next++;
                    var state = new ESD.State();
                    for (int bit = 0; bit < Bits; bit++) state.EntryCommands.Add(SetFlag(Flag(slot, 1 + bit), ((index + 1) >> bit) & 1));
                    state.EntryCommands.Add(SetFlag(Flag(slot, 0), 1));
                    state.Conditions.Add(new ESD.Condition(10000, Int(1)));
                    group[pick] = state;
                    entries.Add((WeaponText + slot * 1000 + index, pick));
                }
            }
            else
            {
                int size = LeafSize;
                while ((items.Count + size - 1) / size > Branch) size *= Branch;
                for (int start = 0; start < items.Count; start += size)
                {
                    var chunk = items.Skip(start).Take(size).ToList();
                    long child = Build(slot, chunk, b, false, false);
                    int label = groupText++;
                    texts.Add((label, Short(lists[slot][chunk[0]].Name) + " ~ " + Short(lists[slot][chunk[^1]].Name)));
                    entries.Add((label, child));
                }
            }
            group[b] = Clear(b + 1);
            var list = new ESD.State();
            for (int k = 0; k < entries.Count; k++) list.EntryCommands.Add(Entry(k + 1, entries[k].Text));
            int noneEntry = 0; long noneState = 0;
            if (root && allowNone)
            {
                noneEntry = entries.Count + 1;
                list.EntryCommands.Add(Entry(noneEntry, NoneText));
                noneState = next++;
                var none = new ESD.State();
                for (int bit = 0; bit < Bits; bit++) none.EntryCommands.Add(SetFlag(Flag(slot, 1 + bit), 0));
                none.EntryCommands.Add(SetFlag(Flag(slot, 0), 1));
                none.Conditions.Add(new ESD.Condition(10000, Int(1)));
                group[noneState] = none;
            }
            list.EntryCommands.Add(Entry(99, BackText));
            list.Conditions.Add(new ESD.Condition(b + 2, Int(1)));
            group[b + 1] = list;
            group[b + 2] = Open(b + 3);
            group[b + 3] = Wait(b + 4);
            var eval = new ESD.State();
            for (int k = 0; k < entries.Count; k++) eval.Conditions.Add(new ESD.Condition(entries[k].Target, Result(k + 1)));
            if (root && allowNone) eval.Conditions.Add(new ESD.Condition(noneState, Result(noneEntry)));
            eval.Conditions.Add(new ESD.Condition(back, Int(1)));
            group[b + 4] = eval;
            return b;
        }

        var roots = new long[Slots];
        // "None" (index 0) for the offhand, Dormant Power, and (build 187) the character skill, ultimate and passive.
        // Every list is shown in alphabetical order (user, build 193); the stored value stays the original list index, so saved choices keep their meaning.
        for (int slot = 0; slot < Slots; slot++)
        {
            var order = Enumerable.Range(0, lists[slot].Count).OrderBy(i => lists[slot][i].Name, StringComparer.OrdinalIgnoreCase).ToList();
            roots[slot] = Build(slot, order, 10000, true, slot is 1 or 2 or 3 or 4 or 5);
        }
        for (int slot = 0; slot < Slots; slot++)
            for (int i = 0; i < lists[slot].Count; i++) texts.Add((WeaponText + slot * 1000 + i, lists[slot][i].Name));
        // Top list: Mainhand / Offhand / Back.
        group[10000] = Clear(10001);
        group[10001] = new ESD.State();
        group[10001].EntryCommands.Add(Entry(1, MainText));
        group[10001].EntryCommands.Add(Entry(2, OffText));
        group[10001].EntryCommands.Add(Entry(3, DormantText));
        group[10001].EntryCommands.Add(Entry(4, SkillText));
        group[10001].EntryCommands.Add(Entry(5, UltimateText));
        group[10001].EntryCommands.Add(Entry(6, PassiveText));
        group[10001].EntryCommands.Add(Entry(99, BackText));
        group[10001].Conditions.Add(new ESD.Condition(10002, Int(1)));
        group[10002] = Open(10003);
        group[10003] = Wait(10004);
        group[10004] = new ESD.State();
        group[10004].Conditions.Add(new ESD.Condition(roots[0], Result(1)));
        group[10004].Conditions.Add(new ESD.Condition(roots[1], Result(2)));
        group[10004].Conditions.Add(new ESD.Condition(roots[2], Result(3)));
        group[10004].Conditions.Add(new ESD.Condition(roots[3], Result(4)));
        group[10004].Conditions.Add(new ESD.Condition(roots[4], Result(5)));
        group[10004].Conditions.Add(new ESD.Condition(roots[5], Result(6)));
        group[10004].Conditions.Add(new ESD.Condition(100, Int(1)));
        file.Bytes = esd.Write();

        var text = BND4.Read(Path.Combine(package, "mod", Text));
        var actions = text.Files.Single(f => f.ID == 33);
        var fmg = FMG.Read(actions.Bytes);
        var used = fmg.Entries.Select(e => e.ID).ToHashSet();
        foreach (var (id, value) in texts)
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
        var back = ESD.Read(BND4.Read(talkOut).Files.Single(f => f.Name.EndsWith("t615001000.esd")).Bytes);
        foreach (var pair in esd.StateGroups[GroupId])
            if (!back.StateGroups[GroupId].TryGetValue(pair.Key, out var other) || JsonSerializer.Serialize(other, JsonOptions) != JsonSerializer.Serialize(pair.Value, JsonOptions))
                throw new InvalidDataException("State " + pair.Key + " changed in the ESD round trip.");
        File.WriteAllText(Path.Combine(output, "armor-menu.json"), JsonSerializer.Serialize(new
        {
            kind = "tarnished-loadout-menu", sets = Array.Empty<object>(), flagBase, weapons = weapons.Count, dormantPowers = dormant.Count, states = group.Count, texts = used.Count,
            files = new[] { Talk, Text }.Select(p => new { path = p, sha256 = Hash(Path.Combine(output, "mod", p)) })
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Loadout menu: {weapons.Count} weapons, {group.Count} states, {used.Count} texts");
        return 0;
    }

    public static int RunData(string[] args)
    {
        var game = Path.GetFullPath(args[1]);
        var regulation = Path.GetFullPath(args[2]);
        int flagBase = int.Parse(args[3]);
        var weapons = ReadWeapons(args[4]);
        var dormant = ReadWeapons(args[5]);
        var output = Path.GetFullPath(args[6]);
        if (Directory.Exists(output)) throw new IOException("Choose a new output directory.");
        System.Runtime.InteropServices.NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) =>
            name.StartsWith("oo2core_", StringComparison.Ordinal) ? System.Runtime.InteropServices.NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
        Directory.SetCurrentDirectory(game);
        var binder = SFUtil.DecryptNightreignRegulation(File.ReadAllBytes(regulation));
        var chara = binder.Files.Single(f => Path.GetFileName(f.Name.Replace("\\", "/")) == "CharaInitParam.param");
        var param = PARAM.Read(chara.Bytes);
        var raw = new PARAMDEF { ParamType = param.ParamType, DataVersion = param.ParamdefDataVersion };
        raw.Fields.Add(new PARAMDEF.Field(raw, PARAMDEF.DefType.dummy8, "payload") { ArrayLength = checked((int)param.DetectedSize) });
        param.ApplyParamdef(raw);
        var preset = (byte[])param[51000]["payload"].Value;
        if (preset.Length != 320 || BitConverter.ToInt32(preset, 4) != 3750000 || BitConverter.ToInt32(preset, 12) != 30750000)
            throw new InvalidDataException("Unexpected Tarnished preset (expected Wylder's weapons at the first right/left slots).");
        var header = new StringBuilder();
        header.AppendLine("// Generated by Chr.Data weapon-data; do not edit.");
        header.AppendLine("#pragma once");
        header.AppendLine("#include <cstdint>");
        header.AppendLine($"constexpr uint32_t kLoadoutFlagBase={flagBase};");
        header.AppendLine($"constexpr int kLoadoutWeaponCount={weapons.Count};");
        header.AppendLine("constexpr int32_t kLoadoutWeapons[]={" + string.Join(",", weapons.Select(w => w.Id)) + "};");
        header.AppendLine("constexpr uint8_t kPresetRow[320]={" + string.Join(",", preset.Select(b => (int)b)) + "};");
        // Dormant Power: the legs effect carrier (EquipParamProtector 6100300) gets its third resident effect set to the chosen effect.
        var protectorFile = binder.Files.Single(f => Path.GetFileName(f.Name.Replace("\\", "/")) == "EquipParamProtector.param");
        var protector = PARAM.Read(protectorFile.Bytes);
        var protectorRaw = new PARAMDEF { ParamType = protector.ParamType, DataVersion = protector.ParamdefDataVersion };
        protectorRaw.Fields.Add(new PARAMDEF.Field(protectorRaw, PARAMDEF.DefType.dummy8, "payload") { ArrayLength = checked((int)protector.DetectedSize) });
        protector.ApplyParamdef(protectorRaw);
        var carrier = (byte[])protector[6100300]["payload"].Value;
        if (carrier.Length != 416 || BitConverter.ToInt32(carrier, 40) != 99800 || BitConverter.ToInt32(carrier, 44) != 705012 || BitConverter.ToInt32(carrier, 48) != -1)
            throw new InvalidDataException("Unexpected legs effect carrier row.");
        // Character skill / ultimate / extra helper items of every native hero preset (CharaInitParam 50000 + 100 * (type - 1)).
        var skillItems = new List<int>(); var ultimateItems = new List<int>(); var extraItems = new List<int>();
        for (int hero = 0; hero < 10; hero++)
        {
            var heroPreset = (byte[])param[50000 + 100 * hero]["payload"].Value;
            skillItems.Add(BitConverter.ToInt32(heroPreset, 0x4c)); ultimateItems.Add(BitConverter.ToInt32(heroPreset, 0x50)); extraItems.Add(BitConverter.ToInt32(heroPreset, 0x54));
        }
        for (int hero = 1; hero <= 10; hero++)
            if ((ultimateItems[hero - 1] != -1) != (hero != 8)) throw new InvalidDataException("Expected an ultimate item for every hero but the Executor (hero " + hero + ")");
        header.AppendLine("constexpr int32_t kSkillItem[10]={" + string.Join(",", skillItems) + "};");
        header.AppendLine("constexpr int32_t kUltimateItem[10]={" + string.Join(",", ultimateItems) + "};");
        header.AppendLine("constexpr int32_t kExtraItem[10]={" + string.Join(",", extraItems) + "};");
        header.AppendLine("constexpr int kHelperSkillOffset=0x4c,kHelperUltimateOffset=0x50,kHelperExtraOffset=0x54;");
        header.AppendLine($"constexpr int kUltimateHeroCount={UltimateHeroes.Length};");
        header.AppendLine("constexpr int kUltimateHeroList[]={" + string.Join(",", UltimateHeroes) + "};");
        header.AppendLine($"constexpr int kDormantCount={dormant.Count};");
        header.AppendLine("constexpr int32_t kDormantEffects[]={" + string.Join(",", dormant.Select(w => w.Id)) + "};");
        header.AppendLine("constexpr uint8_t kCarrierRow[416]={" + string.Join(",", carrier.Select(b => (int)b)) + "};");
        // Wylder's HeroParam row (id 1): while the Tarnished runs with the engine hero id 1, the engine looks its stat block up here, so the runtime
        // points this row's heroStatusParamId at the Tarnished's block (110000) and puts Wylder's own (10000) back otherwise.
        var heroFile = binder.Files.Single(f => Path.GetFileName(f.Name.Replace("\\", "/")) == "HeroParam.param");
        var heroParam = PARAM.Read(heroFile.Bytes);
        var heroRaw = new PARAMDEF { ParamType = heroParam.ParamType, DataVersion = heroParam.ParamdefDataVersion };
        heroRaw.Fields.Add(new PARAMDEF.Field(heroRaw, PARAMDEF.DefType.dummy8, "payload") { ArrayLength = checked((int)heroParam.DetectedSize) });
        heroParam.ApplyParamdef(heroRaw);
        var wylder = (byte[])heroParam[1]["payload"].Value;
        var tarnished = (byte[])heroParam[11]["payload"].Value;
        // (the cooldown and usage count at 116..123 follow the chosen skill hero and are expected to differ as well)
        var differing = Enumerable.Range(0, wylder.Length).Where(i => wylder[i] != tarnished[i] && !HeroOwnRow.IsEditedByte(i)).Select(i => i & ~3).Distinct().ToList();
        // The Tarnished's row differs from Wylder's only in its own character name id and its stat block id.
        int statusOffset = differing.Count == 2 && differing.Contains(24) && differing.Any(o => o != 24) ? differing.Single(o => o != 24) : -1;
        if (statusOffset < 0 || BitConverter.ToInt32(wylder, statusOffset) != 10000 || BitConverter.ToInt32(tarnished, statusOffset) != 110000)
            throw new InvalidDataException("Expected Wylder and the Tarnished HeroParam rows to differ only in the character name id and heroStatusParamId (10000 vs 110000).");
        // The Tarnished's own HeroParam row (id 11): the skill cooldown (float at 116) and usage count (int at 120) are set to the chosen skill hero's values.
        header.AppendLine($"constexpr uint8_t kTarnishedHeroRow[{tarnished.Length}]={{" + string.Join(",", tarnished.Select(b => (int)b)) + "};");
        header.AppendLine("constexpr int kCooldownOffset=116,kUsageOffset=120;");
        var cooldowns = new List<string>(); var usages = new List<string>();
        for (int hero = 1; hero <= 10; hero++)
        {
            var row = (byte[])heroParam[hero]["payload"].Value;
            { var text = BitConverter.ToSingle(row, 116).ToString("R", System.Globalization.CultureInfo.InvariantCulture); cooldowns.Add((text.Contains('.') || text.Contains('E') ? text : text + ".0") + "f"); }
            usages.Add(BitConverter.ToInt32(row, 120).ToString(System.Globalization.CultureInfo.InvariantCulture));
        }
        // Skill and ultimate texts/icons per hero (HeroParam title, summary, icon and description ids), copied into the Tarnished's row for the chosen kit.
        header.AppendLine("constexpr int kSkillTextOffsets[4]={" + string.Join(",", HeroOwnRow.SkillOffsets) + "};");
        header.AppendLine("constexpr int kUltimateTextOffsets[4]={" + string.Join(",", HeroOwnRow.UltimateOffsets) + "};");
        var skillText = new List<string>(); var ultimateText = new List<string>();
        for (int hero = 1; hero <= 10; hero++)
        {
            var row = (byte[])heroParam[hero]["payload"].Value;
            skillText.Add("{" + string.Join(",", HeroOwnRow.SkillOffsets.Select(o => BitConverter.ToInt32(row, o))) + "}");
            ultimateText.Add("{" + string.Join(",", HeroOwnRow.UltimateOffsets.Select(o => BitConverter.ToInt32(row, o))) + "}");
        }
        header.AppendLine("constexpr int32_t kHeroSkillText[10][4]={" + string.Join(",", skillText) + "};");
        header.AppendLine("constexpr int32_t kHeroUltimateText[10][4]={" + string.Join(",", ultimateText) + "};");
        header.AppendLine("constexpr float kHeroCooldown[10]={" + string.Join(",", cooldowns) + "};");
        header.AppendLine("constexpr int32_t kHeroUsage[10]={" + string.Join(",", usages) + "};");
        // The arms effect carrier (EquipParamProtector 6100200): its third resident effect (offset 48) is Wylder's arm tag 7999000 when his Claw Shot is the
        // chosen skill (it brings his arm piece) and -1 otherwise.
        var armsCarrier = (byte[])protector[6100200]["payload"].Value;
        if (armsCarrier.Length != 416 || BitConverter.ToInt32(armsCarrier, 40) != 602990 || BitConverter.ToInt32(armsCarrier, 44) != 4710 || (BitConverter.ToInt32(armsCarrier, 48) != -1 && (BitConverter.ToInt32(armsCarrier, 48) < 7999000 || BitConverter.ToInt32(armsCarrier, 48) > 7999090 || BitConverter.ToInt32(armsCarrier, 48) % 10 != 0)))
            throw new InvalidDataException("Unexpected arms effect carrier row.");
        header.AppendLine("constexpr uint8_t kArmsCarrierRow[416]={" + string.Join(",", armsCarrier.Select(b => (int)b)) + "};");
        header.AppendLine("constexpr int32_t kWylderArmTag=7999000;");
        header.AppendLine($"constexpr int kHeroStatusOffset={statusOffset};");
        header.AppendLine($"constexpr int32_t kWylderStatusBlock=10000,kTarnishedStatusBlock=110000;");
        header.AppendLine($"constexpr uint8_t kHeroRow[{wylder.Length}]={{" + string.Join(",", wylder.Select(b => (int)b)) + "};");
        // Every native hero's HeroParam row: while the Tarnished carries hero id h in its player data the engine reads row h, so the runtime points that
        // row's stat block at the Tarnished's and its ultimate texts at the chosen ultimate hero's, and puts the original bytes back otherwise.
        var allRows = new List<string>();
        for (int hero = 1; hero <= 10; hero++)
        {
            var row = (byte[])heroParam[hero]["payload"].Value;
            if (row.Length != wylder.Length || BitConverter.ToInt32(row, statusOffset) != hero * 10000) throw new InvalidDataException("Unexpected HeroParam row " + hero);
            allRows.Add("{" + string.Join(",", row.Select(b => (int)b)) + "}");
        }
        header.AppendLine($"constexpr uint8_t kAllHeroRows[10][{wylder.Length}]={{" + string.Join(",", allRows) + "};");
        Directory.CreateDirectory(output);
        File.WriteAllText(Path.Combine(output, "starter_weapons_data.h"), header.ToString(), new UTF8Encoding(false));
        Console.WriteLine($"Loadout data: {weapons.Count} weapons, preset row {preset.Length} bytes");
        return 0;
    }

    private static T Clone<T>(T value) => JsonSerializer.Deserialize<T>(JsonSerializer.Serialize(value, JsonOptions), JsonOptions)!;
    private static byte[] Imm(int value) => value is >= -64 and <= 63 ? [(byte)(value + 0x40)] : [0x82, .. BitConverter.GetBytes(value)];
    private static byte[] Int(int value) => [.. Imm(value), 0xA1];
    private static string Hash(string path) => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path))).ToLowerInvariant();
}
