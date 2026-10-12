using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

// hks-patch <c0000.hks> <new-output> <base-hero> [<skill-hero> <ultimate-hero>]
// Writes <output>/mod/action/script/c0000.hks in which the global `env` is replaced at load time by a wrapper that forwards every call to the
// original `env` (kept in the global __env_orig, with exactly as many arguments as were passed) and changes one answer: when the script asks
// for the hero type (id 371) and the engine answers 11 (the custom Tarnished), the wrapper answers a hero type of the user's choosing.
//   base-hero     every ordinary lookup (movement, dodges, idle blend, passives, guard...)
//   skill-hero    the lookups that choose and validate the character skill (ExecAttack's skill cascade, GetAttackRequest's skill checks)
//   ultimate-hero the lookups that choose and validate the ultimate (ExecAttack's ultimate cascade, GetAttackRequest's ultimate checks, ExecAirUlt)
// The skill and ultimate lookups are redirected to the private ids 3710 and 3711 by pointing their LOADK at an appended constant; the wrapper turns
// those back into env(371). Existing constants, children, instruction targets and function alignment are untouched.
internal static class HksPatch
{
    private const uint OpMove = 7, OpCallI = 2, OpEq = 4, OpJmp = 28, OpLoadK = 25, OpReturn = 9, OpTest = 1, OpClosure = 66, OpSetGlobal = 27, OpGetGlobalMem = 91, OpData = 76;
    private const int OriginalType = 11, SkillId = 3710, UltimateId = 3711, PassiveId = 3712;
    // Functions whose hero lookups belong to the passive (build 153): Steel Guard (guard), Magnificent Poise (evasion chaining, rolls, back steps,
    // stamina cost), Fighter's Resolve (damage reaction), and the Scholar's back-step cancel. Every lookup in them follows the passive hero.
    private static readonly string[] PassiveFunctions = { "ExecGuard", "IsEnableHighGuard", "ExecEvasion", "Rolling_onUpdate", "LadyBackStep2_onUpdate", "AddStamina", "ExecDamage", "IsEnableBackStepCancel" };
    // In ExecEvasion only the Duchess's lookups (dodge chaining) are the passive; the others pick each hero's dodge animation and stay on the base
    // hero (build 153 gave the Tarnished Guardian's dodge with his passive).
    private static readonly Dictionary<string, string> PassiveOnlyHero = new() { ["ExecEvasion"] = "HERO_SPEED" };
    private static readonly string[] Cascade = { "HERO_BALANCE", "HERO_TANK", "HERO_SHOOTER", "HERO_SPEED", "HERO_POWER", "HERO_NECROMANCER", "HERO_MAGIC", "HERO_TECHNICAL", "HERO_BUFFER", "HERO_ATTACKER" };

    private static uint Abc(uint op, uint a, uint b, uint c) => (op << 25) | (b << 17) | (c << 8) | a;
    private static uint Abx(uint op, uint a, uint bx) => (op << 25) | (bx << 8) | a;

    private sealed class Asm
    {
        public readonly List<uint> Code = new();
        private readonly Dictionary<string, int> labels = new();
        private readonly List<(int pc, string label)> jumps = new();
        public void Label(string name) => labels[name] = Code.Count;
        public void Emit(uint word) => Code.Add(word);
        public void Jmp(string label) { jumps.Add((Code.Count, label)); Code.Add(0); }
        public void Resolve()
        {
            foreach (var (pc, label) in jumps)
            {
                int offset = labels[label] - pc - 2;
                if (offset < 0) throw new InvalidOperationException("Only forward jumps are supported.");
                Code[pc] = Abx(OpJmp, 0, 0x10000u | (uint)offset);
            }
        }
    }

    // hks-lookups <c0000.hks>: read-only listing of every function's env(371) lookups and the HERO_ constant each compares against.
    public static int RunList(string[] args)
    {
        var file = HksFile.Read(File.ReadAllBytes(Path.GetFullPath(args[1])));
        foreach (var f in file.AllFunctions())
        {
            var lookups = HeroLookups(f);
            if (lookups.Count == 0) continue;
            var name = f.Name != null ? Encoding.UTF8.GetString(f.Name) : "?";
            Console.WriteLine($"{name}: " + string.Join(" ", lookups.Select(l => l.Hero == "" ? "(none)" : l.Hero)));
        }
        return 0;
    }

