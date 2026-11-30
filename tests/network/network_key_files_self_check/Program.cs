using System.Buffers;
using System.Diagnostics;
using System.IO.Pipelines;
using System.Reflection;
using System.Text;
using System.Text.Json;
using MUnique.Client.Library;
using MUnique.OpenMU.Network.SimpleModulus;
using MUnique.OpenMU.Network.Xor;

// NetworkKeyFiles, the client's game server keys from Data/Enc1.dat, Dec2.dat and Xor32.dat, and
// tools/production/Install-ClientNetworkKeys.ps1, which writes them from network-keys.json.
internal static class Program
{
    private static readonly TimeSpan Wait = TimeSpan.FromSeconds(5);

    // A valid key set that differs from the defaults: the default pairs with their directions swapped.
    private static readonly uint[] C2SModulus = { 73326, 109989, 98843, 171058 };
    private static readonly uint[] C2SEncrypt = { 13169, 19036, 35482, 29587 };
    private static readonly uint[] C2SDecrypt = { 18035, 30340, 24701, 11141 };
    private static readonly uint[] C2SXor = { 62004, 64409, 35374, 64599 };
    private static readonly uint[] S2CModulus = { 128079, 164742, 70235, 106898 };
    private static readonly uint[] S2CEncrypt = { 23489, 11911, 19816, 13647 };
    private static readonly uint[] S2CDecrypt = { 31544, 2047, 57011, 10183 };
    private static readonly uint[] S2CXor = { 48413, 46165, 15171, 37433 };
    private static readonly byte[] Xor32 = Enumerable.Range(0, 32).Select(i => (byte)((i * 37) + 11)).ToArray();

    private static readonly string RepositoryRoot = typeof(Program).Assembly.GetCustomAttributes<AssemblyMetadataAttribute>()
        .Single(a => a.Key == "RepositoryRoot").Value!;

    private static readonly string Script = Path.Combine(RepositoryRoot, "tools", "production", "Install-ClientNetworkKeys.ps1");

    private static async Task<int> Main()
    {
        var root = Directory.CreateDirectory(Path.Combine(Path.GetTempPath(), "mu-network-keys-" + Guid.NewGuid().ToString("N"))).FullName;
        try
        {
            MissingFilesMeanDefaults(root);
            RepositoryFilesAreTheDefaults();
            CurrentLoadsOnceWithDefaultsBesideThisProgram();
            ScriptParses();
            var (secrets, data) = InstallFromSampleKeys(root);
            await RoundTripsWithServerHalvesFromTheJson(data);
            MalformedFilesFailNamingTheFile(root, data);
            NoSecretInFixtureOutput(secrets);
            Console.WriteLine("network key files: all checks passed");
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine(ex.Message);
            return 1;
        }
        finally
        {
            Directory.Delete(root, true);
        }
    }

    private static void MissingFilesMeanDefaults(string root)
    {
        var empty = Directory.CreateDirectory(Path.Combine(root, "empty")).FullName;
        var keys = NetworkKeyFiles.Load(empty);
        Expect(ReferenceEquals(keys.Encryption, PipelinedSimpleModulusEncryptor.DefaultClientKey), "without Enc1.dat the default client encryption key is used");
        Expect(ReferenceEquals(keys.Decryption, PipelinedSimpleModulusDecryptor.DefaultClientKey), "without Dec2.dat the default client decryption key is used");
        Expect(ReferenceEquals(keys.Xor32, DefaultKeys.Xor32Key), "without Xor32.dat the default xor32 key is used");
    }

    // The repository ships Enc1.dat and Dec2.dat with the package defaults (in the original game's layout, which
    // declares the file size as key length) and no Xor32.dat.
    private static void RepositoryFilesAreTheDefaults()
    {
        var repositoryData = Path.Combine(RepositoryRoot, "src", "bin", "Data");
        Expect(File.Exists(Path.Combine(repositoryData, NetworkKeyFiles.EncryptionFileName)), "the repository has Data/Enc1.dat");
        Expect(!File.Exists(Path.Combine(repositoryData, NetworkKeyFiles.Xor32FileName)), "the repository has no Data/Xor32.dat");
        var keys = NetworkKeyFiles.Load(repositoryData);
        Expect(keys.Encryption.GetEncryptionKeys().SequenceEqual(PipelinedSimpleModulusEncryptor.DefaultClientKey.GetEncryptionKeys()), "the repository's Enc1.dat holds the default encryption key");
        Expect(keys.Decryption.GetDecryptionKeys().SequenceEqual(PipelinedSimpleModulusDecryptor.DefaultClientKey.GetDecryptionKeys()), "the repository's Dec2.dat holds the default decryption key");
        Expect(keys.Xor32.SequenceEqual(DefaultKeys.Xor32Key), "the repository's client uses the default xor32 key");
    }

