# Run the shared matrix and byte comparisons serially on Windows.
$ErrorActionPreference = "Stop"
& python -B (Join-Path $PSScriptRoot 'repeat.py') @args
exit $LASTEXITCODE
