<#
.SYNOPSIS
Exports recent KL2 diagnostic sessions, including after a crash or restart.
.DESCRIPTION
Does not start or stop the game and never removes recorded sessions. The default
is an immediate ZIP export. -Seconds enables optional passive status sampling.
#>
param(
    [string]$PackageDirectory = $PSScriptRoot,
    [string]$OutputDirectory = '',
    [ValidateRange(0,3600)][int]$Seconds = 0,
    [ValidateRange(1,100)][int]$SessionCount = 5,
    [ValidateRange(1,2160)][int]$LookbackHours = 48,
    [ValidateRange(1,256)][int]$MaximumFileMiB = 32,
    [ValidateRange(1,2048)][int]$MaximumTotalMiB = 512,
    [ValidateRange(1,4096)][int]$MaximumFiles = 512,
    [ValidateRange(16,65536)][int]$MaximumScanEntries = 8192,
    [ValidatePattern('^[\w-]{1,64}$')][string]$Label = 'support'
)
$ErrorActionPreference = 'Stop'
$package = [IO.Path]::GetFullPath($PackageDirectory)
if(-not [string]::Equals($package,[IO.Path]::GetPathRoot($package),[StringComparison]::OrdinalIgnoreCase)){
    $package=$package.TrimEnd([IO.Path]::DirectorySeparatorChar,[IO.Path]::AltDirectorySeparatorChar)
}
if(-not [IO.Directory]::Exists($package)){throw 'PackageDirectory must be an existing package folder.'}
if(((Get-Item -LiteralPath $package -Force).Attributes-band [IO.FileAttributes]::ReparsePoint)-ne 0){throw 'PackageDirectory must not be a linked/reparse folder.'}
$started = [DateTime]::UtcNow
$eventStart = $started.AddHours(-$LookbackHours)
if([string]::IsNullOrWhiteSpace($OutputDirectory)){$OutputDirectory=Join-Path $package 'diagnostics'}
$exportRoot=[IO.Path]::GetFullPath($OutputDirectory)
$sourceLogRoot=[IO.Path]::GetFullPath((Join-Path $package 'logs')).TrimEnd([IO.Path]::DirectorySeparatorChar)
if([string]::Equals($exportRoot,$sourceLogRoot,[StringComparison]::OrdinalIgnoreCase)-or
   $exportRoot.StartsWith($sourceLogRoot+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){
    throw 'OutputDirectory must be separate from the recorded logs folder.'
}
[IO.Directory]::CreateDirectory($exportRoot) | Out-Null
$name='KL2-diagnostics-'+$started.ToString('yyyyMMdd-HHmmss-fff')+'-'+$PID+'-'+[Guid]::NewGuid().ToString('N')+'-'+$Label
$output=Join-Path $exportRoot $name
$archive=$output+'.zip'
if([IO.Directory]::Exists($output)-or [IO.File]::Exists($archive)){throw 'Choose a new diagnostics output path.'}
[IO.Directory]::CreateDirectory($output) | Out-Null
$maximumFileBytes=[long]$MaximumFileMiB*1024*1024
$maximumTotalBytes=[long]$MaximumTotalMiB*1024*1024
$state=@{ bytes=[long]0; files=0; scanned=0; scanLimitReached=$false; enumerationLimitReached=$false }
$included=[Collections.Generic.List[object]]::new()
$skipped=[Collections.Generic.List[object]]::new()
$sessions=[Collections.Generic.List[object]]::new()
$notes=[Collections.Generic.List[string]]::new()
$seen=[Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
$omissionCounts=@{}
$utf8=[Text.UTF8Encoding]::new($false)

function Relative-PackagePath([string]$Path) {
    $full=[IO.Path]::GetFullPath($Path)
    $prefix=$package.TrimEnd([IO.Path]::DirectorySeparatorChar,[IO.Path]::AltDirectorySeparatorChar)+[IO.Path]::DirectorySeparatorChar
    if(-not $full.StartsWith($prefix,[StringComparison]::OrdinalIgnoreCase)){return $null}
    return $full.Substring($prefix.Length).Replace('\','/')
}
function Safe-PackagePath([string]$Path) {
    $relative=Relative-PackagePath $Path
    if(-not $relative){return $false}
    $at=[IO.Path]::GetFullPath($Path)
    while(-not [string]::Equals($at,$package,[StringComparison]::OrdinalIgnoreCase)) {
        try{$item=Get-Item -LiteralPath $at -Force -ErrorAction Stop}catch{return $false}
        if(($item.Attributes-band [IO.FileAttributes]::ReparsePoint)-ne 0){return $false}
        $at=[IO.Path]::GetDirectoryName($at)
        if([string]::IsNullOrEmpty($at)){return $false}
    }
    return $true
}
function Diagnostic-Name([string]$Name) {
    return $Name-match '(?i)\.(?:json|jsonl|log|txt|dmp)(?:\.[1-7])?$'
}
function Skip-Diagnostic($Entry) {
    $reason=[string]$Entry.reason
    if(-not $omissionCounts.ContainsKey($reason)){$omissionCounts[$reason]=0}
    $omissionCounts[$reason]++
    if($skipped.Count-lt 128){$skipped.Add($Entry)}
}
function Scan-Entries([string]$Path,[int]$Limit) {
    # Use the filesystem iterator directly: Get-ChildItem can build/sort a
    # complete provider result before downstream Select-Object applies a cap.
    $iterator=[IO.Directory]::EnumerateFileSystemEntries($Path).GetEnumerator()
    $count=0
    try {
        while($iterator.MoveNext()) {
            if($count-ge $Limit){$state.enumerationLimitReached=$true;break}
            $count++
            try{Get-Item -LiteralPath $iterator.Current -Force -ErrorAction Stop}catch{}
        }
    } finally{$iterator.Dispose()}
}
function Copy-Diagnostic([IO.FileInfo]$File,[string]$Destination) {
    $relative=Relative-PackagePath $File.FullName
    if(-not $relative-or -not (Safe-PackagePath $File.FullName)){
        Skip-Diagnostic ([ordered]@{ source=$relative; reason='linked-or-outside-package' });return
    }
    if(-not $seen.Add($relative)){return}
    if($state.files-ge $MaximumFiles){Skip-Diagnostic ([ordered]@{ source=$relative; reason='file-count-limit' });return}
    $sourceStream=$null;$target=$null;$destinationPath=$null;$destinationCreated=$false
    try {
        # Snapshot the length after opening. Read only those bytes even if the
        # active process continues appending; allow its existing write handle.
        $sourceStream=[IO.FileStream]::new($File.FullName,[IO.FileMode]::Open,[IO.FileAccess]::Read,
            [IO.FileShare]::ReadWrite-bor [IO.FileShare]::Delete)
        $length=$sourceStream.Length
        if($length-gt $maximumFileBytes){Skip-Diagnostic ([ordered]@{ source=$relative; reason='file-size-limit'; bytes=$length });return}
        if($state.bytes+$length-gt $maximumTotalBytes){Skip-Diagnostic ([ordered]@{ source=$relative; reason='total-size-limit'; bytes=$length });return}
        $destinationPath=Join-Path $output $Destination
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destinationPath)) | Out-Null
        $target=[IO.FileStream]::new($destinationPath,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::Read)
        $destinationCreated=$true
        $buffer=[byte[]]::new(65536);$remaining=$length;$copied=[long]0
        while($remaining-gt 0) {
            $read=$sourceStream.Read($buffer,0,[int][Math]::Min($buffer.Length,$remaining))
            if($read-eq 0){break}
            $target.Write($buffer,0,$read);$remaining-=$read;$copied+=$read
        }
        $target.Dispose();$target=$null
        $hash=(Get-FileHash -LiteralPath $destinationPath -Algorithm SHA256).Hash.ToLowerInvariant()
        $state.bytes+=$copied;$state.files++
        $included.Add([ordered]@{ source=$relative; file=$Destination.Replace('\','/'); bytesAtOpen=$length;
            copiedBytes=$copied; shortRead=($copied-ne $length); sha256=$hash })
    } catch {
        Skip-Diagnostic ([ordered]@{ source=$relative; reason='unavailable-during-copy'; detail=$_.Exception.Message })
        if($target){try{$target.Dispose()}catch{};$target=$null}
        # A failed destination was created only in this new collector-owned
        # staging tree. Never leave an unlisted partial file in the ZIP.
        if($destinationCreated-and [IO.File]::Exists($destinationPath)){
            # A cleanup failure must not silently add an unlisted partial to
            # the ZIP or bypass its copy budget. Leave this staging for review.
            Remove-Item -LiteralPath $destinationPath -Force -ErrorAction Stop
        }
    } finally {
        if($target){try{$target.Dispose()}catch{}};if($sourceStream){$sourceStream.Dispose()}
    }
}
function Read-StatusSnapshot([string]$Path) {
    if(-not (Safe-PackagePath $Path)){throw 'Status is unavailable or linked.'}
    $stream=[IO.FileStream]::new($Path,[IO.FileMode]::Open,[IO.FileAccess]::Read,
        [IO.FileShare]::ReadWrite-bor [IO.FileShare]::Delete)
    try {
        $length=$stream.Length
        if($length-gt 1048576){throw 'Status exceeds the snapshot size limit.'}
        $bytes=[byte[]]::new($length);$at=0
        while($at-lt $length){$read=$stream.Read($bytes,$at,[int]($length-$at));if($read-eq 0){throw 'Status changed during snapshot.'};$at+=$read}
        return ([Text.Encoding]::UTF8.GetString($bytes).TrimStart([char]0xfeff) | ConvertFrom-Json)
    } finally{$stream.Dispose()}
}
function Session-Files([IO.DirectoryInfo]$Directory) {
    $queue=[Collections.Generic.Queue[IO.DirectoryInfo]]::new();$queue.Enqueue($Directory)
    $visited=0
    while($queue.Count-gt 0-and $visited-lt 1024-and $state.scanned-lt $MaximumScanEntries) {
        $at=$queue.Dequeue();$visited++
        if(-not (Safe-PackagePath $at.FullName)){continue}
        $remaining=$MaximumScanEntries-$state.scanned
        try{$children=@(Scan-Entries $at.FullName ($remaining+1))}catch{$notes.Add('Cannot enumerate session folder: '+$at.Name);continue}
        if($children.Count-gt $remaining){$state.scanLimitReached=$true;$children=@($children | Select-Object -First $remaining)}
        foreach($child in $children) {
            $state.scanned++
            if(($child.Attributes-band [IO.FileAttributes]::ReparsePoint)-ne 0){
                Skip-Diagnostic ([ordered]@{ source=(Relative-PackagePath $child.FullName); reason='linked-or-outside-package' });continue
            }
            if($child.PSIsContainer){$queue.Enqueue($child)}
            elseif(Diagnostic-Name $child.Name){$child}
        }
    }
    if($queue.Count-gt 0){$state.scanLimitReached=$true}
}

# Each game creation identity has its own directory. No performance file is
# required: exception/process/renderer logs are useful even on the first crash.
$sessionRoot=Join-Path $package 'logs/sessions'
if([IO.Directory]::Exists($sessionRoot)-and (Safe-PackagePath $sessionRoot)) {
    $directories=@(Scan-Entries $sessionRoot ($MaximumScanEntries+1))
    if($directories.Count-gt $MaximumScanEntries){$notes.Add('Game-session directory scan reached its limit; newer unscanned entries may be omitted.');$directories=@($directories | Select-Object -First $MaximumScanEntries)}
    $recent=@($directories |
        Where-Object {$_.PSIsContainer-and ($_.Attributes-band [IO.FileAttributes]::ReparsePoint)-eq 0} |
        Sort-Object Name -Descending | Select-Object -First $SessionCount)
    foreach($session in $recent) {
        $sessions.Add([ordered]@{ directory=$session.Name })
        Session-Files $session | ForEach-Object {Copy-Diagnostic $_ (Relative-PackagePath $_.FullName)}
    }
}

# Older development packages wrote independent source files directly to logs/.
# Select recent runs per source, preserving all rotations; never infer all
# source identities solely from the newest performance filename.
$legacyRoot=Join-Path $package 'logs'
if([IO.Directory]::Exists($legacyRoot)-and (Safe-PackagePath $legacyRoot)) {
    $legacyEntries=@(Scan-Entries $legacyRoot ($MaximumScanEntries+1))
    if($legacyEntries.Count-gt $MaximumScanEntries){$notes.Add('Legacy file scan reached its entry limit.');$legacyEntries=@($legacyEntries | Select-Object -First $MaximumScanEntries)}
    $legacy=@($legacyEntries | Where-Object {-not $_.PSIsContainer-and $_.Name-match '^(?:performance|process|exceptions|memory-reserve)-.*\.jsonl(?:\.[1-7])?$'})
    foreach($kind in @('exceptions','process','memory-reserve','performance')) {
        $groups=@($legacy | Where-Object {$_.Name-match ('^'+$kind+'-')} |
            Group-Object {$_.Name-replace '\.[1-7]$',''} | Sort-Object {($_.Group | Measure-Object LastWriteTimeUtc -Maximum).Maximum} -Descending |
            Select-Object -First $SessionCount)
        foreach($group in $groups){foreach($file in $group.Group){Copy-Diagnostic $file (Join-Path 'legacy' $file.Name)}}
    }
}
$names=@('KaneLynch2VR-status.json','KaneLynch2VRHost-status.json','KaneLynch2OpenXRHost-status.json')
foreach($name in @('vr.ini','launcher.ini','package-ready.json','payload-manifest.json','KaneLynch2VR.log',
    'KaneLynch2VRHost.log','KaneLynch2OpenXRHost.log','KaneLynch2VR-launch-error.txt')+$names) {
    $path=Join-Path $package $name
    if([IO.File]::Exists($path)){Copy-Diagnostic (Get-Item -LiteralPath $path -Force) (Join-Path 'package' $name)}
}
if($Seconds-gt 0) {
    $writer=[IO.StreamWriter]::new((Join-Path $output 'samples.jsonl'),$false,$utf8)
    try {
        for($sample=0;$sample-lt $Seconds;$sample++) {
            $record=[ordered]@{ utc=[DateTime]::UtcNow.ToString('o') }
            foreach($name in $names) {
                $path=Join-Path $package $name
                try{$record[$name]=Read-StatusSnapshot $path}
                catch{$record[$name]=@{ unavailable=$true }}
            }
            $line=$record | ConvertTo-Json -Depth 16 -Compress
            if($writer.BaseStream.Length+$utf8.GetByteCount($line)+2-gt $maximumFileBytes){
                $notes.Add('Passive status sampling stopped at the file-size limit.');break
            }
            $writer.WriteLine($line);$writer.Flush()
            if($sample+1-lt $Seconds){Start-Sleep -Seconds 1}
        }
    } finally{$writer.Dispose()}
}
$hashes=@()
foreach($name in @('KaneLynch2VR.dll','KaneLynch2VRHost.exe','KaneLynch2OpenXRHost.exe','KaneLynch2VRSettings.exe',
    'LaunchVR.exe','openxr_loader.dll','renderer-dxvk-x86/d3d9.dll','renderer-d3d9on12-x86/d3d9.dll')) {
    $path=Join-Path $package $name
    if([IO.File]::Exists($path)-and (Safe-PackagePath $path)) {
        try{$hashes+=@{ file=$name; sha256=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant() }}
        catch{$notes.Add('Cannot hash package file: '+$name)}
    }
}
[IO.File]::WriteAllText((Join-Path $output 'package-hashes.json'),(ConvertTo-Json -InputObject @($hashes) -Depth 4),$utf8)
try {
    # Include a past window: collection is commonly started AFTER the crash.
    $events=@(Get-WinEvent -FilterHashtable @{LogName='Application';StartTime=$eventStart;EndTime=[DateTime]::UtcNow;Id=1000,1001} -ErrorAction Stop |
        Where-Object {$_.Message-match '(?i)\bkl2\.exe\b|\bKaneLynch2(?:VR(?:Host|Settings)?|OpenXRHost)(?:\.exe)?\b'} |
        Select-Object -First 256 | ForEach-Object {
            [ordered]@{ utc=$_.TimeCreated.ToUniversalTime().ToString('o'); id=$_.Id; recordId=$_.RecordId;
                provider=$_.ProviderName; message=([string]$_.Message).Substring(0,[Math]::Min(16384,([string]$_.Message).Length)) }
        })
    [IO.File]::WriteAllText((Join-Path $output 'crash-events.json'),(ConvertTo-Json -InputObject @($events) -Depth 5),$utf8)
} catch {
    if($_.FullyQualifiedErrorId-like 'NoMatchingEventsFound*') {
        # Get-WinEvent reports an empty matching window as an error on Windows.
        # This is a successful query with zero records, not an access failure.
        [IO.File]::WriteAllText((Join-Path $output 'crash-events.json'),'[]',$utf8)
    } else {$notes.Add('Windows crash event log unavailable: '+$_.Exception.Message)}
}
if($state.scanLimitReached){$notes.Add('Recorded-session content scan reached its directory/entry limit; additional files were not inspected.')}
if($state.enumerationLimitReached){$notes.Add('A directory enumeration reached its entry limit; additional entries were not inspected.')}
$manifest=[ordered]@{ schema=1; collectedUtc=$started.ToString('o'); eventWindowStartUtc=$eventStart.ToString('o');
    eventWindowHours=$LookbackHours; requestedSessions=$SessionCount; sessions=@($sessions.ToArray());
    passiveSecondsRequested=$Seconds;
    maximumFileBytes=$maximumFileBytes; maximumTotalBytes=$maximumTotalBytes; maximumFiles=$MaximumFiles;
    maximumScanEntries=$MaximumScanEntries; scannedSessionEntries=$state.scanned; scanLimitReached=($state.scanLimitReached-or $state.enumerationLimitReached);
    skippedDetailLimit=128; omissionCounts=$omissionCounts;
    copiedBytes=$state.bytes; files=@($included.ToArray()); skipped=@($skipped.ToArray()); notes=@($notes.ToArray()) }
[IO.File]::WriteAllText((Join-Path $output 'collection.json'),($manifest | ConvertTo-Json -Depth 8),$utf8)
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($output,$archive,[IO.Compression.CompressionLevel]::Optimal,$false)
# Only the collector's new GUID-owned staging directory is removed. Source
# sessions and previous exports are never touched, even if a source is active.
Remove-Item -LiteralPath $output -Recurse -Force
Write-Host "Saved diagnostics: $archive"
Write-Output $archive
