// <copyright file="NetworkKeyFiles.cs" company="MUnique">
// Licensed under the MIT License. See LICENSE file in the project root for full license information.
// </copyright>

namespace MUnique.Client.Library;

using System;
using System.Buffers.Binary;
using System.IO;
using System.Threading;
using MUnique.OpenMU.Network.SimpleModulus;
using MUnique.OpenMU.Network.Xor;

/// <summary>
/// The game server connection keys of this client, read once per process from the <c>Data</c> folder next to the game
/// executable: <c>Enc1.dat</c> (client to server encryption), <c>Dec2.dat</c> (server to client decryption) and
/// <c>Xor32.dat</c> (32 raw bytes). A missing file means the default key of that part; a file that is present but
/// malformed fails every encrypted connect with a reason that names the file and the check, never a key.
/// </summary>
internal static class NetworkKeyFiles
{
    /// <summary>
    /// The file of the client to server encryption keys.
    /// </summary>
    internal const string EncryptionFileName = "Enc1.dat";

    /// <summary>
    /// The file of the server to client decryption keys.
    /// </summary>
    internal const string DecryptionFileName = "Dec2.dat";

    /// <summary>
    /// The file of the 32 byte XOR key applied to what the client sends.
    /// </summary>
    internal const string Xor32FileName = "Xor32.dat";

    /// <summary>
    /// The size of the 32 byte XOR key.
    /// </summary>
    internal const int Xor32KeySize = 32;

    private const string DataFolderName = "Data";

    /// <summary>
    /// The values of each key group: modulus, encrypt or decrypt, and xor have four each.
    /// </summary>
    private const int ValuesPerGroup = 4;

    private const int ValueCount = ValuesPerGroup * 3;

    /// <summary>
    /// The two header bytes and the declared key length (uint32, little endian).
    /// </summary>
    private const int HeaderSize = 2 + sizeof(uint);

    private const int KeyFileSize = HeaderSize + (ValueCount * sizeof(uint));

    /// <summary>
    /// The key length OpenMU's SimpleModulusKeySerializer writes: the size of the values.
    /// </summary>
    private const uint SerializerKeyLength = ValueCount * sizeof(uint);

    /// <summary>
    /// The key length the original game's files declare: the size of the whole file.
    /// </summary>
    private const uint OriginalKeyLength = KeyFileSize;

    private static readonly byte[] KeyFileHeader = { 0x12, 0x11 };

    /// <summary>
    /// What each value of a key file is XORed with, by its index within its group of four.
    /// </summary>
    private static readonly uint[] SerializerXorTable = { 0x3F08A79B, 0xE25CC287, 0x93D27AB9, 0x20DEA7BF };

    private static readonly Lazy<Keys> Loaded = new(() => Load(DataDirectory()), LazyThreadSafetyMode.ExecutionAndPublication);

    /// <summary>
    /// Gets the keys of this process, loading them on first use.
    /// </summary>
    /// <exception cref="InvalidDataException">A key file is present but malformed; every call throws it again.</exception>
    internal static Keys Current => Loaded.Value;

    /// <summary>
    /// Loads the keys from the specified data folder; a missing file gives the default key of that part.
    /// </summary>
    /// <param name="dataDirectory">The folder of the key files.</param>
    /// <returns>The keys.</returns>
    /// <exception cref="InvalidDataException">A key file is present but malformed.</exception>
    internal static Keys Load(string dataDirectory)
    {
        var encryption = ReadKeyFile(dataDirectory, EncryptionFileName);
        var decryption = ReadKeyFile(dataDirectory, DecryptionFileName);
        var xor32 = ReadXor32File(dataDirectory);
        return new Keys(
            encryption is null ? PipelinedSimpleModulusEncryptor.DefaultClientKey : SimpleModulusKeys.CreateEncryptionKeys(encryption),
            decryption is null ? PipelinedSimpleModulusDecryptor.DefaultClientKey : SimpleModulusKeys.CreateDecryptionKeys(decryption),
            xor32 ?? DefaultKeys.Xor32Key);
    }

    private static string DataDirectory()
    {
        var executableDirectory = Path.GetDirectoryName(Environment.ProcessPath) ?? AppContext.BaseDirectory;
        return Path.Combine(executableDirectory, DataFolderName);
    }

    /// <summary>
    /// Reads the 12 values of a key file: 4 modulus, 4 encrypt or decrypt, and 4 xor values.
    /// </summary>
    private static uint[]? ReadKeyFile(string dataDirectory, string fileName)
    {
        var bytes = ReadIfPresent(dataDirectory, fileName);
        if (bytes is null)
        {
            return null;
        }

        if (bytes.Length != KeyFileSize)
        {
            throw Malformed(fileName, $"is {bytes.Length} bytes long instead of {KeyFileSize}");
        }

        if (bytes[0] != KeyFileHeader[0] || bytes[1] != KeyFileHeader[1])
        {
            throw Malformed(fileName, "does not start with the key file header 0x12 0x11");
        }

        var declaredLength = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(KeyFileHeader.Length));
        if (declaredLength != SerializerKeyLength && declaredLength != OriginalKeyLength)
        {
            throw Malformed(fileName, $"declares a key length other than {SerializerKeyLength} or {OriginalKeyLength}");
        }

        var values = new uint[ValueCount];
        for (var i = 0; i < ValueCount; i++)
        {
            var stored = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(HeaderSize + (i * sizeof(uint))));
            values[i] = stored ^ SerializerXorTable[i % ValuesPerGroup];
        }

        return values;
    }

    private static byte[]? ReadXor32File(string dataDirectory)
    {
        var bytes = ReadIfPresent(dataDirectory, Xor32FileName);
        if (bytes is not null && bytes.Length != Xor32KeySize)
        {
            throw Malformed(Xor32FileName, $"is {bytes.Length} bytes long instead of {Xor32KeySize}");
        }

        return bytes;
    }

    private static byte[]? ReadIfPresent(string dataDirectory, string fileName)
    {
        var path = Path.Combine(dataDirectory, fileName);
        if (!File.Exists(path))
        {
            return null;
        }

        try
        {
            return File.ReadAllBytes(path);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw Malformed(fileName, $"could not be read ({ex.GetType().Name})");
        }
    }

    private static InvalidDataException Malformed(string fileName, string check)
    {
        return new InvalidDataException($"Network key file {DataFolderName}/{fileName} {check}; encrypted connections stay closed until it is fixed or removed.");
    }

    /// <summary>
    /// The keys of the client's side of an encrypted connection.
    /// </summary>
    /// <param name="Encryption">The client to server encryption keys (modulus, encrypt, xor).</param>
    /// <param name="Decryption">The server to client decryption keys (modulus, decrypt, xor).</param>
    /// <param name="Xor32">The 32 byte XOR key applied to what the client sends.</param>
    internal sealed record Keys(SimpleModulusKeys Encryption, SimpleModulusKeys Decryption, byte[] Xor32);
}
