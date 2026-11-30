#Requires -Version 7.0
<#
.SYNOPSIS
Installs the private game server connection keys of network-keys.json into the Data folder of a MuMain client.

.DESCRIPTION
Reads network-keys.json from the secrets folder, checks it against the rules of network-keys.schema.json (format 1,
four uint32 values per key array, 32 bytes of xor32) and writes the client data files that secrets-layout.json
"clientDataFiles" describes into -DataDir:

  Enc1.dat   client->server encryption keys (clientToServer modulus, encrypt, xor)
  Dec2.dat   server->client decryption keys (serverToClient modulus, decrypt, xor)
  Xor32.dat  the 32 bytes of xor32

Enc1.dat and Dec2.dat use the SimpleModulusKeySerializer format: bytes 0x12 0x11, the uint32 LE length 0x30, then the
twelve values as uint32 LE, each XORed with the serializer table value of its index within its group of four.

A modulus value of 0 is refused. Each file is written to a temporary file in -DataDir and then moved over the target,
so an interrupted run leaves either the old file or the new one, never a truncated one.

A file whose bytes already match is left alone, so a second run with the same keys changes nothing. Key values are
never printed.

What it changes and how to undo it: before a file is replaced or created, the script copies the files it replaces to
<SecretsDir>\backups\Install-ClientNetworkKeys-<yyyyMMdd-HHmmss>\ (with -2, -3, ... added when a run in the same
second already made that folder), lists the files it creates there in created-files.txt, and prints that folder. To
undo, copy the backed-up files back into -DataDir and delete the files listed in created-files.txt from -DataDir (a
client without Xor32.dat, Enc1.dat or Dec2.dat uses the default key of that part).

.PARAMETER SecretsDir
The production secrets folder that holds network-keys.json. Defaults to the environment variable OPENMU_SECRETS_DIR.

.PARAMETER DataDir
The Data folder of the installed client (next to the client library).

.PARAMETER DryRun
Writes nothing; prints every planned action as a line starting with WOULD:.

.EXAMPLE
pwsh -File Install-ClientNetworkKeys.ps1 -DataDir 'C:\Games\MU\Data' -DryRun
#>
[CmdletBinding()]
param(
    [string] $SecretsDir = $env:OPENMU_SECRETS_DIR,

    [Parameter(Mandatory = $true)]
    [string] $DataDir,

    [switch] $DryRun
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$ScriptName = 'Install-ClientNetworkKeys'
$KeysFileName = 'network-keys.json'
# 0x3F08A79B, 0xE25CC287, 0x93D27AB9, 0x20DEA7BF; written in decimal because PowerShell reads a hex literal with the
# top bit set as a negative Int32.
$SerializerXorTable = [long[]]@(1057531803, 3797729927, 2480044729, 551462847)
$KeyFileHeader = [byte[]]@(0x12, 0x11)
$SerializerKeyLength = 0x30
$UInt32Max = [long]4294967295

function Get-JsonProperty {
    param([object] $Object, [string] $Name, [string] $Where)
    $property = $Object.PSObject.Properties[$Name]
    if ($null -eq $property) {
        throw "$KeysFileName is missing '$Where$Name'"
    }

    return , $property.Value
}

function Assert-OnlyProperties {
    param([object] $Object, [string[]] $Allowed, [string] $Where)
    if ($Object -isnot [System.Management.Automation.PSCustomObject]) {
        throw "$KeysFileName '$Where' must be an object"
    }

    foreach ($name in $Object.PSObject.Properties.Name) {
        if ($Allowed -notcontains $name) {
            throw "$KeysFileName has the unknown property '$Where$name'"
        }
    }
}

function ConvertTo-CheckedInteger {
    param([object] $Value, [string] $Field, [long] $Maximum)
    $rule = "$KeysFileName '$Field' must hold integers from 0 to $Maximum"
    $isNumber = $Value -is [int] -or $Value -is [long] -or $Value -is [decimal] -or $Value -is [double] -or
        $Value -is [System.Numerics.BigInteger]
    if (-not $isNumber) {
        throw $rule
    }

    try {
        $number = [decimal]$Value
    }
    catch {
        throw $rule
    }

    if ($number -ne [decimal]::Truncate($number) -or $number -lt 0 -or $number -gt $Maximum) {
        throw $rule
    }

    return [long]$number
}

function Get-IntegerArray {
    param([object] $Value, [string] $Field, [int] $Count, [long] $Maximum)
    if ($Value -isnot [System.Array] -or $Value.Length -ne $Count) {
        throw "$KeysFileName '$Field' must be an array of $Count integers"
    }

    $result = [long[]]::new($Count)
    for ($i = 0; $i -lt $Count; $i++) {
        $result[$i] = ConvertTo-CheckedInteger -Value $Value[$i] -Field $Field -Maximum $Maximum
    }

    return , $result
}

function Read-KeyMaterial {
    param([object] $Root, [string] $Direction)
    $material = Get-JsonProperty -Object $Root -Name $Direction -Where ''
    Assert-OnlyProperties -Object $material -Allowed @('modulus', 'encrypt', 'decrypt', 'xor') -Where "$Direction."
    $result = @{}
    foreach ($name in 'modulus', 'encrypt', 'decrypt', 'xor') {
        $value = Get-JsonProperty -Object $material -Name $name -Where "$Direction."
        $result[$name] = Get-IntegerArray -Value $value -Field "$Direction.$name" -Count 4 -Maximum $UInt32Max
    }

    # The modulus is a divisor of the simple modulus algorithm; a zero would make every packet fail to encrypt.
    if ($result['modulus'] -contains 0) {
        throw "$KeysFileName '$Direction.modulus' must not contain 0"
    }

    return $result
}

function Read-NetworkKeys {
    param([string] $Path)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "$KeysFileName not found in the secrets folder"
    }

    try {
        $root = [System.IO.File]::ReadAllText($Path, [System.Text.Encoding]::UTF8) | ConvertFrom-Json
    }
    catch {
        # The parser's message quotes the text around the error, which may be key values.
        throw "$KeysFileName is not valid JSON"
    }

    Assert-OnlyProperties -Object $root -Allowed @('format', 'clientVersion', 'clientToServer', 'serverToClient', 'xor32') -Where ''
    $format = Get-JsonProperty -Object $root -Name 'format' -Where ''
    if (-not ($format -is [int] -or $format -is [long]) -or $format -ne 1) {
        throw "$KeysFileName 'format' must be 1"
    }

    $clientVersion = Get-JsonProperty -Object $root -Name 'clientVersion' -Where ''
    if ($clientVersion -isnot [string]) {
        throw "$KeysFileName 'clientVersion' must be a string"
    }

    $xor32 = Get-IntegerArray -Value (Get-JsonProperty -Object $root -Name 'xor32' -Where '') -Field 'xor32' -Count 32 -Maximum 255
    return @{
        ClientToServer = Read-KeyMaterial -Root $root -Direction 'clientToServer'
        ServerToClient = Read-KeyMaterial -Root $root -Direction 'serverToClient'
        Xor32 = $xor32
    }
}

