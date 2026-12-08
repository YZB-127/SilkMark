@echo off
setlocal
call "D:\VS\item\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo [ERROR] Failed to initialize Visual Studio x64 environment.
    exit /b 1
)

if not exist build mkdir build

echo [1/3] Precompiling HLSL Shader Model 5.0 shaders...
fxc /nologo /T vs_5_0 /E VSMain /O3 /Fh build\glass_vs.h /Vn kGlassVSBytecode src\shaders\liquid_glass.hlsl
if errorlevel 1 exit /b 1
fxc /nologo /T ps_5_0 /E BlurPSMain /O3 /Fh build\glass_blur_ps.h /Vn kGlassBlurPSBytecode src\shaders\liquid_glass.hlsl
if errorlevel 1 exit /b 1
fxc /nologo /T ps_5_0 /E GlassPSMain /O3 /Fh build\glass_ps.h /Vn kGlassPSBytecode src\shaders\liquid_glass.hlsl
if errorlevel 1 exit /b 1

echo [2/3] Compiling resources...
rc /nologo /fo build\silkmark.res resources\silkmark.rc
if errorlevel 1 (
    echo [ERROR] Resource compilation failed!
    exit /b 1
)

echo [3/3] Compiling SilkMark.exe (C++20 /O2 /GL /LTCG /MT)...
cl /nologo /utf-8 /std:c++20 /O2 /Oi /GL /MT /EHsc /W4 /DNOMINMAX /DUNICODE /D_UNICODE /DNDEBUG ^
    /I build /Fo"build\\" /Fe"SilkMark.exe" ^
    src\main.cpp src\zoom_engine.cpp src\overlay_engine.cpp src\toast_overlay.cpp src\snap_config.cpp src\deepseek_translator.cpp src\capture_overlay.cpp src\rich_math_renderer.cpp src\tts_engine.cpp src\translation_popup.cpp src\pin_overlay.cpp src\presenter_overlay.cpp src\glass_toys.cpp src\smart_clicker.cpp src\ocr_vision.cpp src\ai_workflow.cpp src\workbench_window.cpp src\workbench_clicker.cpp src\workbench_presenter.cpp src\liquid_glass_renderer.cpp ^
    build\silkmark.res ^
    /link /LTCG /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF comdlg32.lib runtimeobject.lib

if errorlevel 1 (
    echo [ERROR] Build failed!
    exit /b 1
)

echo [OK] Build succeeded: SilkMark.exe
endlocal
