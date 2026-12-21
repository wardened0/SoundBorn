# Reserve a separate QA application ID, folder and shortcuts. Never touch the installed player.
$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
$version = [regex]::Match((Get-Content CMakeLists.txt -Raw),'project\(SoundBorn VERSION ([\d.]+)').Groups[1].Value
$target = Join-Path $PWD 'work\Тест установки\SoundBorn QA 220'
$exe = Join-Path $target 'SoundBorn.exe'
$desktop = Join-Path ([Environment]::GetFolderPath('Desktop')) 'SoundBorn QA 220.lnk'
$menu = Join-Path ([Environment]::GetFolderPath('Programs')) 'SoundBorn QA 220\SoundBorn.lnk'
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{016DBA92-5B0E-4EF9-972B-22BC063A933D}_is1'
foreach($p in @($desktop,$menu,$target,$key)) {
    if(Test-Path -LiteralPath $p){throw "Existing item, test cancelled: $p"}
}
$common = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-'
$testDir = Join-Path $PWD 'work\qa-setup'
function Invoke-SetupCheck([string]$Release,[string]$Options) {
    $package=Join-Path $testDir "SoundBorn-Setup-$Release-x64.exe"
    $expected=(Get-Content ([IO.Path]::ChangeExtension($package,'sha256')) -First 1).Split(' ')[0]
    if ((Get-FileHash $package).Hash -ne $expected) { throw 'QA installer hash mismatch' }
    $process=Start-Process -FilePath $package -ArgumentList "$common $Options /LOG=""$testDir\install-$Release.log""" -WindowStyle Hidden -Wait -PassThru
    if($process.ExitCode) { throw "Install exit $($process.ExitCode)" }
    if ((Get-ItemProperty $key).DisplayVersion -ne $Release) { throw 'Wrong registered version' }
    python -X utf8 installer/compare.py $target $Release
    if ($LASTEXITCODE) {throw 'Payload mismatch'}
    $shell=New-Object -ComObject WScript.Shell
    foreach($link in @($desktop,$menu)) {
        if (!(Test-Path -LiteralPath $link) -or $shell.CreateShortcut($link).TargetPath -ne $exe) {throw "Incorrect shortcut: $link"}
    }
}
foreach($v in @('2.1.1',$version)){
    if (!(Test-Path -LiteralPath "$testDir\SoundBorn-Setup-$v-x64.exe")) {
        & ./installer/build.ps1 -QA -Previous:($v -eq '2.1.1')
    }
}
try {
    Invoke-SetupCheck '2.1.1' "/DIR=""$target"" /TASKS=desktopicon"
    $old=(Get-FileHash $exe).Hash
    $obsolete=Join-Path $target 'Recognizer\obsolete-test.txt'
    Set-Content -LiteralPath $obsolete -Value 'obsolete'
    $oldHelper=(Get-FileHash "$target\Recognizer\Recognizer.exe").Hash
    foreach($failure in @('cancel','copy')) {
        $package=Join-Path $testDir "SoundBorn-Setup-$version-x64.exe"
        $expected=(Get-Content ([IO.Path]::ChangeExtension($package,'sha256')) -First 1).Split(' ')[0]
        if ((Get-FileHash $package).Hash -ne $expected) { throw 'QA installer hash mismatch' }
        $process=Start-Process -FilePath $package -ArgumentList "$common /QAFailure=$failure /LOG=""$testDir\$failure.log""" -WindowStyle Hidden -Wait -PassThru
        if (!$process.ExitCode -or !(Test-Path $obsolete) -or (Get-FileHash "$target\Recognizer\Recognizer.exe").Hash -ne $oldHelper -or
            (Get-FileHash $exe).Hash -ne $old -or (Test-Path "$target\Recognizer.rollback")) { throw "Rollback failed: $failure" }
        "Rollback OK: $failure ($($process.ExitCode))"
    }
    Invoke-SetupCheck $version ''
    if((Get-FileHash $exe).Hash -eq $old -or (Test-Path -LiteralPath $obsolete)){throw 'Stale installation'}
    Add-Type -AssemblyName System.Drawing
    $icon=[Drawing.Icon]::ExtractAssociatedIcon($exe)
    if (!$icon) {throw 'Missing Windows icon'}
    $icon.ToBitmap().Save("$testDir\installed-icon.png",[Drawing.Imaging.ImageFormat]::Png)
    $icon.Dispose()
    'Upgrade 2.1.1, previous directory, shortcuts, registry, icon and Recognizer cleanup OK'
} finally {
    $uninstaller=Join-Path $target 'unins000.exe'
    if ((Test-Path -LiteralPath $uninstaller) -and (Test-Path -LiteralPath $key)) {
        $uninstall=Start-Process -FilePath $uninstaller -ArgumentList "$common /LOG=""$testDir\uninstall-test.log""" -WindowStyle Hidden -Wait -PassThru
        if ($uninstall.ExitCode) {throw "Uninstall exit $($uninstall.ExitCode)"}
    }
}
foreach($p in @($desktop,$menu,$exe,$key)) {
    if(Test-Path -LiteralPath $p){throw "Item left after uninstall: $p"}
}
'Uninstall OK'
