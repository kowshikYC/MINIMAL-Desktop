param([ValidateRange(10,600)][int]$Seconds=60)
$ErrorActionPreference='Stop'
$process=Get-Process -Name QuietDesktop -ErrorAction Stop | Select-Object -First 1
$process.Refresh()
$initialCpu=$process.TotalProcessorTime.TotalSeconds
$watch=[Diagnostics.Stopwatch]::StartNew()
# Measurement helper only; this is not part of the app or its scheduling loop.
Start-Sleep -Seconds $Seconds
$process.Refresh()
if ($process.HasExited) { throw 'QuietDesktop exited during measurement.' }
$watch.Stop()
$cpuSeconds=$process.TotalProcessorTime.TotalSeconds-$initialCpu
$cores=[Environment]::ProcessorCount
[pscustomobject]@{
    ProcessId=$process.Id
    WallSeconds=[Math]::Round($watch.Elapsed.TotalSeconds,2)
    TotalMachineCpuPercent=[Math]::Round(100*$cpuSeconds/($watch.Elapsed.TotalSeconds*$cores),3)
    OneCoreCpuPercent=[Math]::Round(100*$cpuSeconds/$watch.Elapsed.TotalSeconds,3)
    WorkingSetMiB=[Math]::Round($process.WorkingSet64/1MB,1)
    PrivateMiB=[Math]::Round($process.PrivateMemorySize64/1MB,1)
}
