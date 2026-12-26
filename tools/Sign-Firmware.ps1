param([Parameter(Mandatory=$true)][string]$Firmware, [Parameter(Mandatory=$true)][string]$Output)
$ErrorActionPreference='Stop'
$f = (Resolve-Path -LiteralPath $Firmware).Path
$image = [System.IO.File]::ReadAllBytes($f)
if ($image.Length -le 0 -or $image.Length -gt 0x1e0000 -or $image[0] -ne 0xe9) { throw 'Not a fitting ESP32 application image' }
$key = [System.Security.Cryptography.CngKey]::Open('DeyeBotFirmwareSigning-v1', [System.Security.Cryptography.CngProvider]::MicrosoftSoftwareKeyStorageProvider)
try {
  $rsa = [System.Security.Cryptography.RSACng]::new($key)
  try {
    $sig = $rsa.SignData($image, [System.Security.Cryptography.HashAlgorithmName]::SHA256, [System.Security.Cryptography.RSASignaturePadding]::Pkcs1)
    if ($sig.Length -ne 256 -or -not $rsa.VerifyData($image,$sig,[System.Security.Cryptography.HashAlgorithmName]::SHA256,[System.Security.Cryptography.RSASignaturePadding]::Pkcs1)) { throw 'Signature self-check failed' }
    $target = [System.IO.Path]::GetFullPath($Output)
    if (Test-Path -LiteralPath $target) { throw 'Output already exists; use a new file name' }
    $stream = [System.IO.File]::Open($target,[System.IO.FileMode]::CreateNew)
    try {
      $magic = [System.Text.Encoding]::ASCII.GetBytes('DEYEOTA1')
      $length = [BitConverter]::GetBytes([uint32]$image.Length)
      $stream.Write($magic,0,8); $stream.Write($length,0,4); $stream.Write($sig,0,256); $stream.Write($image,0,$image.Length)
    } finally { $stream.Dispose() }
    Write-Host "Signed OTA package: $target"
  } finally { $rsa.Dispose() }
} finally { $key.Dispose() }