    private static void CurrentLoadsOnceWithDefaultsBesideThisProgram()
    {
        var loaded = new NetworkKeyFiles.Keys[8];
        Parallel.For(0, loaded.Length, i => loaded[i] = NetworkKeyFiles.Current);
        Expect(loaded.All(k => ReferenceEquals(k, loaded[0])), "every thread gets the same keys");
        Expect(ReferenceEquals(loaded[0].Encryption, PipelinedSimpleModulusEncryptor.DefaultClientKey), "no Data folder beside the program means the defaults");
    }

    private static void ScriptParses()
    {
        var command = "$t = $null; $e = $null; [void][System.Management.Automation.Language.Parser]::ParseFile('" + Script.Replace("'", "''") +
            "', [ref]$t, [ref]$e); if ($e) { $e | ForEach-Object { $_.Message }; exit 1 }; exit 0";
        var (exit, output) = RunPowerShell(new[] { "-Command", command });
        Expect(exit == 0, $"the install script parses without errors: {output}");
    }

    private static (string Secrets, string Data) InstallFromSampleKeys(string root)
    {
        var secrets = Directory.CreateDirectory(Path.Combine(root, "secrets")).FullName;
        var data = Directory.CreateDirectory(Path.Combine(root, "Data")).FullName;
        var repositoryData = Path.Combine(RepositoryRoot, "src", "bin", "Data");
        foreach (var name in new[] { NetworkKeyFiles.EncryptionFileName, NetworkKeyFiles.DecryptionFileName })
        {
            File.Copy(Path.Combine(repositoryData, name), Path.Combine(data, name));
        }

        WriteSampleKeys(secrets);
        var before = Snapshot(root);

        var dry = RunScript(secrets, data, dryRun: true);
        Expect(dry.Exit == 0, $"a dry run exits 0: {dry.Output}");
        Expect(Lines(dry.Output).Any(l => l.StartsWith("WOULD:", StringComparison.Ordinal)), "a dry run prints WOULD: lines");
        Expect(Lines(dry.Output).All(l => l.StartsWith("WOULD:", StringComparison.Ordinal) || l.StartsWith("OK:", StringComparison.Ordinal)), $"a dry run prints only WOULD: and OK: lines: {dry.Output}");
        Expect(Snapshot(root) == before, "a dry run writes nothing");

        var first = RunScript(secrets, data, dryRun: false);
        Expect(first.Exit == 0, $"the install exits 0: {first.Output}");
        Expect(Lines(first.Output).Count(l => l.StartsWith("CHANGED: replaced", StringComparison.Ordinal)) == 2, $"the install replaces Enc1.dat and Dec2.dat: {first.Output}");
        Expect(Lines(first.Output).Count(l => l.StartsWith("CHANGED: created", StringComparison.Ordinal)) == 1, $"the install creates Xor32.dat: {first.Output}");
        var backups = Directory.GetDirectories(Path.Combine(secrets, "backups"));
        Expect(backups.Length == 1 && Path.GetFileName(backups[0]).StartsWith("Install-ClientNetworkKeys-", StringComparison.Ordinal), "the install makes one backup folder");
        Expect(first.Output.Contains(backups[0], StringComparison.Ordinal), "the install prints its backup folder");
        foreach (var name in new[] { NetworkKeyFiles.EncryptionFileName, NetworkKeyFiles.DecryptionFileName })
        {
            Expect(File.ReadAllBytes(Path.Combine(backups[0], name)).SequenceEqual(File.ReadAllBytes(Path.Combine(repositoryData, name))), $"the backup holds the replaced {name}");
        }

        Expect(File.ReadAllText(Path.Combine(backups[0], "created-files.txt")).Trim() == NetworkKeyFiles.Xor32FileName, "the backup lists the created Xor32.dat");
        Expect(File.ReadAllBytes(Path.Combine(data, NetworkKeyFiles.Xor32FileName)).SequenceEqual(Xor32), "Xor32.dat holds xor32");
        Expect(File.ReadAllBytes(Path.Combine(data, NetworkKeyFiles.EncryptionFileName)).Length == 54, "Enc1.dat is 54 bytes");

        var installed = Snapshot(root);
        var second = RunScript(secrets, data, dryRun: false);
        Expect(second.Exit == 0, $"a second install exits 0: {second.Output}");
        Expect(Lines(second.Output).Count == 3 && Lines(second.Output).All(l => l.StartsWith("OK:", StringComparison.Ordinal)), $"a second install with the same keys prints only OK: lines: {second.Output}");
        Expect(Snapshot(root) == installed, "a second install with the same keys changes nothing");

        foreach (var output in new[] { dry.Output, first.Output, second.Output })
        {
            // The paths and the backup folder's time stamp are no key values, but may contain their digits.
            var text = System.Text.RegularExpressions.Regex.Replace(output.Replace(root, "<root>", StringComparison.Ordinal), @"\d{8}-\d{6}", "<time>");
            ExpectNoKeyValue(text, "the install script's output");
        }

        return (secrets, data);
    }

