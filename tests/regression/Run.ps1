param(
    [Parameter(Mandatory)][string]$Repo,
    [string]$OutDir=(Join-Path $PSScriptRoot 'run-results'),
    [ValidateSet('text','web','scale','quality','overlay','stress','audio','error','extended','all')][string]$Suite='all',
    [switch]$ReuseBuild
)
$ErrorActionPreference='Stop'
$repoPath=(Resolve-Path -LiteralPath $Repo).Path
$report=[IO.Path]::GetFullPath($OutDir)
[void][IO.Directory]::CreateDirectory($report)
$build="$repoPath\build"
$rt="$build\run"
$qt="$repoPath\.deps\Qt"
$bin="$report\test-bin"
if(!(Test-Path "$build\translation.lib") -or !(Test-Path "$rt\models\en-zh\model\model.bin")){
    throw 'Build the repository first using tools/build.ps1.'
}
if(Get-Process -Name '译伴','YiBan' -ErrorAction SilentlyContinue){throw 'Please exit YiBan first to avoid hotkey conflicts.'}
[void][IO.Directory]::CreateDirectory($bin)
if(!$ReuseBuild){
    . "$repoPath\tools\dev.ps1"
    $includes=@("$repoPath\.deps\CTranslate2-4.9.0\include","$repoPath\.deps\sentencepiece-0.2.1\src","$repoPath\src","$qt\include","$qt\include\QtCore","$qt\include\QtGui","$qt\include\QtWidgets","$qt\include\QtNetwork")
    $includes=@($includes | ForEach-Object {"/I$_"})
    $libs=@("$build\translation.lib","$build\CMakeFiles\YiBan.dir\src\session.cpp.obj","$build\CMakeFiles\YiBan.dir\src\settings_dialog.cpp.obj","$qt\lib\Qt6Widgets.lib","$qt\lib\Qt6Core.lib","$qt\lib\Qt6Gui.lib","$qt\lib\Qt6Svg.lib","$qt\lib\Qt6Network.lib","$repoPath\.deps\lib\ctranslate2.lib","$repoPath\.deps\lib\onnxruntime.lib","$repoPath\.deps\spbuild\src\sentencepiece.lib")
    Push-Location $bin
    try{
        cl.exe /nologo /O2 /bigobj /utf-8 /EHsc /MD /std:c++20 /Zc:__cplusplus /permissive- /DUNICODE /D_UNICODE /DQT_NO_KEYWORDS /DQT_NO_DEBUG /D_WIN32_WINNT=0x0A00 /DNOMINMAX /DWIN32_LEAN_AND_MEAN @includes "$PSScriptRoot\audit.cpp" /Fe:YiBanAudit.exe /link @libs psapi.lib windowsapp.lib ole32.lib propsys.lib uuid.lib ksuser.lib user32.lib gdi32.lib shell32.lib crypt32.lib mfplat.lib mfuuid.lib mfreadwrite.lib dxgi.lib
        if($LASTEXITCODE){throw 'Audit compilation failed'}
    }finally{Pop-Location}
}
$env:PATH="$rt;"+$env:PATH
Copy-Item "$rt\onnxruntime*.dll" $bin -Force
$env:YIBAN_AUDIT_WAV=Join-Path $PSScriptRoot 'voices'
$env:QT_PLUGIN_PATH=$rt
$env:KMP_BLOCKTIME='0'
$env:OMP_WAIT_POLICY='PASSIVE'
$sets=if($Suite -eq 'all'){@('text','quality','web','overlay','stress','audio','error','extended','scale')}else{@($Suite)}
$failed=0
foreach($case in $sets){
    $factors=if($case -eq 'scale'){@('1','1.5','1.75','2')}else{@('1')}
    foreach($scale in $factors){
        $env:QT_SCALE_FACTOR=$scale
        $dest=Join-Path $report "$case-$scale"
        [void][IO.Directory]::CreateDirectory($dest)
        & "$bin\YiBanAudit.exe" $rt $dest $case | Tee-Object -FilePath "$dest\result.txt"
        if($LASTEXITCODE -eq 2){$failed++}
        elseif($LASTEXITCODE -ne 0){throw "Check $case at $scale failed to execute. Exit $LASTEXITCODE"}
    }
}
if($failed){Write-Host "$failed run(s) had failed checks. See result.txt in each folder.";exit 2}
