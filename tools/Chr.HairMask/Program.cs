// Original, offline, preview-only diagnostic converter. No game process calls.
using System.Buffers.Binary;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using SoulsFormats;

internal static class Program
{
    private const string SourceSha = "b90a957656b87ddfa54a68f30180375a08b6740339c7dff48105d977481c16ac";
    private const string FlverSha = "d7c87cfdec2a25ff0f08e6e4498f8b6b310b46c3580a9c46ad6c0cd759f7d7a7";
    private const string SelectedStreamSha = "80c9b1f38dc67b950436e842e06b605ee463b27cf33ce14a6c39b0074e7f8eb5";
    private const string NrExeSha = "9545e8732919bb6a63904cb73223641b3c4f9a67869be5722612acca413e8b3a";
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true, IncludeFields = true };
    private static int checks;

    public static int Main(string[] args)
    {
        try
        {
            Require(args.Length is 3 or 4 && args[0] is "self-test" or "convert" or "release-convert", "Usage: convert|release-convert <NR-game> <original-HR0113-binder> <fresh-output>, or self-test <NR-game> <original-HR0113-binder>");
            Require(args.Length == (args[0] == "self-test" ? 3 : 4), "Argument count");
            bool release=args[0]=="release-convert";
            var repo = release ? "" : Repository(); var game = Path.GetFullPath(args[1]); var input = Path.GetFullPath(args[2]);
            var output = args.Length == 4 ? Path.GetFullPath(args[3]) : null;
            NoReparse(game); NoReparse(input);
            Require(HashFile(Path.Combine(game, "nightreign.exe")) == NrExeSha, "Supported installed NR executable");
            void CheckOutput(){if(release){NoReparse(output!);Require(!File.Exists(output)&&!Directory.Exists(output),"Output already exists");foreach(var root in new[]{game,Path.GetDirectoryName(input)!})Require(!output!.Equals(root,StringComparison.OrdinalIgnoreCase)&&!output.StartsWith(root+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase),"Output must be outside sources");}else Destination(output!,Path.Combine(repo,"local"));}
            if (output != null) CheckOutput();
            var disk = File.ReadAllBytes(input);
            Require(Hash(disk) == SourceSha, "Pinned original HR0113 binder");
            NativeLibrary.SetDllImportResolver(typeof(SFUtil).Assembly, (name, _, _) => name.StartsWith("oo2core_", StringComparison.Ordinal) ? NativeLibrary.Load(Path.Combine(game, name)) : IntPtr.Zero);
            Directory.SetCurrentDirectory(game);
            var original = BND4.Read(disk); var source = original.Files.Single(f => f.ID == 200);
            Require(Hash(source.Bytes.Span) == FlverSha, "Pinned source FLVER");
            var model = FLVER2.Read(source.Bytes); ValidateSource(model);
            if (args[0] == "self-test")
            {
                int refusals = SelfTest(source.Bytes);
                Console.WriteLine(JsonSerializer.Serialize(new { kind = "hair64-preview-converter-self-test", checks, refusals, sourceSha256 = SourceSha }, JsonOptions));
                return 0;
            }
            var selected = model.Meshes[3];
            var beforeStream = Stream(source.Bytes.Span, selected.VertexBuffers.Single()).ToArray();
            Require(beforeStream.Length == 44352 && Hash(beforeStream) == SelectedStreamSha, "Exact original #64 vertex stream");
            model.Meshes = [selected];
            var changedFlver = model.Write();
            var decoded = FLVER2.Read(changedFlver);
            Require(decoded.Meshes.Count == 1 && decoded.Materials[decoded.Meshes[0].MaterialIndex].Name == "#64#_Hair", "Only original #64 retained");
            Require(Stream(changedFlver, decoded.Meshes[0].VertexBuffers.Single()).SequenceEqual(beforeStream), "Exact original selected vertex stream survives");
            EqualMesh(selected, decoded.Meshes[0]);
            Equal(model.Header, decoded.Header, "FLVER header");
            Equal(model.Materials, decoded.Materials, "Every material and sampler");
            Equal(model.Nodes, decoded.Nodes, "Every source node and binding");
            Equal(model.BufferLayouts, decoded.BufferLayouts, "Every original layout");
            Equal(model.GXLists, decoded.GXLists, "Every original GX list");
            Equal(model.Dummies, decoded.Dummies, "Every original dummy");
            Equal(model.Skeletons, decoded.Skeletons, "Every original skeleton");
            var changed = BND4.Read(disk); changed.Files.Single(f => f.ID == 200).Bytes = changedFlver;
            var encoded = changed.Write(); var verify = BND4.Read(encoded);
            EqualBinderHeader(original, verify);
            Require(verify.Files.Count == original.Files.Count, "Binder entry count retained");
            for (int i = 0; i < original.Files.Count; ++i)
            {
                var a = original.Files[i]; var b = verify.Files[i];
                Require(a.ID == b.ID && a.Name == b.Name && a.Flags == b.Flags && a.CompressionType == b.CompressionType, "Entry metadata/order " + i);
                Require(b.Bytes.Span.SequenceEqual(a.ID == 200 ? changedFlver : a.Bytes.Span), "Only selected FLVER payload changes " + i);
            }
            Require(Hash(File.ReadAllBytes(input)) == SourceSha, "Source file remains intact");
            CheckOutput(); Directory.CreateDirectory(output!); NoReparse(output!);
            var parts = release ? Path.Combine(output!, "mod", "parts") : Path.Combine(output!, "parts"); Directory.CreateDirectory(parts);
            var target = Path.Combine(parts, "hr_a_0113.partsbnd.dcx");
            using (var f = new FileStream(target, FileMode.CreateNew, FileAccess.Write, FileShare.None)) f.Write(encoded);
            var manifest = new
            {
                kind = "original-hair2-full-mask-preview-diagnostic", sourceBinderSha256 = SourceSha, sourceFlverSha256 = FlverSha,
                nrExecutableSha256 = NrExeSha, source = input, outputBinderSha256 = Hash(encoded), outputFlverSha256 = Hash(changedFlver),
                menuItem = 701, displayedStyle = 2, selector = 113, resource = "HR_A_0113", retainedSourceMeshIndex = 3,
                retainedMask = 64, removedSourceMeshIndices = new[] { 0, 1, 2, 4 }, sourceMeshCount = 5, outputMeshCount = 1,
                vertexCount = 1008, positionStreamStride = 44, selectedVertexStreamSha256 = SelectedStreamSha,
                faceSetFlags = selected.FaceSets.Select(f => (uint)f.Flags), faceSetIndexCounts = selected.FaceSets.Select(f => f.Indices.Count),
                retainedSourceVertexStreamExact = true, texturesMaterialsNodesGxLayoutsSkeletonsUnchanged = true,
                unaffectedBinderEntriesExact = true, checks, inGameVerified = false,
                limitations = new[] {
                    "Preview-only isolation test, not an established native mask fix.",
                    "Full mask #64 is not the exact union of alternative hairline geometry.",
                    "World helmet haircut-mask behavior is deliberately not preserved by this diagnostic.",
                    "Native hair registry must expect one mesh before accepting this diagnostic.",
                    "Does not alter hair vertex positions, skin, shaders, textures, transforms or bindings." }
            };
            using (var f = new FileStream(Path.Combine(output!, "manifest.json"), FileMode.CreateNew)) JsonSerializer.Serialize(f, manifest, JsonOptions);
            Console.WriteLine($"Prepared separate HR0113 full-mask preview diagnostic: {checks} checks; {target}");
            return 0;
        }
        catch (Exception e) { Console.Error.WriteLine(e.Message); return 1; }
    }
    private static void ValidateSource(FLVER2 m)
    {
        Require(m.Header.Version == 0x2001a && !m.Header.BigEndian, "Pinned source format");
        Require(m.Meshes.Count == 5 && m.Materials.Count == 5, "Five source variants");
        int[] counts = [213, 606, 510, 1008, 876];
        for (int i = 0; i < 5; ++i)
        {
            var mesh = m.Meshes[i]; Require(mesh.MaterialIndex == i && m.Materials[i].Name == $"#{61 + i}#_Hair", "Original mask identity " + i);
            Require(mesh.Vertices.Count == counts[i] && mesh.UseBoneWeights && mesh.BoneIndices.Count == 0, "Original vertex/binding shape " + i);
            Require(mesh.VertexBuffers.Count == 1 && Field(mesh.VertexBuffers[0], "VertexSize") == 44, "Original interleaved stream " + i);
            uint[] flags = [0, 0x1000000, 0x2000000, 0x80000000, 0x81000000, 0x82000000];
            Require(mesh.FaceSets.Select(f => (uint)f.Flags).SequenceEqual(flags), "Original LOD/motion face sets " + i);
            foreach (var v in mesh.Vertices) Require(float.IsFinite(v.Position.X) && float.IsFinite(v.Position.Y) && float.IsFinite(v.Position.Z) && v.BoneWeights[0] >= 0, "Finite source attributes");
        }
    }
    private static int SelfTest(Memory<byte> source)
    {
        int refused = 0;
        void Reject(Action<FLVER2> mutate)
        {
            var candidate = FLVER2.Read(source); mutate(candidate);
            try { ValidateSource(candidate); } catch (InvalidDataException) { ++refused; return; }
            throw new InvalidDataException("Malformed source was accepted.");
        }
        Reject(m => m.Meshes.RemoveAt(0)); Reject(m => m.Materials.RemoveAt(4));
        Reject(m => m.Materials[3].Name = "#65#_Hair"); Reject(m => m.Meshes[3].MaterialIndex = 4);
        Reject(m => m.Meshes[3].Vertices.RemoveAt(0)); Reject(m => m.Meshes[3].UseBoneWeights = false);
        Reject(m => m.Meshes[3].BoneIndices.Add(1)); Reject(m => m.Meshes[3].VertexBuffers.Clear());
        Reject(m => m.Meshes[3].FaceSets.RemoveAt(0)); Reject(m => m.Meshes[3].FaceSets[0].Flags = FLVER2.FaceSet.FSFlags.LodLevel1);
        Reject(m => m.Meshes[3].Vertices[0].Position = new(float.NaN, 0, 0)); Reject(m => m.Header.BigEndian = true);
        Require(refused == 12, "All structural source refusals"); return refused;
    }
    private static int Field(FLVER2.VertexBuffer b, string name) => (int)typeof(FLVER2.VertexBuffer).GetField(name, BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(b)!;
    private static ReadOnlySpan<byte> Stream(ReadOnlySpan<byte> flver, FLVER2.VertexBuffer b)
    {
        int start = BinaryPrimitives.ReadInt32LittleEndian(flver.Slice(12, 4)); int length = BinaryPrimitives.ReadInt32LittleEndian(flver.Slice(16, 4));
        int offset = Field(b, "BufferOffset"), count = Field(b, "VertexCount"), stride = Field(b, "VertexSize"), bytes = checked(count * stride);
        Require(offset >= 0 && bytes >= 0 && offset <= length - bytes && start >= 0 && start <= flver.Length - offset - bytes, "Bounded vertex stream");
        return flver.Slice(start + offset, bytes);
    }
    private static void EqualMesh(FLVER2.Mesh a, FLVER2.Mesh b)
    {
        Require(a.NodeIndex == b.NodeIndex && a.MaterialIndex == b.MaterialIndex && a.UseBoneWeights == b.UseBoneWeights, "Selected mesh identity");
        Equal(a.Vertices, b.Vertices, "All selected decoded vertex attributes"); Equal(a.FaceSets, b.FaceSets, "All selected original indices/flags");
        Equal(a.BoneIndices, b.BoneIndices, "Selected palette"); Equal(a.BoundingBox, b.BoundingBox, "Selected bounds");
    }
    private static void EqualBinderHeader(BND4 a, BND4 b) => Require(a.Version == b.Version && a.Format == b.Format && a.Unk04 == b.Unk04 && a.Unk05 == b.Unk05 && a.BigEndian == b.BigEndian && a.BitBigEndian == b.BitBigEndian && a.Unicode == b.Unicode && a.Extended == b.Extended && a.Compression == b.Compression, "Original binder header/compression");
    private static void Equal<T>(T a, T b, string label) => Require(JsonSerializer.Serialize(a, JsonOptions) == JsonSerializer.Serialize(b, JsonOptions), label);
    private static string Repository()
    { for (var d = new DirectoryInfo(Directory.GetCurrentDirectory()); d != null; d = d.Parent) if (File.Exists(Path.Combine(d.FullName, "tools/Chr.Data/Chr.Data.csproj"))) return d.FullName; throw new IOException("Run from project workspace."); }
    private static void Destination(string p, string root) { Require(p.StartsWith(root + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase), "Output must be a fresh project-local child"); NoReparse(p); Require(!File.Exists(p) && !Directory.Exists(p), "Output already exists"); }
    private static void NoReparse(string p) { for (string? d = Path.GetFullPath(p); d != null; d = Path.GetDirectoryName(d)) if ((File.Exists(d) || Directory.Exists(d)) && (File.GetAttributes(d) & FileAttributes.ReparsePoint) != 0) throw new IOException("Reparse paths refused."); }
    private static string Hash(ReadOnlySpan<byte> b) => Convert.ToHexString(SHA256.HashData(b)).ToLowerInvariant();
    private static string HashFile(string p) { NoReparse(p); using var f = File.OpenRead(p); return Convert.ToHexString(SHA256.HashData(f)).ToLowerInvariant(); }
    private static void Require(bool ok, string label) { ++checks; if (!ok) throw new InvalidDataException(label); }
}
