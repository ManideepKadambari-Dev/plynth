# Gives a project copy the renderer settings of Unreal's own templates (checked on 5.8): no baked lighting, so building
# parts that never move are static, virtual shadow maps, and shader model 6 for D3D12, without which the editor draws the
# fallback of every Nanite mesh. Used by run-headless.ps1 and run-perf.ps1 on their copy of the test project.
function Set-TemplateRendering([string]$project) {
    $ini = Join-Path $project 'Config\DefaultEngine.ini'
    $text = [System.IO.File]::ReadAllText($ini)
    $section = '[/Script/Engine.RendererSettings]'
    $lines = "$section`r`nr.AllowStaticLighting=False`r`nr.Shadow.Virtual.Enable=1"
    $text = if ($text.Contains($section)) { $text.Replace($section, $lines) } else { $text + "`r`n$lines`r`n" }
    $windows = '[/Script/WindowsTargetPlatform.WindowsTargetSettings]'
    $shaders = "$windows`r`nDefaultGraphicsRHI=DefaultGraphicsRHI_DX12`r`n-D3D12TargetedShaderFormats=PCD3D_SM5`r`n+D3D12TargetedShaderFormats=PCD3D_SM6"
    $text = if ($text.Contains($windows)) { $text.Replace($windows, $shaders) } else { $text + "`r`n$shaders`r`n" }
    [System.IO.File]::WriteAllText($ini, $text, (New-Object System.Text.UTF8Encoding($false)))
}