    private static async Task RoundTripsWithServerHalvesFromTheJson(string data)
    {
        var client = NetworkKeyFiles.Load(data);
        Expect(client.Encryption.GetEncryptionKeys().SequenceEqual(C2SModulus.Concat(C2SEncrypt).Concat(C2SXor)), "Enc1.dat loads as clientToServer modulus, encrypt, xor");
        Expect(client.Decryption.GetDecryptionKeys().SequenceEqual(S2CModulus.Concat(S2CDecrypt).Concat(S2CXor)), "Dec2.dat loads as serverToClient modulus, decrypt, xor");
        Expect(client.Xor32.SequenceEqual(Xor32), "Xor32.dat loads as xor32");

        var serverDecryption = SimpleModulusKeys.CreateDecryptionKeys(C2SModulus.Concat(C2SDecrypt).Concat(C2SXor).ToArray());
        var serverEncryption = SimpleModulusKeys.CreateEncryptionKeys(S2CModulus.Concat(S2CEncrypt).Concat(S2CXor).ToArray());
        var packet = new byte[] { 0xC3, 12, 0xF1, 0x01, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80 };

        // Client to server: what the game sends (encrypt + xor32) is what the server reads back.
        var toServer = new Pipe();
        var clientEncryptor = new PipelinedXor32Encryptor(new PipelinedSimpleModulusEncryptor(toServer.Writer, client.Encryption).Writer, client.Xor32);
        var serverDecryptor = new PipelinedXor32Decryptor(new PipelinedSimpleModulusDecryptor(toServer.Reader, serverDecryption).Reader, Xor32);
        await clientEncryptor.Writer.WriteAsync(packet);
        var atServer = await ReadPacketAsync(serverDecryptor.Reader);
        Expect(atServer.AsSpan(1).SequenceEqual(packet.AsSpan(1)), $"a client packet decrypts on the server ({Convert.ToHexString(atServer)})");

        // Server to client.
        var toClient = new Pipe();
        var serverEncryptor = new PipelinedSimpleModulusEncryptor(toClient.Writer, serverEncryption);
        var clientDecryptor = new PipelinedSimpleModulusDecryptor(toClient.Reader, client.Decryption);
        await serverEncryptor.Writer.WriteAsync(packet);
        var atClient = await ReadPacketAsync(clientDecryptor.Reader);
        Expect(atClient.AsSpan(1).SequenceEqual(packet.AsSpan(1)), $"a server packet decrypts on the client ({Convert.ToHexString(atClient)})");
    }

