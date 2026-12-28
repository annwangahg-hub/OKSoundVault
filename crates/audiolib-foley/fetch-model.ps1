$ErrorActionPreference="Stop"
$target=Join-Path $PSScriptRoot 'pose.onnx'
Invoke-WebRequest 'https://huggingface.co/Xenova/movenet-singlepose-lightning/resolve/main/onnx/model.onnx' -OutFile "$target.part"
if ((Get-FileHash "$target.part").Hash -ne '1AD4F8D6C2F776A9967DB3993C9CA740BC350104F9D37C151DC183FC29A464AD'){throw 'Unexpected model hash'}
Move-Item -LiteralPath "$target.part" -Destination $target -Force