function Add-UInt32LittleEndian {
    param([System.Collections.Generic.List[byte]] $Bytes, [long] $Value)
    for ($shift = 0; $shift -lt 32; $shift += 8) {
        $Bytes.Add([byte](($Value -shr $shift) -band 0xFF))
    }
}

function ConvertTo-KeyFileBytes {
    param([long[]] $Modulus, [long[]] $Key, [long[]] $Xor)
    $bytes = [System.Collections.Generic.List[byte]]::new()
    $bytes.AddRange($KeyFileHeader)
    Add-UInt32LittleEndian -Bytes $bytes -Value $SerializerKeyLength
    foreach ($group in @(, $Modulus) + @(, $Key) + @(, $Xor)) {
        for ($i = 0; $i -lt 4; $i++) {
            Add-UInt32LittleEndian -Bytes $bytes -Value ($group[$i] -bxor $SerializerXorTable[$i])
        }
    }

    return , $bytes.ToArray()
}

function Test-SameBytes {
    param([string] $Path, [byte[]] $Expected)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        return $false
    }

    $actual = [System.IO.File]::ReadAllBytes($Path)
    if ($actual.Length -ne $Expected.Length) {
        return $false
    }

    for ($i = 0; $i -lt $actual.Length; $i++) {
        if ($actual[$i] -ne $Expected[$i]) {
            return $false
        }
    }

    return $true
}

