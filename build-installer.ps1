param(
    [Parameter(Mandatory=$true)][string]$PackageDirectory,
    [string]$Version='',
    [string]$OutputDirectory='dist-installer',
    [string]$Compiler='',
    [string]$Toolchain='',
    [switch]$Fixture,
    [switch]$Plan,
    [switch]$PortableOnly
)
$ErrorActionPreference='Stop'
$taskRoot=$PSScriptRoot
function Resolve-InstallerPath([string]$Path){
    if([IO.Path]::IsPathRooted($Path)){return [IO.Path]::GetFullPath($Path)}
    return [IO.Path]::GetFullPath((Join-Path $taskRoot $Path))
}
$PackageDirectory=Resolve-InstallerPath $PackageDirectory
$OutputDirectory=Resolve-InstallerPath $OutputDirectory
if(-not $Version){$Version=(Get-Content -LiteralPath (Join-Path $PackageDirectory 'package-ready.json') -Raw -Encoding UTF8|ConvertFrom-Json).version}
if($Version -notmatch '^\d+(?:\.\d+){2,3}$'){throw 'Version requires three or four numeric components.'}
if($PortableOnly -and $Fixture){throw 'Portable previews require a fully checked runtime package.'}
if(!$PortableOnly -and !$Compiler){
    $taskFound=Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if($taskFound){$Compiler=$taskFound.Source}
    else{
        $taskCandidates=@((Join-Path $taskRoot 'tools/InnoSetup/ISCC.exe'))
        foreach($taskPrograms in @($env:ProgramFiles,${env:ProgramFiles(x86)})){
            if($taskPrograms){$taskCandidates+=Join-Path $taskPrograms 'Inno Setup 6/ISCC.exe';$taskCandidates+=Join-Path $taskPrograms 'Inno Setup 7/ISCC.exe'}
        }
        $Compiler=$taskCandidates|Where-Object {Test-Path -LiteralPath $_ -PathType Leaf}|Select-Object -First 1
    }
}
if (!$PortableOnly) { $Toolchain = & (Join-Path $PSScriptRoot 'build/Resolve-Toolchain.ps1') -Toolchain $Toolchain -Optional:$Plan }
if($Plan){[ordered]@{version=$Version;package=$PackageDirectory;compiler=$Compiler;toolchain=$Toolchain;output=$OutputDirectory;fixture=[bool]$Fixture;portableOnly=[bool]$PortableOnly;writesFiles=$false}|ConvertTo-Json;return}
if(!$PortableOnly){
    if(!$Compiler -or !(Test-Path -LiteralPath $Compiler -PathType Leaf)){throw 'Inno Setup compiler not found. Pass -Compiler <ISCC.exe>.'}
    if(!$Toolchain){throw 'LLVM-MinGW compiler not found. Pass -Toolchain <folder>.'}
    $taskClang=Join-Path $Toolchain 'bin/x86_64-w64-mingw32-clang++.exe'
    if(!(Test-Path -LiteralPath $taskClang -PathType Leaf)){throw 'LLVM-MinGW compiler not found. Pass -Toolchain <folder>.'}
}
$taskSources=@('installer/docs/README.md.in','Record-KaneLynch2-VR.cmd','tools-read/record-vr.py','RECORDING.md','docs/CONTROLS.md','docs/INSTALLATION.md','docs/KNOWN-ISSUES.md','docs/THIRD-PARTY-NOTICES.md','build-installer.ps1','src/profile.hpp','src/profile_steam_fingerprint.hpp')+@(Get-ChildItem -LiteralPath (Join-Path $taskRoot 'installer') -File -Recurse|Where-Object {$_.Extension -in @('.ps1','.py','.cpp','.iss','.md','.txt')}|ForEach-Object {$_.FullName.Substring($taskRoot.Length+1).Replace('\','/')})
if(Test-Path -LiteralPath (Join-Path $taskRoot 'vr-release.ini')){$taskSources+='vr-release.ini'}else{$taskSources+='vr.ini'}
$taskSourceHashes=[ordered]@{}
foreach($taskSource in $taskSources){$taskSourceHashes[$taskSource]=(Get-FileHash -LiteralPath (Join-Path $taskRoot $taskSource)).Hash.ToLowerInvariant()}
if(!$PortableOnly){
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $taskRoot 'installer/cleanup-previous-install-test.ps1')
    if($LASTEXITCODE){throw 'Previous-install cleanup verification failed.'}
}
& python -X utf8 (Join-Path $taskRoot 'installer/test_stage_release.py')
if($LASTEXITCODE){throw 'Release staging verification failed.'}
$taskStamp=[DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss-fff')+'-'+$PID
$taskStage=Join-Path $taskRoot ('.cache-build/installer-'+$taskStamp)
$taskPayload=Join-Path $taskStage 'payload'
$taskName=if($PortableOnly){$Version+'-preview-'+$taskStamp}else{$Version+'-'+$taskStamp}
$taskPublished=Join-Path $OutputDirectory $taskName
New-Item -ItemType Directory -Path $taskStage,$taskPublished|Out-Null
$taskPortableName=if($PortableOnly){'KaneLynch2VR-'+$Version+'-Compatibility-Preview.zip'}else{'KaneLynch2VR-'+$Version+'-Portable.zip'}
$taskPortable=Join-Path $taskPublished $taskPortableName
$taskStageArgs=@('-X','utf8',(Join-Path $taskRoot 'installer/stage-release.py'),'--root',$taskRoot,'--package',$PackageDirectory,'--output',$taskPayload,'--version',$Version,'--portable',$taskPortable)
if(!$PortableOnly){
    $taskGuard=Join-Path $taskStage 'KaneLynch2VRSetupGuard.exe'
    & $taskClang -std=c++17 -O2 -Wall -Wextra -Werror -static -municode -I (Join-Path $taskRoot 'src') (Join-Path $taskRoot 'installer/kl2_installer_guard.cpp') -o $taskGuard -lshlwapi -lbcrypt
    if($LASTEXITCODE){throw 'Installer preflight helper compilation failed.'}
    & python -B (Join-Path $taskRoot 'installer/test_release_profile.py') $taskGuard
    if($LASTEXITCODE){throw 'Release profile migration failed.'}
    $taskStageArgs+=@('--guard',$taskGuard)
}
if($Fixture){$taskStageArgs+='--allow-meta-only-fixture'}
& python @taskStageArgs
if($LASTEXITCODE){throw 'Release payload staging failed.'}
$taskArtifacts=@($taskPortable)
if(!$PortableOnly){
    $taskCompileArgs=@('/Qp',('/DPayloadDir='+$taskPayload),('/DModVersion='+$Version),('/DOutputDir='+$taskPublished))
    if($Fixture){$taskCompileArgs+='/DInstallerSmoke=1'}
    $taskCompileArgs+=Join-Path $taskRoot 'installer/KaneLynch2VR.iss'
    & $Compiler @taskCompileArgs
    if($LASTEXITCODE){throw 'Inno Setup compilation failed.'}
    $taskInstaller=Join-Path $taskPublished ('KaneLynch2VR-'+$Version+'-Setup.exe')
    $taskArtifacts+=@($taskInstaller)
}
foreach($taskSource in $taskSources){if((Get-FileHash -LiteralPath (Join-Path $taskRoot $taskSource)).Hash.ToLowerInvariant() -ne $taskSourceHashes[$taskSource]){throw ('Installer source changed during build: '+$taskSource)}}
$taskReport=[ordered]@{schemaVersion=1;product='Kane & Lynch 2 VR';version=$Version;sourceCommit=(& git -C $taskRoot rev-parse HEAD).Trim();sourceDirty=(@(& git -C $taskRoot status --porcelain).Count -ne 0);fixture=[bool]$Fixture;
    portable=(Split-Path -Leaf $taskPortable);portableSha256=(Get-FileHash -LiteralPath $taskPortable -Algorithm SHA256).Hash.ToLowerInvariant();
    payloadManifestSha256=(Get-FileHash -LiteralPath (Join-Path $taskPayload 'payload-manifest.json') -Algorithm SHA256).Hash.ToLowerInvariant();
    payload=$taskPayload;portablePath=$taskPortable;createdUtc=[DateTime]::UtcNow.ToString('o');sourceSha256=$taskSourceHashes}
if($PortableOnly){$taskReport.portablePreview=$true}
else{
    $taskReport.installer=Split-Path -Leaf $taskInstaller
    $taskReport.installerSha256=(Get-FileHash -LiteralPath $taskInstaller -Algorithm SHA256).Hash.ToLowerInvariant()
    $taskReport.installerPath=$taskInstaller
}
$taskBuildReport=Join-Path $taskStage 'installer-build.json'
[IO.File]::WriteAllText($taskBuildReport,($taskReport|ConvertTo-Json -Depth 5),[Text.UTF8Encoding]::new($false))
foreach($taskArtifact in $taskArtifacts){
    [IO.File]::WriteAllText(($taskArtifact+'.sha256'),((Get-FileHash -LiteralPath $taskArtifact -Algorithm SHA256).Hash.ToLowerInvariant()+'  '+(Split-Path -Leaf $taskArtifact)+"`n"),[Text.UTF8Encoding]::new($false))
}
$taskPublic=[ordered]@{schemaVersion=1;product='Kane & Lynch 2 VR';version=$Version;fixture=[bool]$Fixture;
    payloadManifestSha256=$taskReport.payloadManifestSha256;
    files=@(@{file=$taskReport.portable;sha256=$taskReport.portableSha256})}
if($PortableOnly){$taskPublic.portablePreview=$true}
else{
    $taskPublic.files+=@(@{file=$taskReport.installer;sha256=$taskReport.installerSha256})
    Write-Output ('Installer ready: '+$taskInstaller)
}
[IO.File]::WriteAllText((Join-Path $taskPublished 'release.json'),($taskPublic|ConvertTo-Json -Depth 5),[Text.UTF8Encoding]::new($false))
$taskVerifyArgs=@('-X','utf8',(Join-Path $taskRoot 'installer/verify-release-assets.py'),$taskPublished)
if($Fixture){$taskVerifyArgs+='--allow-fixture'}
if($PortableOnly){$taskVerifyArgs+='--portable-preview'}
& python @taskVerifyArgs
if($LASTEXITCODE){throw 'Public release integrity/privacy verification failed.'}
Write-Output ('Portable ready: '+$taskPortable)
Write-Output ('Build report: '+$taskBuildReport)