    private static void MalformedFilesFailNamingTheFile(string root, string installed)
    {
        var cases = new (string File, Func<byte[], byte[]> Break, string Check)[]
        {
            (NetworkKeyFiles.EncryptionFileName, b => { b[0] = 0x13; return b; }, "header"),
            (NetworkKeyFiles.EncryptionFileName, b => { b[2] = 0x31; return b; }, "key length"),
            (NetworkKeyFiles.DecryptionFileName, b => b[..^1], "bytes long"),
            (NetworkKeyFiles.Xor32FileName, b => b[..31], "bytes long"),
            (NetworkKeyFiles.Xor32FileName, b => b.Concat(new byte[] { 0 }).ToArray(), "bytes long"),
        };

        var index = 0;
        foreach (var (file, breakIt, check) in cases)
        {
            var folder = Directory.CreateDirectory(Path.Combine(root, $"malformed{index++}")).FullName;
            foreach (var source in Directory.GetFiles(installed))
            {
                File.Copy(source, Path.Combine(folder, Path.GetFileName(source)));
            }

            var path = Path.Combine(folder, file);
            File.WriteAllBytes(path, breakIt(File.ReadAllBytes(path)));
            try
            {
                NetworkKeyFiles.Load(folder);
                throw new InvalidOperationException($"NetworkKeyFiles: expected that a malformed {file} ({check}) fails instead of falling back to a default");
            }
            catch (InvalidDataException ex)
            {
                Expect(ex.Message.Contains("Data/" + file, StringComparison.Ordinal), $"the failure names {file}: {ex.Message}");
                Expect(ex.Message.Contains(check, StringComparison.Ordinal), $"the failure names the check '{check}': {ex.Message}");
                ExpectNoKeyValue(ex.Message, "the failure");
            }
        }
    }

    private static void NoSecretInFixtureOutput(string secrets)
    {
        var broken = Path.Combine(secrets, "network-keys.json");
        var text = File.ReadAllText(broken).Replace("\"format\": 1", "\"format\": 2", StringComparison.Ordinal);
        File.WriteAllText(broken, text);
        var (exit, output) = RunScript(secrets, Path.Combine(secrets, "..", "Data"), dryRun: true);
        Expect(exit == 1 && Lines(output).Any(l => l.StartsWith("ERROR:", StringComparison.Ordinal) && l.Contains("format", StringComparison.Ordinal)), $"a wrong format fails with ERROR: ({output})");

        File.WriteAllText(broken, text.Replace("\"format\": 2", "\"format\": 1", StringComparison.Ordinal).Replace("[13169,", "[4294967296,", StringComparison.Ordinal));
        (exit, output) = RunScript(secrets, Path.Combine(secrets, "..", "Data"), dryRun: true);
        Expect(exit == 1 && output.Contains("clientToServer.encrypt", StringComparison.Ordinal) && !output.Contains("4294967296", StringComparison.Ordinal), $"an out of range value fails naming the field, not the value ({output})");

        File.WriteAllText(broken, "{ \"format\": 1, \"xor32\": [ 171, ");
        (exit, output) = RunScript(secrets, Path.Combine(secrets, "..", "Data"), dryRun: true);
        Expect(exit == 1 && !output.Contains("171", StringComparison.Ordinal), $"broken JSON fails without quoting it ({output})");
    }

    private static void WriteSampleKeys(string secrets)
    {
        var json = JsonSerializer.Serialize(
            new
            {
                format = 1,
                clientVersion = "106.3",
                clientToServer = new { modulus = C2SModulus, encrypt = C2SEncrypt, decrypt = C2SDecrypt, xor = C2SXor },
                serverToClient = new { modulus = S2CModulus, encrypt = S2CEncrypt, decrypt = S2CDecrypt, xor = S2CXor },
                xor32 = Xor32.Select(b => (int)b).ToArray(),
            },
            new JsonSerializerOptions { WriteIndented = false });
        File.WriteAllText(Path.Combine(secrets, "network-keys.json"), json.Replace("\"format\":1", "\"format\": 1", StringComparison.Ordinal), new UTF8Encoding(false));
    }

    private static void ExpectNoKeyValue(string text, string what)
    {
        var values = C2SModulus.Concat(C2SEncrypt).Concat(C2SDecrypt).Concat(C2SXor)
            .Concat(S2CModulus).Concat(S2CEncrypt).Concat(S2CDecrypt).Concat(S2CXor);
        foreach (var value in values)
        {
            Expect(!text.Contains(value.ToString(), StringComparison.Ordinal) && !text.Contains(value.ToString("X"), StringComparison.OrdinalIgnoreCase), $"{what} shows no key value");
        }

        Expect(!text.Contains(Convert.ToHexString(Xor32[..4]), StringComparison.OrdinalIgnoreCase), $"{what} shows no xor32 bytes");
    }