function Write-FileAtomically {
    param([string] $Path, [byte[]] $Bytes)
    # Written beside the target and moved over it, so an interrupted run leaves either the old file or the new one,
    # never a truncated one.
    $folder = [System.IO.Path]::GetDirectoryName([System.IO.Path]::GetFullPath($Path))
    $temp = Join-Path $folder ('.{0}.{1}.tmp' -f [System.IO.Path]::GetFileName($Path), [guid]::NewGuid().ToString('N'))
    try {
        $stream = [System.IO.FileStream]::new($temp, [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::Write)
        try {
            $stream.Write($Bytes, 0, $Bytes.Length)
            $stream.Flush($true)
        }
        finally {
            $stream.Dispose()
        }

        if (Test-Path -LiteralPath $Path -PathType Leaf) {
            # [NullString]::Value, because PowerShell passes $null to a string parameter as an empty string.
            [System.IO.File]::Replace($temp, $Path, [NullString]::Value)
        }
        else {
            [System.IO.File]::Move($temp, $Path)
        }
    }
    finally {
        if (Test-Path -LiteralPath $temp -PathType Leaf) {
            Remove-Item -LiteralPath $temp -Force
        }
    }
}

function Set-CurrentUserOnlyAcl {
    param([string] $Path)
    if (-not $IsWindowsHost) {
        return
    }

    # A fresh security object written with SetAccessControl changes only the access rules. Set-Acl writes the owner
    # and the audit rules too, which needs SeSecurityPrivilege on some volumes.
    $user = [System.Security.Principal.WindowsIdentity]::GetCurrent().User
    if (Test-Path -LiteralPath $Path -PathType Container) {
        $info = [System.IO.DirectoryInfo]::new($Path)
        $acl = [System.Security.AccessControl.DirectorySecurity]::new()
        $rule = [System.Security.AccessControl.FileSystemAccessRule]::new($user, 'FullControl', 'ContainerInherit, ObjectInherit', 'None', 'Allow')
    }
    else {
        $info = [System.IO.FileInfo]::new($Path)
        $acl = [System.Security.AccessControl.FileSecurity]::new()
        $rule = [System.Security.AccessControl.FileSystemAccessRule]::new($user, 'FullControl', 'Allow')
    }

    $acl.SetAccessRuleProtection($true, $false)
    $acl.AddAccessRule($rule)
    if ($null -ne $info.PSObject.Methods['SetAccessControl']) {
        # .NET Framework (Windows PowerShell 5.1)
        $info.SetAccessControl($acl)
    }
    else {
        # .NET (PowerShell 7), where SetAccessControl is an extension method
        [System.IO.FileSystemAclExtensions]::SetAccessControl($info, $acl)
    }
}

function New-BackupFolder {
    param([string] $SecretsFolder)
    $backups = Join-Path $SecretsFolder 'backups'
    if (-not (Test-Path -LiteralPath $backups -PathType Container)) {
        [void](New-Item -ItemType Directory -Path $backups)
        Set-CurrentUserOnlyAcl -Path $backups
    }

    # Two runs within one second get the same timestamp; the later one adds -2, -3, ... to the name.
    $baseName = '{0}-{1}' -f $ScriptName, (Get-Date -Format 'yyyyMMdd-HHmmss')
    $suffix = 1
    while ($true) {
        $name = if ($suffix -eq 1) { $baseName } else { '{0}-{1}' -f $baseName, $suffix }
        $folder = Join-Path $backups $name
        try {
            [void](New-Item -ItemType Directory -Path $folder -ErrorAction Stop)
            break
        }
        catch {
            if (-not (Test-Path -LiteralPath $folder) -or $suffix -ge 100) {
                throw
            }

            $suffix++
        }
    }

    Set-CurrentUserOnlyAcl -Path $folder
    return $folder
}

$IsWindowsHost = [System.Environment]::OSVersion.Platform -eq [System.PlatformID]::Win32NT

try {
    if ([string]::IsNullOrWhiteSpace($SecretsDir)) {
        throw 'No secrets folder: pass -SecretsDir or set OPENMU_SECRETS_DIR'
    }

    if (-not (Test-Path -LiteralPath $SecretsDir -PathType Container)) {
        throw "The secrets folder $SecretsDir does not exist"
    }

    if (-not (Test-Path -LiteralPath $DataDir -PathType Container)) {
        throw "The client Data folder $DataDir does not exist"
    }

    $keys = Read-NetworkKeys -Path (Join-Path $SecretsDir $KeysFileName)
    $c2s = $keys.ClientToServer
    $s2c = $keys.ServerToClient
    $planned = [ordered]@{
        'Enc1.dat' = ConvertTo-KeyFileBytes -Modulus $c2s.modulus -Key $c2s.encrypt -Xor $c2s.xor
        'Dec2.dat' = ConvertTo-KeyFileBytes -Modulus $s2c.modulus -Key $s2c.decrypt -Xor $s2c.xor
        'Xor32.dat' = [byte[]]$keys.Xor32
    }

    $backupFolder = $null
    foreach ($name in $planned.Keys) {
        $target = Join-Path $DataDir $name
        $bytes = $planned[$name]
        if (Test-SameBytes -Path $target -Expected $bytes) {
            Write-Output "OK: $target is up to date"
            continue
        }

        $exists = Test-Path -LiteralPath $target -PathType Leaf
        if ($DryRun) {
            if ($exists) {
                Write-Output "WOULD: back up $target to <SecretsDir>\backups\$ScriptName-<yyyyMMdd-HHmmss>\$name"
                Write-Output "WOULD: replace $target ($($bytes.Length) bytes)"
            }
            else {
                Write-Output "WOULD: record $name in <SecretsDir>\backups\$ScriptName-<yyyyMMdd-HHmmss>\created-files.txt"
                Write-Output "WOULD: create $target ($($bytes.Length) bytes)"
            }

            continue
        }

        if ($null -eq $backupFolder) {
            $backupFolder = New-BackupFolder -SecretsFolder $SecretsDir
            Write-Output "CHANGED: backup folder $backupFolder"
        }

        $backupFile = Join-Path $backupFolder $name
        if ($exists) {
            Copy-Item -LiteralPath $target -Destination $backupFile
            Set-CurrentUserOnlyAcl -Path $backupFile
        }
        else {
            $createdList = Join-Path $backupFolder 'created-files.txt'
            [System.IO.File]::AppendAllText($createdList, "$name`r`n", [System.Text.UTF8Encoding]::new($false))
            Set-CurrentUserOnlyAcl -Path $createdList
        }

        Write-FileAtomically -Path $target -Bytes $bytes
        if ($exists) {
            Write-Output "CHANGED: replaced $target"
        }
        else {
            Write-Output "CHANGED: created $target"
        }
    }

    exit 0
}
catch {
    Write-Output "ERROR: $($_.Exception.Message)"
    exit 1
}
