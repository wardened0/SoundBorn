param([switch]$QA, [switch]$Previous)
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
$compiler = Join-Path $PWD 'work\inno\tools\ISCC.exe'
if (!(Test-Path -LiteralPath $compiler)) {
    $compiler = (Get-Command ISCC.exe -ErrorAction Stop).Source
}
$version = [regex]::Match((Get-Content CMakeLists.txt -Raw),'project\(SoundBorn VERSION ([\d.]+)').Groups[1].Value
if (!$version) {throw 'Missing CMake version'}
if ($Previous) {
    if (!$QA) {throw 'Previous build is for isolated QA only'}
    $version='2.1.1'
}
$zip = Resolve-Path "release\SoundBorn-$version-win-x64.zip"
$hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash
$expected = (Get-Content "release\SHA256SUMS-$version.txt" -First 1).Split(' ')[0]
if ($hash -ne $expected) {throw 'Unexpected portable archive checksum'}
$stage = Join-Path $PWD "work\payload-$version-$($hash.Substring(0,12))"
if (!(Test-Path -LiteralPath "$stage\SoundBorn\SoundBorn.exe")) {
    [System.IO.Compression.ZipFile]::ExtractToDirectory($zip.Path, $stage)
}
python -X utf8 installer/compare.py "$stage\SoundBorn" $version --exact
if($LASTEXITCODE) {throw 'Incomplete or modified staging directory'}
$helper=Join-Path $stage 'SoundBorn\Recognizer'
$files=Get-ChildItem -LiteralPath $helper -Recurse -File
if (!$files -or !(Test-Path -LiteralPath "$helper\Recognizer.exe")) { throw 'Missing Recognizer' }
$files | ForEach-Object {
    (Get-FileHash -LiteralPath $_.FullName).Hash+'  '+$_.FullName.Substring($helper.Length+1)
} | Set-Content -Encoding UTF8 "$stage\recognizer.sha256"
$options=@("/DMyVersion=$version","/DPayload=$stage")
$dest='release'
if ($QA) { $options+='/DQA'; $dest='work\qa-setup' }
& $compiler /Q @options 'installer\SoundBorn.iss'
if ($LASTEXITCODE -ne 0) {throw 'Compiler failed'}
$file = Get-Item -LiteralPath "$dest\SoundBorn-Setup-$version-x64.exe"
$sha = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
"$sha  $($file.Name)" | Set-Content -Encoding ascii "$dest\SoundBorn-Setup-$version-x64.sha256"
$file | Select-Object Name,Length