    // The env(371) lookups of a function in order: pc of the LOADK of constant 371 and the HERO_ constant that follows it.
    private static List<(int Pc, string Hero)> HeroLookups(HksFile.HksFunction f)
    {
        int c371 = f.Constants.FindIndex(c => c.Num == 371f);
        var result = new List<(int, string)>();
        if (c371 < 0) return result;
        for (int pc = 0; pc < f.Code.Count; pc++)
        {
            if ((f.Code[pc] >> 25) != OpLoadK || ((f.Code[pc] & 0x1FFFF00) >> 8) != (uint)c371) continue;
            string hero = "";
            for (int q = pc + 1; q < Math.Min(pc + 8, f.Code.Count); q++)
            {
                if ((f.Code[q] >> 25) != OpGetGlobalMem) continue;
                var text = f.Constants[(int)((f.Code[q] & 0x1FFFF00) >> 8)].Text;
                if (text != null && text.StartsWith("HERO_")) { hero = text; break; }
            }
            result.Add((pc, hero));
        }
        return result;
    }

    // Points the LOADK at the given pcs to a new constant (appended to the function, padded so the function size stays a multiple of 4).
    private static void Redirect(HksFile.HksFunction f, IEnumerable<int> pcs, int privateId)
    {
        int index = f.Constants.Count;
        f.Constants.Add(HksFile.Constant.Number(privateId));
        foreach (int pc in pcs) f.Code[pc] = Abx(OpLoadK, f.Code[pc] & 0xFF, (uint)index);
    }

