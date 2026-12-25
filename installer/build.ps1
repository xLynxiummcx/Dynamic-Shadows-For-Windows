param(
    [Parameter(Mandatory)][string]$Loader,
    [string]$Bin = 'out\Release'
)
$ErrorActionPreference = 'Stop'
if ((Get-FileHash -LiteralPath $Loader).Hash -ne 'CA9F32023085608046DA0105F071DE56AAA77B7EE1782551BC370200C289C2F0') {
    throw 'Unexpected loader. Review the loader and update its pinned SHA-256 before building.'
}
$csc = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
$resources = @("/resource:$Loader,WINHTTP.dll", "/resource:$Bin\DynamicShadows.dll,DynamicShadows.dll")
New-Item -ItemType Directory -Force release,out | Out-Null
$exe = 'release\DynamicShadows-2.12.0-preview-Setup.exe'
& $csc /nologo /target:winexe /platform:x64 /optimize+ "/out:$exe" @resources "$PSScriptRoot\Setup.cs"
if ($LASTEXITCODE) {throw 'Installer build failed'}
& $csc /nologo /platform:x64 /out:out\InstallerTest.exe "$PSScriptRoot\Test.cs"
if ($LASTEXITCODE) {throw 'Test build failed'}
& .\out\InstallerTest.exe $exe $Loader "$Bin\DynamicShadows.dll"
if ($LASTEXITCODE) {throw 'Installer checks failed'}
$hash = (Get-FileHash $exe).Hash.ToLowerInvariant()
"$hash  $(Split-Path $exe -Leaf)" | Set-Content "$exe.sha256" -Encoding ascii
Get-Item $exe | Select-Object FullName,Length