    private static async Task<byte[]> ReadPacketAsync(PipeReader reader)
    {
        while (true)
        {
            var result = await reader.ReadAsync().AsTask().WaitAsync(Wait);
            var buffer = result.Buffer;
            if (buffer.Length >= 2)
            {
                var header = buffer.Slice(0, Math.Min(buffer.Length, 3)).ToArray();
                var length = header[0] is 0xC1 or 0xC3 ? header[1] : header.Length >= 3 ? (header[1] << 8) | header[2] : int.MaxValue;
                if (buffer.Length >= length)
                {
                    var packet = buffer.Slice(0, length).ToArray();
                    reader.AdvanceTo(buffer.GetPosition(length));
                    return packet;
                }
            }

            Expect(!result.IsCompleted, "a whole packet arrives");
            reader.AdvanceTo(buffer.Start, buffer.End);
        }
    }

    private static (int Exit, string Output) RunScript(string secrets, string data, bool dryRun)
    {
        var arguments = new List<string> { "-NonInteractive", "-File", ScriptForThisHost(), "-SecretsDir", secrets, "-DataDir", data };
        if (dryRun)
        {
            arguments.Add("-DryRun");
        }

        return RunPowerShell(arguments);
    }

    /// <summary>
    /// The script itself under PowerShell 7. Where only Windows PowerShell is installed, a copy without the
    /// <c>#Requires -Version 7.0</c> line, so the check still runs the script's logic.
    /// </summary>
    private static string ScriptForThisHost()
    {
        if (PowerShell7() is not null)
        {
            return Script;
        }

        var copy = Path.Combine(Path.GetTempPath(), $"Install-ClientNetworkKeys-{Environment.ProcessId}.ps1");
        var lines = File.ReadAllLines(Script).Where(l => !l.StartsWith("#Requires", StringComparison.OrdinalIgnoreCase));
        File.WriteAllLines(copy, lines, new UTF8Encoding(true));
        AppDomain.CurrentDomain.ProcessExit += (_, _) => File.Delete(copy);
        return copy;
    }

    private static (int Exit, string Output) RunPowerShell(IEnumerable<string> arguments)
    {
        var start = new ProcessStartInfo(PowerShell7() ?? "powershell.exe")
        {
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            UseShellExecute = false,
        };
        start.ArgumentList.Add("-NoProfile");
        if (PowerShell7() is null)
        {
            start.ArgumentList.Add("-ExecutionPolicy");
            start.ArgumentList.Add("Bypass");
        }

        foreach (var argument in arguments)
        {
            start.ArgumentList.Add(argument);
        }

        using var process = Process.Start(start)!;
        var error = process.StandardError.ReadToEndAsync();
        var output = process.StandardOutput.ReadToEnd();
        process.WaitForExit();
        return (process.ExitCode, output + error.Result);
    }

    private static string? PowerShell7()
    {
        var names = OperatingSystem.IsWindows() ? new[] { "pwsh.exe" } : new[] { "pwsh" };
        return (Environment.GetEnvironmentVariable("PATH") ?? string.Empty)
            .Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries)
            .SelectMany(folder => names.Select(name => Path.Combine(folder, name)))
            .FirstOrDefault(File.Exists);
    }

    private static List<string> Lines(string output)
    {
        return output.Split('\n').Select(l => l.TrimEnd('\r')).Where(l => l.Length > 0).ToList();
    }

    private static string Snapshot(string root)
    {
        var builder = new StringBuilder();
        foreach (var path in Directory.GetFileSystemEntries(root, "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
        {
            builder.Append(path).Append(File.Exists(path) ? Convert.ToHexString(File.ReadAllBytes(path)) : "/").Append('\n');
        }

        return builder.ToString();
    }

    private static void Expect(bool condition, string what)
    {
        if (!condition)
        {
            throw new InvalidOperationException($"NetworkKeyFiles: expected that {what}");
        }
    }
}