    public static int Run(string[] args)
    {
        var input = Path.GetFullPath(args[1]);
        var output = Path.GetFullPath(args[2]);
        int baseHero = int.Parse(args[3]);
        int skillHero = args.Length > 4 ? int.Parse(args[4]) : baseHero;
        int ultimateHero = args.Length > 5 ? int.Parse(args[5]) : baseHero;
        int passiveHero = args.Length > 6 ? int.Parse(args[6]) : skillHero;
        foreach (var h in new[] { baseHero, skillHero, ultimateHero, passiveHero }) if (h is < 1 or > 10) throw new ArgumentOutOfRangeException(nameof(args), "Hero types must be 1..10.");
        if (Directory.Exists(output)) throw new IOException("Choose a new output directory.");
        var data = File.ReadAllBytes(input);
        var file = HksFile.Read(data);
        var main = file.Main;
        if (!file.AllFunctions().Any(f => f.Constants.Any(c => c.Text == "IndexHero"))) throw new InvalidDataException("This is not the Nightreign player script.");
        if (main.Constants.Any(c => c.Text == "__env_orig")) throw new InvalidDataException("Script already patched.");
        if (main.Constants.FindIndex(c => c.Text == "env") >= 0) throw new InvalidDataException("The main chunk is expected not to reference env itself.");

        // ---- redirect the skill and ultimate lookups ---------------------------------------------------------------------------
        HksFile.HksFunction Named(string name) => file.AllFunctions().Single(f => f.Name != null && Encoding.UTF8.GetString(f.Name) == name);
        var attack = Named("ExecAttack");
        var lookups = HeroLookups(attack);
        // Two complete cascades BALANCE..ATTACKER in order: the first belongs to the skill branch, the second to the ultimate branch.
        var cascades = new List<List<int>>();
        for (int i = 0; i + Cascade.Length <= lookups.Count; i++)
            if (Enumerable.Range(0, Cascade.Length).All(k => lookups[i + k].Hero == Cascade[k])) { cascades.Add(Enumerable.Range(i, Cascade.Length).Select(k => lookups[k].Pc).ToList()); i += Cascade.Length - 1; }
        if (cascades.Count != 2) throw new InvalidDataException($"Expected two hero cascades in ExecAttack, found {cascades.Count}.");
        Redirect(attack, cascades[0], SkillId); Redirect(attack, cascades[1], UltimateId);
        AlignConstants(attack, 2);

        var request = Named("GetAttackRequest");
        var requestLookups = HeroLookups(request);
        string[] expected = { "HERO_ATTACKER", "HERO_ATTACKER", "HERO_SPEED", "HERO_ATTACKER", "HERO_SPEED", "HERO_ATTACKER" };
        if (!requestLookups.Select(l => l.Hero).SequenceEqual(expected)) throw new InvalidDataException("GetAttackRequest lookups differ from the inspected layout.");
        Redirect(request, requestLookups.Take(2).Select(l => l.Pc), UltimateId);            // ultimate: "HERO_ATTACKER and skill pressed" checks
        Redirect(request, requestLookups.Skip(2).Select(l => l.Pc), SkillId);               // skill: "HERO_SPEED or HERO_ATTACKER" validity checks
        AlignConstants(request, 2);

        var air = Named("ExecAirUlt");
        var airLookups = HeroLookups(air);
        if (airLookups.Count != 6) throw new InvalidDataException("ExecAirUlt lookups differ from the inspected layout.");
        // ExecAirUlt handles both air requests: the first two lookups (BALANCE, SHOOTER) belong to the air skill, the last four to the air ultimate.
        if (!airLookups.Select(l => l.Hero).SequenceEqual(new[] { "HERO_BALANCE", "HERO_SHOOTER", "HERO_BALANCE", "HERO_TANK", "HERO_SPEED", "HERO_ATTACKER" })) throw new InvalidDataException("ExecAirUlt lookups differ from the inspected layout.");
        Redirect(air, airLookups.Take(2).Select(l => l.Pc), SkillId);
        Redirect(air, airLookups.Skip(2).Select(l => l.Pc), UltimateId);
        AlignConstants(air, 2);
        // Skills that do not go through the generic skill request: the Duchess's Restage ("Dejavu") and the Undertaker's Trance check the hero type
        // in their own functions, and the Undertaker's trance state (effects 709000/709010/709200) changes movement, stops and attack chains.
        int extraSkill = 0, extraUltimate = 0;
        var touched = new HashSet<string> { "ExecAttack", "GetAttackRequest", "ExecAirUlt", "ExecAttackerUltCounterReset" };
        touched.UnionWith(new[] { "ExecChangeDejavuBlend", "ExecDejavu", "ExecChangeTranceBlend", "ExecTrance", "ExecTranceEnd", "IsTranceMode", "IsDemonSwordMode", "IsDemonBeastMode" });
        // Build 159: the Revenant's summon mode (Summon Spirit has no cooldown while it is active) and her dual-wield check follow the skill too.
        var whole = new[] { "ExecChangeDejavuBlend", "ExecDejavu", "ExecChangeTranceBlend", "ExecTrance", "ExecTranceEnd", "IsTranceMode", "IsDemonSwordMode", "IsSummonNecromanceMode", "IsEnableDualWielding" };
        touched.UnionWith(new[] { "IsSummonNecromanceMode", "IsEnableDualWielding" });
        var handled = new HashSet<HksFile.HksFunction> { attack, request, air };
        foreach (var name in whole)
        {
            var f = Named(name);
            var l = HeroLookups(f);
            if (l.Count == 0 || l.Any(x => x.Hero != "HERO_SPEED" && x.Hero != "HERO_ATTACKER" && x.Hero != "HERO_TECHNICAL" && x.Hero != "HERO_NECROMANCER")) throw new InvalidDataException(name + " lookups differ from the inspected layout.");
            Redirect(f, l.Select(x => x.Pc), SkillId); AlignConstants(f, 1); handled.Add(f); extraSkill += l.Count;
        }
        // The Executor's ultimate (beast form, effect 707115) follows the ultimate hero.
        var beast = Named("IsDemonBeastMode");
        var beastLookups = HeroLookups(beast);
        if (beastLookups.Count != 1 || beastLookups[0].Hero != "HERO_TECHNICAL") throw new InvalidDataException("IsDemonBeastMode lookups differ from the inspected layout.");
        Redirect(beast, beastLookups.Select(x => x.Pc), UltimateId); AlignConstants(beast, 1); handled.Add(beast); extraUltimate += 1;
        var counter = Named("ExecAttackerUltCounterReset");
        var counterLookups = HeroLookups(counter);
        if (counterLookups.Count != 1 || counterLookups[0].Hero != "HERO_ATTACKER") throw new InvalidDataException("ExecAttackerUltCounterReset lookups differ from the inspected layout.");
        Redirect(counter, counterLookups.Select(x => x.Pc), UltimateId); AlignConstants(counter, 1); handled.Add(counter); extraUltimate += 1;
        var tranceEffects = new HashSet<float> { 709000f, 709010f, 709200f };
        foreach (var f in file.AllFunctions())
        {
            if (handled.Contains(f)) continue;
            var pcs = new List<int>();
            foreach (var (pc, hero) in HeroLookups(f))
            {
                if (hero != "HERO_ATTACKER") continue;
                bool trance = false;
                for (int q = pc + 1; q < Math.Min(pc + 16, f.Code.Count) && !trance; q++)
                    if ((f.Code[q] >> 25) == OpLoadK) { var c = f.Constants[(int)((f.Code[q] & 0x1FFFF00) >> 8)]; trance = c.Num is float v && tranceEffects.Contains(v); }
                if (trance) pcs.Add(pc);
            }
            if (pcs.Count == 0) continue;
            if (f.Name == null) throw new InvalidDataException("Unnamed function with trance lookups.");
            Redirect(f, pcs, SkillId); AlignConstants(f, 1); extraSkill += pcs.Count; touched.Add(Encoding.UTF8.GetString(f.Name));
            Console.WriteLine("  trance lookups redirected in " + (f.Name != null ? Encoding.UTF8.GetString(f.Name) : "?") + ": " + pcs.Count);
        }
        int passiveLookups = 0;
        foreach (var name in PassiveFunctions)
        {
            var f = Named(name);
            if (handled.Contains(f)) throw new InvalidDataException(name + " is already redirected.");
            var l = HeroLookups(f);
            if (l.Count == 0 || l.Any(x => !x.Hero.StartsWith("HERO_"))) throw new InvalidDataException(name + " lookups differ from the inspected layout.");
            if (PassiveOnlyHero.TryGetValue(name, out var only)) l = l.Where(x => x.Hero == only).ToList();
            Redirect(f, l.Select(x => x.Pc), PassiveId); AlignConstants(f, 1); handled.Add(f); touched.Add(name); passiveLookups += l.Count;
        }
        Console.WriteLine($"  extra skill lookups {extraSkill}, extra ultimate lookups {extraUltimate}, passive lookups {passiveLookups}");
        var redirected = new { skill = cascades[0].Count + 4 + 2 + extraSkill, ultimate = cascades[1].Count + 2 + 4 + extraUltimate, passive = passiveLookups };

        // ---- wrapper function ----------------------------------------------------------------------------------------------
        // Constants: 0 "__env_orig", 1 nil, 2 nil (global cache slots), 3 371, 4 11, 5 3710, 6 3711, 7 base, 8 skill, 9 ultimate, 10 3712, 11 passive.
        // (3712 and the passive hero come last so the runtime's view of entries 3..9 keeps its offsets; the passive hero is 96 bytes after 3710.)
        var wrapper = new HksFile.HksFunction
        {
            F0 = 0, Params = 4, B0 = 0, Slots = 10, U2 = 1, LineBegin = 1, LineEnd = 1, Path = main.Children[0].Path, Name = Encoding.UTF8.GetBytes("EnvHeroTypeWrapper"),
            Constants =
            {
                HksFile.Constant.String("__env_orig"), HksFile.Constant.Nil(), HksFile.Constant.Nil(),
                HksFile.Constant.Number(371), HksFile.Constant.Number(OriginalType), HksFile.Constant.Number(SkillId), HksFile.Constant.Number(UltimateId),
                HksFile.Constant.Number(baseHero), HksFile.Constant.Number(skillHero), HksFile.Constant.Number(ultimateHero),
                HksFile.Constant.Number(PassiveId), HksFile.Constant.Number(passiveHero)
            }
        };
        var asm = new Asm();
        // R4 = the hero the answer will be replaced with (kept BELOW the call base: a call may overwrite every register above its base register);
        // the private ids 3710/3711 become a plain 371 lookup. The call uses R5 as its function register, R6..R9 as arguments, result in R5.
        asm.Emit(Abc(OpEq, 0, 0, 0x100 | 5)); asm.Jmp("notSkill");
        asm.Emit(Abx(OpLoadK, 4, 8)); asm.Emit(Abx(OpLoadK, 0, 3)); asm.Jmp("dispatch");
        asm.Label("notSkill");
        asm.Emit(Abc(OpEq, 0, 0, 0x100 | 6)); asm.Jmp("notUltimate");
        asm.Emit(Abx(OpLoadK, 4, 9)); asm.Emit(Abx(OpLoadK, 0, 3)); asm.Jmp("dispatch");
        asm.Label("notUltimate");
        asm.Emit(Abc(OpEq, 0, 0, 0x100 | 10)); asm.Jmp("base");
        asm.Emit(Abx(OpLoadK, 4, 11)); asm.Emit(Abx(OpLoadK, 0, 3)); asm.Jmp("dispatch");
        asm.Label("base");
        asm.Emit(Abx(OpLoadK, 4, 7));
        asm.Label("dispatch");
        void CallOriginal(int extraArgs)
        {
            asm.Emit(Abx(OpGetGlobalMem, 5, 0)); asm.Emit(Abx(OpData, 20, 1));
            for (int i = 0; i <= extraArgs; i++) asm.Emit(Abc(OpMove, (uint)(6 + i), (uint)i, 0));
            asm.Emit(Abc(OpCallI, 5, (uint)(2 + extraArgs), 2));      // R5 = __env_orig(R0..R(extraArgs))
        }
        asm.Emit(Abc(OpTest, 3, 0, 0)); asm.Jmp("three");
        CallOriginal(3); asm.Jmp("check");
        asm.Label("three");
        asm.Emit(Abc(OpTest, 2, 0, 0)); asm.Jmp("two");
        CallOriginal(2); asm.Jmp("check");
        asm.Label("two");
        asm.Emit(Abc(OpTest, 1, 0, 0)); asm.Jmp("one");
        CallOriginal(1); asm.Jmp("check");
        asm.Label("one");
        CallOriginal(0);
        asm.Label("check");
        asm.Emit(Abc(OpEq, 0, 0, 0x100 | 3)); asm.Jmp("return");     // id == 371 ?
        asm.Emit(Abc(OpEq, 0, 5, 0x100 | 4)); asm.Jmp("return");     // result == 11 ?
        asm.Emit(Abc(OpMove, 5, 4, 0));                              // result = the chosen hero for this kind of lookup
        asm.Label("return");
        asm.Emit(Abc(OpReturn, 5, 2, 0));
        asm.Resolve();
        wrapper.Code.AddRange(asm.Code);
        wrapper.U3 = wrapper.Code.Count;
        for (int i = 0; i < wrapper.Code.Count; i++) wrapper.Lines.Add(1);
        foreach (var name in new[] { "id", "a", "b", "c" })
            wrapper.Locals.Add(new HksFile.LocalVar { Name = Encoding.UTF8.GetBytes(name), Start = 0, End = wrapper.Code.Count });
        int wrapperIndex = main.Children.Count;
        main.Children.Add(wrapper);

        // ---- main chunk: install the wrapper first thing -----------------------------------------------------------------
        int baseConstant = main.Constants.Count;     // "env", nil, nil, "__env_orig", nil (filler keeps 4-byte alignment)
        main.Constants.Add(HksFile.Constant.String("env")); main.Constants.Add(HksFile.Constant.Nil()); main.Constants.Add(HksFile.Constant.Nil());
        main.Constants.Add(HksFile.Constant.String("__env_orig")); main.Constants.Add(HksFile.Constant.Nil());
        var prologue = new List<uint>
        {
            Abx(OpGetGlobalMem, 0, (uint)baseConstant), Abx(OpData, 20, (uint)baseConstant + 1),
            Abx(OpSetGlobal, 0, (uint)baseConstant + 3),
            Abx(OpClosure, 0, (uint)wrapperIndex),
            Abx(OpSetGlobal, 0, (uint)baseConstant)
        };
        main.Code.InsertRange(0, prologue);
        main.Lines.InsertRange(0, Enumerable.Repeat(main.Lines[0], prologue.Count));
        foreach (var local in main.Locals) { local.Start += prologue.Count; local.End += prologue.Count; }
        main.U3 += prologue.Count;

        var patched = file.Write();
        // ---- verification -------------------------------------------------------------------------------------------------
        var check = HksFile.Read(patched);
        var original = HksFile.Read(data);
        if (check.AllFunctions().Count() != original.AllFunctions().Count() + 1) throw new InvalidDataException("Function count mismatch after patch.");
        int changedInstructions = 0;
        for (int i = 0; i < original.Main.Children.Count; i++)
        {
            var before = original.Main.Children[i]; var after = check.Main.Children[i];
            if (before.Code.Count != after.Code.Count) throw new InvalidDataException("Child function size changed: " + i);
            int diff = Enumerable.Range(0, before.Code.Count).Count(k => before.Code[k] != after.Code[k]);
            changedInstructions += diff;
            if (diff > 0 && !(after.Name != null && touched.Contains(Encoding.UTF8.GetString(after.Name)))) throw new InvalidDataException("Unexpected change in function " + i);
        }
        if (changedInstructions != redirected.skill + redirected.ultimate + redirected.passive) throw new InvalidDataException($"Changed {changedInstructions} instructions, expected {redirected.skill + redirected.ultimate + redirected.passive}.");
        if (!check.Main.Code.Skip(prologue.Count).SequenceEqual(original.Main.Code)) throw new InvalidDataException("Main code changed beyond the prologue.");
        if (!check.Main.Constants.Take(original.Main.Constants.Count).Zip(original.Main.Constants).All(p => p.First.Type == p.Second.Type && p.First.Raw.SequenceEqual(p.Second.Raw))) throw new InvalidDataException("Existing constants changed.");
        int constantBytes = main.Constants.Skip(baseConstant).Sum(c => c.Type switch { 4 => 1 + 8 + c.Raw.Length + 1, 0 => 1, _ => 1 + c.Raw.Length });
        if ((prologue.Count * 4 * 2 + constantBytes) % 4 != 0) throw new InvalidDataException("Patch breaks 4-byte alignment of the child functions.");

        var destination = Path.Combine(output, "mod", "action", "script", "c0000.hks");
        Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
        File.WriteAllBytes(destination, patched);
        File.WriteAllText(Path.Combine(output, "armor-pieces.json"), JsonSerializer.Serialize(new
        {
            kind = "tarnished-hks-hero-type", sets = Array.Empty<object>(), baseHero, skillHero, ultimateHero, passiveHero, originalSha256 = Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant(),
            wrapperInstructions = wrapper.Code.Count, redirectedLookups = new { skill = redirected.skill, ultimate = redirected.ultimate, passive = redirected.passive }, addedBytes = patched.Length - data.Length,
            files = new[] { new { path = "action/script/c0000.hks", sha256 = Convert.ToHexString(SHA256.HashData(patched)).ToLowerInvariant() } }
        }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"Patched c0000.hks: wrapper {wrapper.Code.Count} instructions; hero type 11 -> base {baseHero}, skill {skillHero}, ultimate {ultimateHero}; redirected {redirected.skill} skill and {redirected.ultimate} ultimate lookups");
        return 0;
    }

    // Keeps a function's size a multiple of 4 after appending `added` number constants (5 bytes each) by adding nil constants (1 byte each).
    private static void AlignConstants(HksFile.HksFunction f, int added)
    {
        int bytes = added * 5;
        while (bytes % 4 != 0) { f.Constants.Add(HksFile.Constant.Nil()); bytes++; }
    }
}
