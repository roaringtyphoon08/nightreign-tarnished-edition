using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

// Normal RH slot0 only. The version4 field is qualified by the pinned native accessor,
// not by applying the incompatible public version3 CharaInit definition.
internal static class CustomStarterPatcher
{
    internal sealed record Plan(string SourceHash, ulong Version, int Before, int Weapon);
    internal static Plan ReadPlan(ReadOnlyMemory<byte> bytes)
    {
        using var doc = JsonDocument.Parse(bytes); var p = doc.RootElement;
        CustomStatPatcher.Keys(p, "formatVersion", "kind", "sourceSha256", "regulationVersion", "heroId", "presetId", "expectedRightWeapon", "weaponId");
        CustomStatPatcher.Require(p.GetProperty("formatVersion").GetInt32() == 1 && p.GetProperty("kind").GetString() == "custom-hero-starter-weapon", "Unsupported starter plan");
        CustomStatPatcher.Require(p.GetProperty("heroId").GetInt32() == 11 && p.GetProperty("presetId").GetInt32() == 51000, "Only prototype11/preset51000 supported");
        string hash = p.GetProperty("sourceSha256").GetString()!;
        CustomStatPatcher.Require(hash.Length == 64 && hash.All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f'), "Invalid SHA256");
        int before = p.GetProperty("expectedRightWeapon").GetInt32(), weapon = p.GetProperty("weaponId").GetInt32();
        CustomStatPatcher.Require(before > 0 && weapon > 0 && before != weapon, "Positive distinct weapon IDs required");
        return new Plan(hash, p.GetProperty("regulationVersion").GetUInt64(), before, weapon);
    }
    internal static int I32(byte[] row, int offset) => BinaryPrimitives.ReadInt32LittleEndian(row.AsSpan(offset, 4));
    internal static PARAM Init(byte[] bytes)
    {
        var p = CustomStatPatcher.Opaque(bytes);
        CustomStatPatcher.Require(!p.BigEndian && p.ParamdefDataVersion == 4 && p.DetectedSize == 320, "Pinned little-endian CharaInit v4/320 required");
        CustomStatPatcher.Require(p.Rows.Select(r => r.ID).Distinct().Count() == p.Rows.Count && p.Write().AsSpan().SequenceEqual(bytes), "Duplicate IDs or non-exact CharaInit baseline");
        return p;
    }
    internal static byte[] Patch(byte[] initBytes, byte[] weaponBytes, byte[] shopBytes, string assets, Plan plan)
    {
        var init = Init(initBytes);
        var weapons = CustomStatPatcher.Exact(weaponBytes, assets, "EquipParamWeapon", plan.Version);
        var shops = CustomStatPatcher.Exact(shopBytes, assets, "ShopLineupParam", plan.Version);
        foreach (var (id, right, left, hero) in new[] { (50000,3750000,30750000,1), (50100,18750000,32750000,2), (50200,41750000,-1,3), (50700,9750000,-1,8) })
        {
            var row = init[id]; CustomStatPatcher.Require(row != null, "Missing native layout control");
            var data = CustomStatPatcher.Payload(row!);
            CustomStatPatcher.Require(I32(data,4) == right && I32(data,12) == left && data[0xde] == hero
                && data[0xd8] == 0 && data[0xdb] == 0, "Native normal weapon/control offsets differ");
        }
        var target = init[51000]; CustomStatPatcher.Require(target != null, "Missing prototype preset");
        var payload = CustomStatPatcher.Payload(target!);
        CustomStatPatcher.Require(payload[0xde] == 11 && payload[0xd8] == 0 && I32(payload,4) == plan.Before, "Prototype identity/direct-RH-slot precondition failed");
        var weapon = weapons[plan.Weapon];
        CustomStatPatcher.Require(weapon != null && Convert.ToInt32(weapon["wepType"].Value) > 0
            && Convert.ToInt32(weapon["equipModelId"].Value) > 0, "Missing normal weapon/model class");
        // This is a conservative player-loadout candidate gate, not a claim that arbitrary
        // named rows are usable. No rarity filter: native player presets or weapon shops.
        bool nativePreset = init.Rows.Where(r => r.ID >= 50000 && r.ID <= 50900 && r.ID % 100 == 0).Any(r =>
        {
            var d = CustomStatPatcher.Payload(r);
            int[] offsets = [4,8,20,12,16,24]; int[] flags = [0xd8,0xd9,0xda,0xdb,0xdc,0xdd];
            return offsets.Where((offset,index) => d[flags[index]] == 0 && I32(d,offset) == plan.Weapon).Any();
        });
        bool shop = shops.Rows.Any(r => Convert.ToInt32(r["equipType"].Value) == 0 && Convert.ToInt32(r["equipId"].Value) == plan.Weapon);
        CustomStatPatcher.Require(nativePreset || shop, "No installed native player-preset or weapon-shop provenance");
        var changed = payload.ToArray(); BinaryPrimitives.WriteInt32LittleEndian(changed.AsSpan(4,4), plan.Weapon);
        target!["payload"].Value = changed;
        var result = init.Write(); Verify(initBytes, result, plan); return result;
    }
    internal static void Verify(byte[] before, byte[] after, Plan plan)
    {
        var a = Init(before); var b = Init(after); CustomStatPatcher.Header(a,b);
        CustomStatPatcher.Require(a.Rows.Select(r => r.ID).SequenceEqual(b.Rows.Select(r => r.ID)), "Preset rows or ordering changed");
        foreach (var old in a.Rows)
        {
            var row = b[old.ID]; CustomStatPatcher.Require(row != null && row.Name == old.Name, "Preset metadata changed");
            var expected = CustomStatPatcher.Payload(old).ToArray();
            if (old.ID == 51000) BinaryPrimitives.WriteInt32LittleEndian(expected.AsSpan(4,4), plan.Weapon);
            CustomStatPatcher.Require(CustomStatPatcher.Payload(row!).AsSpan().SequenceEqual(expected), "Change outside prototype RH first weapon");
        }
    }
    public static int Run(string[] args)
    {
        var root = Path.GetFullPath(Directory.GetCurrentDirectory());
        var game = Path.GetFullPath(args[1]); var assets = Path.GetFullPath(args[2]);
        var source = Path.Combine(Path.GetFullPath(args[3]), "mod/regulation.bin");
        var planPath = Path.GetFullPath(args[4]); var output = Path.GetFullPath(args[5]);
        foreach (var p in new[] {game,assets,source,planPath,output}) CustomStatPatcher.NoLinks(p);
        CustomStatPatcher.Require(new[] {"local","dist"}.Any(d => output.StartsWith(Path.Combine(root,d)+Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
            && !output.StartsWith(game+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase), "Output must be a new workspace local/dist directory outside game");
        CustomStatPatcher.Require(!Directory.Exists(output) && !File.Exists(output), "Output already exists");
        var bytes = File.ReadAllBytes(source); var planBytes = File.ReadAllBytes(planPath); var plan = ReadPlan(planBytes);
        CustomStatPatcher.Require(CustomStatPatcher.Hash(bytes) == plan.SourceHash, "Source differs from plan");
        CustomStatPatcher.Configure(game);
        var binder = SFUtil.DecryptNightreignRegulation(bytes);
        CustomStatPatcher.Require(ulong.Parse(binder.Version) == plan.Version, "Regulation version differs");
        var hero = CustomStatPatcher.Exact(CustomStatPatcher.Find(binder,"HeroParam").Bytes.ToArray(),assets,"HeroParam",plan.Version);
        CustomStatPatcher.Require(hero[11] != null, "Missing custom hero");
        var original = binder.Files.ToDictionary(f => f.ID, f => (f.Name,f.Flags,Bytes:f.Bytes.ToArray()));
        var init = CustomStatPatcher.Find(binder,"CharaInitParam");
        var weapons = CustomStatPatcher.Find(binder,"EquipParamWeapon"); var shops = CustomStatPatcher.Find(binder,"ShopLineupParam");
        init.Bytes = Patch(init.Bytes.ToArray(),weapons.Bytes.ToArray(),shops.Bytes.ToArray(),assets,plan);
        var changedBytes = init.Bytes.ToArray();
        var encrypted = SFUtil.EncryptNightreignRegulation(binder,SHA256.HashData(planBytes)[..16]);
        var check = SFUtil.DecryptNightreignRegulation(encrypted);
        CustomStatPatcher.Require(check.Version == binder.Version && check.Format == binder.Format && check.Unk04 == binder.Unk04
            && check.Unk05 == binder.Unk05 && check.BigEndian == binder.BigEndian && check.BitBigEndian == binder.BitBigEndian
            && check.Unicode == binder.Unicode && check.Extended == binder.Extended
            && check.Files.Select(f=>f.ID).SequenceEqual(binder.Files.Select(f=>f.ID)), "Binder metadata changed");
        foreach (var file in check.Files)
        {
            var old = original[file.ID]; CustomStatPatcher.Require(file.Name == old.Name && file.Flags == old.Flags
                && file.Bytes.Span.SequenceEqual(file.ID == init.ID ? changedBytes : old.Bytes), "Unexpected binder change");
        }
        Verify(original[init.ID].Bytes,CustomStatPatcher.Find(check,"CharaInitParam").Bytes.ToArray(),plan);
        CustomStatPatcher.Require(CustomStatPatcher.Hash(File.ReadAllBytes(source)) == plan.SourceHash && File.ReadAllBytes(planPath).AsSpan().SequenceEqual(planBytes), "Inputs changed during conversion");
        Directory.CreateDirectory(Path.Combine(output,"mod"));
        File.WriteAllBytes(Path.Combine(output,"mod/regulation.bin"),encrypted); File.WriteAllBytes(Path.Combine(output,"plan.json"),planBytes);
        var proof = new {kind="custom-hero-starter-weapon",formatVersion=1,sourcePath=source,sourceSha256=plan.SourceHash,
            exeSha256=CustomStatPatcher.ExeHash,planSha256=CustomStatPatcher.Hash(planBytes),outputSha256=CustomStatPatcher.Hash(encrypted),
            regulationVersion=plan.Version,heroId=11,presetId=51000,rightWeaponOffset=4,normalPathFlagOffset=0xd8,
            previousRightWeapon=plan.Before,rightWeapon=plan.Weapon,nativeAccessorRva="0xe87f80",nativeConsumerCallRva="0x20594e",
            nativeRowsByteIdentical=true,otherPresetBytesByteIdentical=true,allOtherTablesByteIdentical=true,rarityFiltered=false,dormantPowerChanged=false,
            limitations=new[]{"Regulation delta only; no runtime equip/save implementation","Initial native player-loadout candidate; in-game starter/reload/expedition application unverified",
                "Offhand, helper weapons, effects, stats, native heroes and Dormant Power unchanged"}};
        File.WriteAllText(Path.Combine(output,"verification.json"),JsonSerializer.Serialize(proof,new JsonSerializerOptions{WriteIndented=true})+"\n");
        Console.WriteLine("Verified preset51000 RH slot0 only: "+plan.Before+" -> "+plan.Weapon+"; Dormant Power unchanged. "+output); return 0;
    }
}
