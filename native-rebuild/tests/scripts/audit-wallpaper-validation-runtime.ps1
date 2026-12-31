# Supersedes the historical local acceptance player probe. Only verify the
# explicitly selected copy. No discovery, playback, installation or sidecars.
param([Parameter(Mandatory)][string]$InstallDirectory)
$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot '..\..\tools\wallpaper-diagnose.ps1') -InstallDir $InstallDirectory
