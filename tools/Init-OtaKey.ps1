# Requires PowerShell 7 on Windows. Private key stays in the current user's
# Windows software key store; it is never exported or saved in this repository.
$ErrorActionPreference = 'Stop'
$name = 'DeyeBotFirmwareSigning-v1'
$provider = [System.Security.Cryptography.CngProvider]::MicrosoftSoftwareKeyStorageProvider
if (-not [System.Security.Cryptography.CngKey]::Exists($name, $provider)) {
  $params = [System.Security.Cryptography.CngKeyCreationParameters]::new()
  $params.Provider = $provider
  $params.KeyUsage = [System.Security.Cryptography.CngKeyUsages]::Signing
  $params.ExportPolicy = [System.Security.Cryptography.CngExportPolicies]::None
  $params.Parameters.Add([System.Security.Cryptography.CngProperty]::new('Length', [BitConverter]::GetBytes([int]2048), [System.Security.Cryptography.CngPropertyOptions]::None))
  $key = [System.Security.Cryptography.CngKey]::Create([System.Security.Cryptography.CngAlgorithm]::Rsa, $name, $params)
} else { $key = [System.Security.Cryptography.CngKey]::Open($name, $provider) }
try {
  $rsa = [System.Security.Cryptography.RSACng]::new($key)
  try {
    if ($rsa.KeySize -ne 2048) { throw 'Unexpected key length' }
    $public = $rsa.ExportSubjectPublicKeyInfoPem()
    $out = Join-Path $PSScriptRoot '..\deye_ble_probe\signing_public_key.h'
    $content = "#pragma once`nstatic const char OTA_PUBLIC_KEY[] = R`"PEM(`n$public`n)PEM`";`n"
    [System.IO.File]::WriteAllText([System.IO.Path]::GetFullPath($out), $content, [System.Text.UTF8Encoding]::new($false))
    Write-Host 'Public OTA key generated; private key is non-exportable in Windows key store.'
  } finally { $rsa.Dispose() }
} finally { $key.Dispose() }
